// Ethernet over a W5500 on SPI (the Seeed XIAO W5500 adapter). While it has
// an address the unit's WiFi is off; when the link or the address goes, WiFi
// comes back.
#pragma once

#include <string>

#include "unit_settings.h"

namespace eth {

// Call after wifi::start (which sets up the network stack). Logs and gives up
// if no W5500 answers.
void start(const core::Settings &s);

bool link_up();
std::string ip();               // "" while it has no address

}  // namespace eth
