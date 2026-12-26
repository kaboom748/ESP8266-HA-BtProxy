// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <stdint.h>

namespace ble8266 {

// Single foreground owner of the SDK freedom TX callback. The caller must
// keep polling a started cycle until a terminal result, even when going offline.
class WifiLease {
 public:
  bool start();
  // 0 pending, 1 run RX now, 2 finished, -1 retry later, -2 stop.
  int poll();
  // Only a completed PM=0 retry failure can recover on a new association.
  void station_offline();
  bool after_reconnect();
  // Always call immediately after a 1, even if RX failed. Then poll for PM=0.
  bool finish();
  struct Reason { char text[24]; };
  Reason last_error() const;
  uint32_t pm0_retries() const { return retries_; }
  uint32_t pm_timeouts() const { return timeouts_; }

 private:
  enum class Phase : uint8_t { IDLE, SLEEP_TX, ACQUIRE, LOAN, WAKE_RETRY, WAKE_TX, WAIT_DOWN, WAIT_UP, FAULT };
  Phase phase_{Phase::IDLE};
  const char *error_{};  // flash string, only copied for diagnostics
  uint8_t own_[6]{}, bssid_[6]{}, home_{}, wake_attempts_{};
  uint32_t ip_{}, mask_{}, gateway_{}, divider_{}, retune_{}, enable_{};
  int16_t offset_{};
  uint32_t since_{}, retries_{}, timeouts_{};
  bool expired_{}, captured_{}, fatal_{};

  bool context_() const;
  bool queue_(bool sleep);
  bool acquire_();
  bool release_();
  void wake_();
  int settle_();
  int fault_(const char *reason);
};

}  // namespace ble8266
