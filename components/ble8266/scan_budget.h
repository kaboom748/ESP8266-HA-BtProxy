// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

namespace ble8266 {
// Only applies to optional scans and best-effort notifications to the API.
// RX uses fixed storage. Leave room for a TCP segment, pbuf and Wi-Fi
// control traffic. These are scheduling margins, not heap reservations.
struct ScanBudget {
  enum Mode : uint8_t { NORMAL, LIGHT, HOLD };
  static constexpr uint32_t FULL_BLOCK = 3200;
  static constexpr uint32_t NET_BLOCK = 1792;
  static constexpr uint32_t NET_FREE = 3072;
  static constexpr uint32_t SAMPLE_MS = 125;
  static constexpr uint32_t RETRY_MS = 250;
  static constexpr uint32_t PENDING_RETRY_MS = 50;
  Mode mode{NORMAL};
  uint32_t sampled_at{}, retry_at{}, min_block{UINT32_MAX}, hold_start{};
  uint32_t light_since{};
  bool sampled{}, retry{}, tx_room{};
  bool stable_light{}, light_candidate{};

  static constexpr bool room(uint32_t free, uint32_t largest) {
    return free >= NET_FREE && largest >= NET_BLOCK;
  }
  static constexpr Mode choose(Mode last, uint32_t free, uint32_t largest) {
    if (!room(free, largest) || (last == HOLD && (free < 3456 || largest < 2048))) return HOLD;
    if (free < 5120 || largest < FULL_BLOCK ||
        (last != NORMAL && (free < 5504 || largest < FULL_BLOCK + 256))) return LIGHT;
    return NORMAL;
  }
  constexpr bool sample_due(uint32_t now, bool pending = false) const {
    const auto wait_ms = mode != HOLD ? SAMPLE_MS : pending ? PENDING_RETRY_MS : RETRY_MS;
    return !sampled || uint32_t(now - sampled_at) >= wait_ms;
  }
  constexpr void sample(uint32_t now, uint32_t free, uint32_t largest) {
    if (largest < min_block) min_block = largest;
    sampled = true;
    sampled_at = now;
    tx_room = room(free, largest);
    Mode next = choose(mode, free, largest);
    if (next == HOLD && mode != HOLD) hold_start = now;
    // A fragmented heap can stay just below FULL_BLOCK even when there
    // is ample total memory. Keep the reduced budget active, but
    // recover part of the scan duty cycle after two steady samples.
    const bool candidate = next == LIGHT && free >= 5504 && largest >= NET_BLOCK + 1024;
    if (candidate && !light_candidate) light_since = now;
    light_candidate = candidate;
    stable_light = candidate && uint32_t(now - light_since) >= 2 * SAMPLE_MS;
    mode = next;
  }
  // Exclude short stalls from the sustained low-memory alert.
  constexpr bool paused(uint32_t now) const {
    return mode == HOLD && uint32_t(now - hold_start) >= 750;
  }
  constexpr void defer(uint32_t now, uint32_t wait) {
    retry_at = now + wait;
    retry = true;
  }
  constexpr bool ready(uint32_t now) {
    if (retry && int32_t(now - retry_at) < 0) return false;
    retry = false;
    return mode != HOLD;
  }
  constexpr uint32_t span(uint32_t us) const {
    const uint32_t limit = stable_light ? 8500 : 5000;
    return mode == LIGHT && us > limit ? limit : us;
  }
  constexpr uint32_t wait(uint32_t ms) const {
    const uint32_t floor = stable_light ? 3 : 9;
    return mode == LIGHT && ms < floor ? floor : ms;
  }
};

// The current Packet already owns the only storage we need. Do not reuse
// it for another scan until it is delivered, expired or unsubscribed.
struct PendingAdvertisement {
  uint32_t captured{}, subscription{};
  uint32_t last_blocked{};
  bool active{}, blocked{};
  constexpr void hold(uint32_t now, uint32_t generation) {
    if (!active) {
      captured = now;
      subscription = generation;
      active = true;
      blocked = false;
    }
  }
  constexpr void wait_for_api(uint32_t now, uint32_t generation) {
    hold(now, generation);
    last_blocked = now;
    blocked = true;
  }
  constexpr bool can_try(uint32_t now) const {
    return !active || !blocked || uint32_t(now - last_blocked) >= 20;
  }
  constexpr bool stale(uint32_t now, uint32_t generation) const {
    return generation != subscription || uint32_t(now - captured) >= 1500;
  }
};
}  // namespace ble8266
