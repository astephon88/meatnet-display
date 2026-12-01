#include "reset_log.h"

#include <cstring>
#include <string>
#include <vector>

#include "cJSON.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_private/panic_internal.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace reset_log {

static const char *TAG = "main";
static constexpr uint32_t kMagic = 0x4d4e5231;          // "MNR1"
static constexpr uint32_t kCrashSet = 0x43525348;
static constexpr int kLines = 12, kLineLen = 112;

struct Rtc {
    uint32_t magic;
    uint32_t boots;             // since power-on
    uint32_t uptime_s;
    uint32_t crash_set;         // kCrashSet: `crash` holds the panic handler's text
    char crash[160];
    uint32_t next;              // next slot in `lines`
    char lines[kLines][kLineLen];
};
static RTC_NOINIT_ATTR Rtc g_rtc;
static portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
static bool g_ready = false;

// What the previous run left.
static esp_reset_reason_t g_reason;
static bool g_have_prev = false;
static uint32_t g_prev_uptime = 0, g_boots = 1;
static std::string g_detail;
static std::vector<std::string> g_prev_lines;

static const char *reason_text(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_EXT: return "reset pin";
    case ESP_RST_SW: return "software restart";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT: return "interrupt watchdog";
    case ESP_RST_TASK_WDT: return "task watchdog";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_BROWNOUT: return "brownout (supply voltage dropped)";
    case ESP_RST_SDIO: return "SDIO";
    case ESP_RST_USB: return "USB";
    case ESP_RST_JTAG: return "JTAG";
    case ESP_RST_EFUSE: return "eFuse error";
    case ESP_RST_PWR_GLITCH: return "power glitch";
    case ESP_RST_CPU_LOCKUP: return "CPU lockup";
    default: return "unknown";
    }
}

static std::string bounded(const char *s, size_t n) { return std::string(s, strnlen(s, n)); }

void init()
{
    g_reason = esp_reset_reason();
    // RTC memory holds garbage after power-on; the magic and index say
    // whether it is ours.
    g_have_prev = g_reason != ESP_RST_POWERON && g_rtc.magic == kMagic && g_rtc.next < kLines;
    if (g_have_prev) {
        g_prev_uptime = g_rtc.uptime_s;
        g_boots = g_rtc.boots + 1;
        if (g_rtc.crash_set == kCrashSet) g_detail = bounded(g_rtc.crash, sizeof(g_rtc.crash));
        for (int i = 0; i < kLines; i++) {
            std::string l = bounded(g_rtc.lines[(g_rtc.next + i) % kLines], kLineLen);
            while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
            if (!l.empty()) g_prev_lines.push_back(l);
        }
    }
    memset(&g_rtc, 0, sizeof(g_rtc));
    g_rtc.magic = kMagic;
    g_rtc.boots = g_boots;
    g_ready = true;
}

static std::string duration(uint32_t s)
{
    char buf[32];
    if (s >= 3600) snprintf(buf, sizeof(buf), "%uh %um", (unsigned)(s / 3600), (unsigned)(s % 3600 / 60));
    else snprintf(buf, sizeof(buf), "%um %us", (unsigned)(s / 60), (unsigned)(s % 60));
    return buf;
}

void report()
{
    if (!g_have_prev) {
        ESP_LOGI(TAG, "started: %s", reason_text(g_reason));
        return;
    }
    ESP_LOGW(TAG, "restarted: %s%s%s; previous run %s (boot %u since power on)", reason_text(g_reason),
             g_detail.empty() ? "" : ": ", g_detail.c_str(), duration(g_prev_uptime).c_str(), (unsigned)g_boots);
}

void line(const char *text)
{
    if (!g_ready) return;
    portENTER_CRITICAL_SAFE(&g_mux);
    strlcpy(g_rtc.lines[g_rtc.next], text, kLineLen);
    g_rtc.next = (g_rtc.next + 1) % kLines;
    portEXIT_CRITICAL_SAFE(&g_mux);
}

void uptime(uint32_t seconds) { g_rtc.uptime_s = seconds; }

cJSON *to_json()
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "reason", reason_text(g_reason));
    cJSON_AddStringToObject(o, "detail", g_detail.c_str());
    if (g_have_prev) cJSON_AddNumberToObject(o, "prev_uptime_s", g_prev_uptime);
    else cJSON_AddNullToObject(o, "prev_uptime_s");
    cJSON_AddNumberToObject(o, "boots", g_boots);
    cJSON *a = cJSON_AddArrayToObject(o, "last_lines");
    for (auto &l : g_prev_lines) cJSON_AddItemToArray(a, cJSON_CreateString(l.c_str()));
    return o;
}

}  // namespace reset_log

// The panic handler (linked with --wrap): note what happened in RTC memory,
// then let the real handler print it and reset. Runs from IRAM with the flash
// cache possibly off, so only plain copies.
extern "C" void __real_esp_panic_handler(panic_info_t *info);

static void IRAM_ATTR put(char *&p, char *end, const char *s)
{
    while (s && *s && p < end) *p++ = *s++;
}

extern "C" void IRAM_ATTR __wrap_esp_panic_handler(panic_info_t *info)
{
    using reset_log::g_rtc;
    char *p = g_rtc.crash, *end = g_rtc.crash + sizeof(g_rtc.crash) - 1;
    put(p, end, g_panic_abort && g_panic_abort_details ? g_panic_abort_details : info->reason);
    static const char DRAM_ATTR hex[] = "0123456789abcdef", at[] = " at 0x", in[] = " (task ", close[] = ")";
    if (!g_panic_abort && info->addr) {
        put(p, end, at);
        uintptr_t a = reinterpret_cast<uintptr_t>(info->addr);
        for (int i = 0; i < 8 && p < end; i++) *p++ = hex[(a >> (28 - 4 * i)) & 0xf];
    }
    if (const char *task = pcTaskGetName(nullptr)) {
        put(p, end, in);
        put(p, end, task);
        put(p, end, close);
    }
    *p = '\0';
    g_rtc.crash_set = reset_log::kCrashSet;
    __real_esp_panic_handler(info);
}
