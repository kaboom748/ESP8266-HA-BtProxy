// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include "rssi.h"

extern "C" uint32_t ble8266_bank[8194];

namespace ble8266 {
struct Packet {
  uint8_t pdu[44];  // Dewhitened advertising header + payload, no CRC
  uint8_t len;
  RssiSample signal{};
};

// Passive scanner only. The caller owns PM signalling and home-channel restore.
// Run rx_ready() before the first borrow, outside timing-sensitive work.
bool rx_ready();
// 1 = CRC-valid legacy ADV (types 0, 2 or 6), 0 = no usable packet.
// -1 = channel / static prerequisite, -2 = radio busy, -3 = tuning failure,
// -4 = PBUS setup, -5 = clock transition, -6 = state restoration / guard,
// -7 = RX gate unexpectedly open, -8 = acquisition fault.
// Always restore the Wi-Fi radio even after a failed attempt.
int rx_window(uint8_t channel, Packet &out, unsigned window_us);
}  // namespace ble8266
