// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

namespace ble8266 {
struct RssiSample {
  uint32_t power{};
  uint8_t channel{}, clips{};
  static constexpr int unpack(uint32_t x) {
    return int((x & 1023u) ^ 512u) - 512;
  }
  // Split log2(power) at the leading bit. A linear fractional octave
  // underestimates 10*log10(power) by at most 0.26 dB. The quadratic
  // correction keeps the error below 0.05 dB before rounding.
  static constexpr int db_x100(uint32_t p) {
    if (!p) return 0;
    const int exponent = 31 - __builtin_clz(p);
    const unsigned fraction = ((p << (31 - exponent)) >> 23) & 255u;
    const unsigned scaled = fraction * (301u * 256 + 103u * (256 - fraction));
    return exponent * 301 + int((scaled + 32768u) >> 16);
  }
  // Receiver-specific intercept for rxGain=3. See RSSI.md. Keep the
  // RSSI in the original packet, independent of any advertised TX power.
  static constexpr int kInterceptDb = -113;
  constexpr int8_t dbm(int trim = 0) const {
    if (!power || channel < 37 || channel > 39) return -127;
    // Close signals can saturate this fixed gain. The observed power is
    // then only a lower bound. Never infer an extra gain from clip count.
    const int db = (db_x100(power) + 50) / 100 + kInterceptDb + trim;
    return int8_t(db < -126 ? -126 : db > -1 ? -1 : db);
  }
  // Use the same 32-bit access address on every validated legacy advertisement.
  // Read two complex samples per symbol after capture and RF restoration.
  template<class Words>
  static constexpr RssiSample measure(const Words &raw, uint32_t count, uint32_t at, uint8_t ch) {
    if (count > 8192 || at >= count || count - at < 640 || ch < 37 || ch > 39) return {};
    int si = 0, sq = 0;
    uint32_t total = 0;
    uint8_t clips = 0;
    for (unsigned i = 0; i < 64; ++i) {
      const uint32_t w = raw[at + 5 + 10 * i];
      const int a = unpack(w), b = unpack(w >> 10);
      si += a;
      sq += b;
      total += a*a + b*b;
      if (a == -512 || a == 511 || b == -512 || b == 511) ++clips;
    }
    // Each sum is in [-32768, 32704]. Add the squares as unsigned.
    const uint32_t dc = (uint32_t(si*si) + uint32_t(sq*sq) + 32u) >> 6;
    return {(total - dc + 32u) >> 6, ch, clips};
  }
};
}  // namespace ble8266
