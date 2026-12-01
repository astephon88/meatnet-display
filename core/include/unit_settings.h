// Unit settings: every unit's keys and defaults (the JSON format the web
// page and the settings files use), radio settings included. Loading/saving them (JSON in NVS or a
// file) is the platform's job; the Node and the rest of core read this.
#pragma once

#include <string>
#include <vector>

struct cJSON;

namespace core {

struct MeaterProbe {
    std::string addr;           // "AA:BB:CC:DD:EE:FF"
    int id = 8;                 // probe ID 1..8 shown in the app
    int color = 0;
};

struct Reading {
    std::string dev;            // "probe:1000ABCD", "node:G000001CA8", ...
    std::string field;          // "core", "surface", "ambient", "t1".., "temp", ...
    std::string label;
};

// Waveshare ESP32-S3-LCD-1.28 (non-touch) defaults.
struct Pins {
    int sck = 10, mosi = 11, dc = 8, cs = 9, rst = 12, bl = 40, spi = 2;
    int baud = 80000000;
    int rotation = 0;
};

// W5500 Ethernet on its own SPI bus; Seeed XIAO W5500 adapter defaults
// (irq -1 = poll, rst -1 = the board's own reset circuit).
struct EthPins {
    int sck = 7, miso = 8, mosi = 9, cs = 2, irq = 10, rst = -1, spi = 3;
    int mhz = 20;
};

struct Settings {
    std::string role = "standalone";    // "standalone", "app" or "field"
    std::string split_peer;             // field unit: app unit host/IP, "" = beacon
    std::string split_key;              // secret
    int split_port = 7389;
    std::string wifi_ssid;
    std::string wifi_password;          // secret
    std::string ap_password;            // secret; "" = open setup network
    std::string hostname = "meatnet";
    std::string serial;                 // "" = derived from the MAC
    std::string dis_model = "Timer REL-00001";
    std::string dis_firmware = "v2.6.0";
    std::string unit = "c";
    std::string layout = "rotate";      // "rotate" or "quad"
    int rotate_s = 5;
    int brightness = 80;
    bool screen = true;
    bool status_page = true;
    std::vector<Reading> readings;
    std::vector<std::string> linked_probes;     // probe serials (hex) to link to
    std::vector<std::string> upstream_node;     // node serials to link to
    std::string repeat_adverts = "all";         // "all", "linked" or "off"
    bool meatnet_peer = true;           // heartbeats, link tables, connect notices
    // Also push our status/heartbeats/syncs and association to the upstream
    // node (Gauge firmware before late 2026 drops nodes that do this).
    bool upstream_push = true;
    int push_mask = 63;                 // which kinds (core::PushKind bits)
    int max_conn = 4;
    int linked_scan_duty = 20;          // % of the time scanning while links are up
    int inbound_reserve = 1;            // connections kept free for phones
    bool meater_bridge = false;
    std::vector<MeaterProbe> meater_probes;
    // Also advertise bridged MEATERs as a direct (non-connectable) probe, so
    // apps discover them.
    bool meater_direct_adverts = true;
    bool standby = false;
    int auto_standby_min = 0;           // 0 = off
    int battery_pin = 1;                // ADC pin of the battery divider, -1 = none
    double battery_divider = 3.0;       // V(bat) / V(pin): 200k/100k on the Waveshare
    Pins pins;
    // Ethernet: while it has an address, WiFi (and the setup network) is off.
    bool ethernet = false;
    EthPins eth_pins;
    // ESP32 radio
    int supervision_probe_ms = 6000;
    int supervision_node_ms = 20000;
    int peer_latency_max = 0;
    int node_interval_max_ms = 250;     // cap on a node's interval (0 = as it asks)
    std::string coex = "bt";            // "bt", "balance" or "wifi"
};

// Merges the keys present in `obj` into `s`: unknown keys and values of the
// wrong type are ignored, "pins" and "eth_pins" merge key by key, and a single
// upstream_node string (older settings files) becomes a list.
void merge_settings(Settings &s, const cJSON *obj);
void merge_settings(Settings &s, const std::string &json);

// All keys as JSON. With `secrets` false, split_key,
// wifi_password and ap_password become "<name>_set": true/false.
cJSON *settings_to_json(const Settings &s, bool secrets);

// A settings change from the web page (POST /api/config): checks every key
// present (unknown keys are ignored) and applies them all,
// or none with `err` set. `reboot` tells whether a changed key only takes
// effect after a restart. Secrets: an empty split_key keeps the saved one;
// wifi_password and ap_password may be "" (open network) or 8-63 characters.
bool apply_config(Settings &s, const cJSON *req, std::string &err, bool &reboot);

}  // namespace core
