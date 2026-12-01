// Why the unit restarted: the reset reason, a crash's description (from the
// panic handler), how long the previous run lasted and its last log lines.
// Kept in RTC memory, which survives every reset except losing power.
#pragma once

#include <cstdint>

struct cJSON;

namespace reset_log {

void init();                            // first thing at boot, before anything logs
void report();                          // logs what happened (once the log hook is in)
void line(const char *text);            // a log line (any task); kept across a reset
void uptime(uint32_t seconds);          // called every second

// {reason, detail, prev_uptime_s, boots, last_lines}
cJSON *to_json();

}  // namespace reset_log
