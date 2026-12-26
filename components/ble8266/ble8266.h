// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/binary_sensor/binary_sensor.h"

#include "wifi_lease.h"
#include "ble_rx.h"
#include "scan_budget.h"

namespace esphome::ble8266_tracker {
class Receiver : public Component {
 public:
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI; }
  void set_interval_ms(uint32_t n) { interval_ms_ = n; }
  void set_scan_window(uint16_t us) { scan_us_ = us; }
  void set_counter(unsigned i, sensor::Sensor *s) { if (i < COUNTER_COUNT) sensors_[i] = s; }
  void set_subscribed(binary_sensor::BinarySensor *s) { subscribed_ = s; }
  void set_memory_protection(binary_sensor::BinarySensor *s) { memory_protection_ = s; }
  void setup() override;
  void loop() override;
 private:
  void stats_();
  void publish_one_(uint32_t now);
  void check_memory_(uint32_t now);
  void publish_advertisement_(uint32_t now);
  void terminate_cycle_(int result);
  bool frequent_() const { return checked_ && !stopped_ && budget_.mode != ::ble8266::ScanBudget::HOLD &&
                                 last_subscribed_ && interval_ms_ < 12; }
  ::ble8266::WifiLease radio_;
  ::ble8266::Packet packet_{};
  HighFrequencyLoopRequester fast_;
  static constexpr unsigned COUNTER_COUNT = 12;
  sensor::Sensor *sensors_[COUNTER_COUNT]{};
  ::ble8266::ScanBudget budget_;
  ::ble8266::PendingAdvertisement pending_;
  uint32_t reduced_{}, held_{}, heap_drops_{}, last_min_{}, publish_at_{}, bthome_{};
  uint8_t next_counter_{COUNTER_COUNT};
  binary_sensor::BinarySensor *subscribed_{};
  binary_sensor::BinarySensor *memory_protection_{};
  bool last_subscribed_{};
  bool active_{}, stopped_{}, online_{}, checked_{};
  uint8_t channel_{38}, failures_{};
  uint16_t scan_us_{10000};
  uint8_t recovery_{};
  uint32_t wake_retries_{};
  int rx_{};
  unsigned next_ch_{1};
  uint32_t due_{}, report_{}, interval_ms_{1}, errors_{}, refused_{}, sent_{}, dropped_{},
           wifiloss_{}, windows_[3]{}, received_[3]{};
};
}  // namespace esphome::ble8266_tracker
