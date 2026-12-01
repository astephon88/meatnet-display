// A listen-only MeatNet node for measuring what real nodes send: links to the
// given Gauges/Engines like an upstream link would, never writes (unless
// asked for one topology read), and logs every notification as a JSON line.
//
//     meatnet-trace [--out FILE] [--adapter hci0] [--topology] [--ask-after S] [--ask 42|43]
//                   [SERIAL ...]
//
// --topology sends Read Node List (0x42) and Read Network Topology (0x43) to
// each node once it is ready; --ask-after waits S seconds after ready first,
// --ask sends only one of the two.
//
// --pack-test PROBE writes Read Session Info (0x03) requests for that probe to
// the first node, 10 s apart, starting 10 s after it is ready: three as
// separate writes, three packed into one write, then two with the second
// split across two writes. Each answer (by request ID) shows a frame the
// node read. --pack-type 42 uses Read Node List instead, which nodes don't
// answer but pass on to their other nodes: the copies coming back over the
// other link show which frames the first node read.
//
// Default serials: G000001CA8 E000002067. tools/trace_report.py summarises
// the output. Each "rx" line is one notification (so several frames in one
// line means they shared a notification); decoding is left to the report.
#include <gio/gio.h>
#include <glib-unix.h>

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "central.h"
#include "proto.h"
#include "protocol.h"
#include "util.h"

using core::Bytes;
using linux_unit::Central;

namespace {

FILE *g_out = stdout;

std::string esc(const std::string &s)
{
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\') o += '\\';
        if (static_cast<unsigned char>(c) >= 0x20) o += c;
    }
    return o;
}

void line(const std::string &body)
{
    fprintf(g_out, "{\"t\":%lld,%s}\n", static_cast<long long>(core::ticks_ms()), body.c_str());
    fflush(g_out);
}

struct Target {
    Bytes key;                  // serial10
    bool opened = false, asked = false;
    int64_t ready_at = 0;
    std::string state, params;
    Bytes advert;               // last advert body seen
};

}  // namespace

int main(int argc, char **argv)
{
    std::string adapter = "hci0", out;
    bool topology = false;
    int ask_after_s = 0, ask_only = 0;
    std::string pack_probe;
    int pack_type = protocol::MSG_READ_SESSION_INFO;
    std::vector<std::string> serials;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--out" && i + 1 < argc) out = argv[++i];
        else if (a == "--adapter" && i + 1 < argc) adapter = argv[++i];
        else if (a == "--topology") topology = true;
        else if (a == "--ask-after" && i + 1 < argc) ask_after_s = atoi(argv[++i]);
        else if (a == "--pack-test" && i + 1 < argc) pack_probe = argv[++i];
        else if (a == "--pack-type" && i + 1 < argc) pack_type = static_cast<int>(strtol(argv[++i], nullptr, 16));
        else if (a == "--ask" && i + 1 < argc) ask_only = static_cast<int>(strtol(argv[++i], nullptr, 16));
        else if (!a.empty() && a[0] != '-') serials.push_back(a);
        else {
            fprintf(stderr, "usage: %s [--out FILE] [--adapter hciN] [--topology] [--ask-after S] [--ask 42|43] "
                            "[SERIAL ...]\n", argv[0]);
            return 2;
        }
    }
    if (serials.empty()) serials = {"G000001CA8", "E000002067"};
    if (!out.empty() && !(g_out = fopen(out.c_str(), "a"))) {
        perror(out.c_str());
        return 1;
    }

    GError *err = nullptr;
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &err);
    if (!bus) {
        fprintf(stderr, "no system bus: %s\n", err->message);
        return 1;
    }
    GMainLoop *loop = g_main_loop_new(nullptr, FALSE);
    auto log = [](const std::string &m) { line("\"ev\":\"log\",\"msg\":\"" + esc(m) + "\""); };
    Central central(bus, g_main_context_default(), "/org/bluez/" + adapter, log);
    central.start();

    std::map<Bytes, Target> targets;
    std::string list;
    for (auto &s : serials) {
        Bytes key = protocol::encode_serial(s);
        targets[key].key = key;
        list += (list.empty() ? "\"" : ",\"") + esc(s) + "\"";
    }
    char when[32];
    time_t now_s = time(nullptr);
    strftime(when, sizeof(when), "%Y-%m-%dT%H:%M:%S", localtime(&now_s));
    line("\"ev\":\"start\",\"wall\":\"" + std::string(when) + "\",\"targets\":[" + list +
         "],\"mac\":\"" + proto::hex(central.mac) + "\"");

    struct Ctx {
        Central &central;
        std::map<Bytes, Target> &targets;
        bool topology;
        int ask_after_s, ask_only;
        Bytes pack_probe, pack_key;     // --pack-test: probe serial4, node it goes to
        int pack_type;
        int pack_step = 0;
        int n = 0;
    } ctx{central, targets, topology, ask_after_s, ask_only,
          pack_probe.empty() ? Bytes() : protocol::probe_serial_bytes(pack_probe), protocol::encode_serial(serials[0]),
          pack_type};
    if (!pack_probe.empty() && ctx.pack_probe.empty()) {
        fprintf(stderr, "bad probe serial %s\n", pack_probe.c_str());
        return 2;
    }

    g_timeout_add(50, [](gpointer p) -> gboolean {
        auto &c = *static_cast<Ctx *>(p);
        auto tables = c.central.tables();
        for (auto &kv : c.targets) {
            Target &tg = kv.second;
            auto obs = tables.nodes.find(tg.key);
            if (obs == tables.nodes.end()) continue;
            if (obs->second.body != tg.advert) {
                tg.advert = obs->second.body;
                line("\"ev\":\"advert\",\"src\":\"" + esc(protocol::serial10_str(tg.key)) + "\",\"rssi\":" +
                     std::to_string(obs->second.rssi) + ",\"hex\":\"" + proto::hex(tg.advert) + "\"");
            }
            if (!tg.opened) {
                tg.opened = true;
                c.central.open_link(tg.key, "node", obs->second.addr_type, obs->second.addr);
                line("\"ev\":\"open\",\"src\":\"" + esc(protocol::serial10_str(tg.key)) + "\",\"addr\":\"" +
                     proto::hex(obs->second.addr) + "\"");
            }
        }
        for (auto &r : c.central.collect_links()) {
            auto it = c.targets.find(r.key);
            if (it == c.targets.end()) continue;
            Target &tg = it->second;
            std::string src = esc(protocol::serial10_str(r.key));
            if (r.state != tg.state || r.params != tg.params) {
                if (r.state == "ready" && tg.state != "ready") tg.ready_at = core::ticks_ms();
                tg.state = r.state;
                tg.params = r.params;
                line("\"ev\":\"link\",\"src\":\"" + src + "\",\"state\":\"" + esc(r.state) + "\",\"mtu\":" +
                     std::to_string(r.mtu) + ",\"params\":\"" + esc(r.params) + "\"");
            }
            for (auto &rx : r.rx)
                line("\"ev\":\"rx\",\"src\":\"" + src + "\",\"sub\":\"" + esc(rx.first) + "\",\"len\":" +
                     std::to_string(rx.second.size()) + ",\"hex\":\"" + proto::hex(rx.second) + "\"");
            if (c.topology && r.state == "ready" && !tg.asked &&
                core::ticks_ms() - tg.ready_at >= c.ask_after_s * 1000LL) {
                // The only writes: who this node links (node list + topology).
                tg.asked = true;
                std::vector<Bytes> asks;
                if (c.ask_only != protocol::MSG_READ_NETWORK_TOPOLOGY)
                    asks.push_back(protocol::build_request(protocol::MSG_READ_NODE_LIST, Bytes(1, '\0')));
                if (c.ask_only != protocol::MSG_READ_NODE_LIST)
                    asks.push_back(protocol::build_request(protocol::MSG_READ_NETWORK_TOPOLOGY, tg.key));
                for (const Bytes &f : asks) {
                    c.central.write_link(tg.key, f);
                    line("\"ev\":\"tx\",\"src\":\"" + src + "\",\"len\":" + std::to_string(f.size()) +
                         ",\"hex\":\"" + proto::hex(f) + "\"");
                }
            }
        }
        auto pk = c.targets.find(c.pack_key);
        if (!c.pack_probe.empty() && pk != c.targets.end() && pk->second.state == "ready" && c.pack_step < 4 &&
            core::ticks_ms() - pk->second.ready_at >= 10000LL * (c.pack_step + 1)) {
            auto req = [&] {
                return c.pack_type == protocol::MSG_READ_NODE_LIST
                    ? protocol::build_request(protocol::MSG_READ_NODE_LIST, Bytes(1, '\0'))
                    : protocol::build_request(protocol::MSG_READ_SESSION_INFO, c.pack_probe);
            };
            std::vector<std::pair<std::string, Bytes>> writes;     // (test, one write)
            if (c.pack_step == 0) {
                for (int k = 0; k < 3; k++) writes.push_back({"separate", req()});
            } else if (c.pack_step == 1) {
                writes.push_back({"packed3", req() + req() + req()});
            } else if (c.pack_step == 2) {
                Bytes a = req(), b = req();
                writes.push_back({"split", a + b.substr(0, b.size() / 2)});
                writes.push_back({"split", b.substr(b.size() / 2)});
            }
            for (auto &w : writes) {
                c.central.write_link(c.pack_key, w.second);
                line("\"ev\":\"tx\",\"test\":\"" + w.first + "\",\"src\":\"" +
                     esc(protocol::serial10_str(c.pack_key)) + "\",\"len\":" + std::to_string(w.second.size()) +
                     ",\"hex\":\"" + proto::hex(w.second) + "\"");
            }
            c.pack_step++;
        }
        if (++c.n % 200 == 0) c.central.prune(core::ticks_ms(), 120000);
        return G_SOURCE_CONTINUE;
    }, &ctx);
    g_unix_signal_add(SIGINT, [](gpointer l) -> gboolean { g_main_loop_quit(static_cast<GMainLoop *>(l)); return G_SOURCE_REMOVE; }, loop);
    g_unix_signal_add(SIGTERM, [](gpointer l) -> gboolean { g_main_loop_quit(static_cast<GMainLoop *>(l)); return G_SOURCE_REMOVE; }, loop);
    g_main_loop_run(loop);
    central.shutdown();
    line("\"ev\":\"stop\"");
    if (g_out != stdout) fclose(g_out);
    return 0;
}
