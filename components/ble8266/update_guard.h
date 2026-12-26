// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "esphome/core/defines.h"
#ifdef USE_OTA
#include "esphome/components/ota/ota_backend.h"
#endif

namespace esphome::ble8266_tracker {
#if defined(USE_OTA) && defined(BLE8266_OTA_LISTENER)
// ESPHome's older OTA backends report updates through a global listener.
class UpdateState final : public ota::OTAGlobalStateListener {
 public:
  bool busy{};
  void on_ota_global_state(ota::OTAState state, float, uint8_t, ota::OTAComponent *) override {
    busy = state == ota::OTA_STARTED || state == ota::OTA_IN_PROGRESS;
  }
};
inline UpdateState update_state;
inline void watch_updates() {
  ota::get_global_ota_callback()->add_global_state_listener(&update_state);
}
inline bool updating() { return update_state.busy; }
#else
inline void watch_updates() {}
inline bool updating() {
#ifdef USE_OTA
  return ota::UpdateLock::any_held();
#else
  return false;
#endif
}
#endif
}  // namespace esphome::ble8266_tracker
