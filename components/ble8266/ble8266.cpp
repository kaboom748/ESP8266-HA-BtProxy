// SPDX-License-Identifier: GPL-3.0-only
#include "ble8266.h"
#include "esphome/components/bluetooth_proxy/bluetooth_proxy.h"
#include "esphome/components/ble8266/update_guard.h"
#include "esphome/core/log.h"
#include <Arduino.h>
extern "C" {
#include <user_interface.h>
}

#if F_CPU != 160000000L || MMU_IRAM_SIZE != 0xC000 || MMU_ICACHE_SIZE != 0x4000 || defined(MMU_IRAM_HEAP)
#error "BLE8266 requires 160 MHz, 48 KiB IRAM, 16 KiB cache, no shared heap"
#endif

namespace esphome::ble8266_tracker {
static const char *const TAG = "ble8266";


void Receiver::setup() {
  watch_updates();
  if (subscribed_) subscribed_->publish_state(false);
  if (memory_protection_) memory_protection_->publish_state(false);
  ESP_LOGI(TAG, "BLE8266 receive only, bank=%08x SDK=%s MHz=%u", unsigned(uintptr_t(ble8266_bank)),
           system_get_sdk_version(), ESP.getCpuFreqMHz());
}

using Budget = ::ble8266::ScanBudget;

void Receiver::check_memory_(uint32_t now) {
  if (budget_.sample_due(now, pending_.active)) {
    budget_.sample(now, ESP.getFreeHeap(), ESP.getMaxFreeBlockSize());
    if (budget_.mode == Budget::HOLD) ++held_;
  }
  const bool paused = budget_.paused(now);
  if (memory_protection_ && memory_protection_->state != paused) memory_protection_->publish_state(paused);
}

void Receiver::stats_() {
  last_min_ = budget_.min_block;
  budget_.min_block = ESP.getMaxFreeBlockSize();
  ESP_LOGI(TAG, "windows=%u/%u/%u valid=%u/%u/%u bthome=%u sent=%u dropped=%u busy=%u errors=%u",
           windows_[0],windows_[1],windows_[2],received_[0],received_[1],received_[2],bthome_,sent_,
           dropped_,refused_,errors_);
  ESP_LOGI(TAG, "subscriber=%u wifi_loss=%u heap=%u min_block=%u reduced=%u holds=%u heap_drops=%u wake_retries=%u",
           last_subscribed_,wifiloss_,ESP.getFreeHeap(),last_min_,reduced_,held_,heap_drops_,wake_retries_);
  next_counter_ = 0;
}

// Spread changes over separate API loops. Match COUNTERS + GAUGES in the schema.
void Receiver::publish_one_(uint32_t now) {
  if (int32_t(now - publish_at_) < 0) return;
  while (next_counter_ < COUNTER_COUNT) {
    auto i = next_counter_++;
    auto *sensor = sensors_[i];
    if (!sensor) continue;
    float value;
    switch (i) {
      case 0: value = received_[0]+received_[1]+received_[2]; break;
      case 1: value = windows_[0]+windows_[1]+windows_[2]; break;
      case 2: value = errors_; break;
      case 3: value = sent_; break;
      case 4: value = dropped_; break;
      case 5: value = wifiloss_; break;
      case 6: value = bthome_; break;
      case 7: value = reduced_; break;
      case 8: value = held_; break;
      case 9: value = refused_; break;
      case 10: value = last_min_; break;
      default: value = ESP.getFreeHeap(); break;
    }
    if (sensor->has_state() && sensor->state == value) continue;
    sensor->publish_state(value);
    publish_at_ = now + 250;
    break;
  }
}

// Count service-data signatures only. Decoding and keys stay in Home Assistant.
static bool is_bthome(const ::ble8266::Packet &packet) {
  for (unsigned pos=8; pos<packet.len; ) {
    const unsigned size=packet.pdu[pos++];
    if (!size || pos+size>packet.len) break;
    if (size>=4 && packet.pdu[pos]==0x16) {
      const unsigned uuid=packet.pdu[pos+1] | (unsigned(packet.pdu[pos+2])<<8);
      if (uuid==0xfcd2 || uuid==0x181c || uuid==0x181e) return true;
    }
    pos+=size;
  }
  return false;
}

void Receiver::publish_advertisement_(uint32_t now) {
  auto *proxy = bluetooth_proxy::global_bluetooth_proxy;
  if (!proxy->has_advertisement_listener() || (pending_.active && pending_.stale(now, proxy->subscription_id()))) {
    if (pending_.active) {
      if (!pending_.blocked) ++heap_drops_;
      ++dropped_;
      pending_.active = false;
    }
    return;
  }
  // A pending frame has its own short deadline. While scanning is held,
  // allow one send attempt per fresh sample. Keep the normal TX margin
  // below, even when the larger resume-scan margin has not yet been met.
  if (budget_.mode == Budget::HOLD && (!pending_.active || !budget_.tx_room)) return;
  if (!pending_.can_try(now)) return;
  // Check at publication time, after the radio returned to Wi-Fi. A short
  // low-memory interval cannot overwrite the single deferred packet.
  const auto free = ESP.getFreeHeap();
  const auto block = ESP.getMaxFreeBlockSize();
  budget_.sample(now, free, block);
  if (!Budget::room(free, block)) {
    if (!pending_.active) ++held_;  // retries were counted in check_memory_
    pending_.hold(now, proxy->subscription_id());
    return;
  }
  // Wait for room before encoding. Retain one unsent advertisement in
  // the original Packet, with its original deadline and subscription.
  if (!proxy->api_ready_for_advertisement()) {
    pending_.wait_for_api(now, proxy->subscription_id());
    return;
  }
  // Never retry after handing the frame to ESPHome, even on TCP failure.
  pending_.active = false;
  if (proxy->publish(packet_.pdu, packet_.len,
                     packet_.signal.dbm(BLE8266_RSSI_OFFSET_DB))) {
    ++sent_;
  } else {
    ++dropped_;
    budget_.defer(now, 50);
  }
}

void Receiver::terminate_cycle_(int result) {
  active_ = false;
  if (frequent_()) fast_.start();
  else fast_.stop();
  if (wake_retries_ != radio_.pm0_retries()) {
    wake_retries_ = radio_.pm0_retries();
    recovery_ = 4;
  }
  if (result != 2 || rx_ < 0) {
    bool busy = result == -1 || rx_ == -2;
    if (busy) ++refused_; else ++errors_;
    if (result == -2 || rx_ == -6 || rx_ == -1 || (!busy && ++failures_ >= 5)) stopped_ = true;
    if (stopped_ || (busy ? refused_ : errors_) <= 3)
      ESP_LOGW(TAG,"Cycle result=%d rx=%d reason=%s paused=%u",result,rx_,radio_.last_error().text,stopped_);
    recovery_ = 4;
    const uint32_t now = millis();
    const unsigned delay_ms = busy ? (frequent_() ? 12 : 100) : 500;
    due_ = now + delay_ms;
    budget_.defer(now, delay_ms);
    return;
  }
  failures_ = 0;
  const unsigned k = channel_-37;
  ++windows_[k];
  if (budget_.mode == Budget::LIGHT) ++reduced_;
  if (rx_ == 1) {
    ++received_[k];
    if (is_bthome(packet_)) ++bthome_;
    publish_advertisement_(millis());
  }
  next_ch_ = (next_ch_+1) % 3;
  channel_ = 37 + next_ch_;
  unsigned wait = interval_ms_;
  if (recovery_) {
    --recovery_;
    if (wait < 8) wait = 8;
  }
  due_ = millis() + budget_.wait(wait) + (os_random() % (frequent_() ? 2 : 11));
}

void Receiver::loop() {
  // Never log, yield, send to HA, or allocate while tuned away from the AP.
  if (active_) {
    const int result = radio_.poll();
    if (result == 1) {
      unsigned span = scan_us_;
      if ((!last_subscribed_ || recovery_) && span > 1650) span = 1650;
      rx_ = ::ble8266::rx_window(channel_,packet_,budget_.span(span));
      radio_.finish();
    } else if (result != 0) {
      terminate_cycle_(result);
    }
    return;
  }
  const uint32_t now = millis();
  const bool subscribed = bluetooth_proxy::global_bluetooth_proxy->has_advertisement_listener();
  if (subscribed != last_subscribed_) {
    last_subscribed_ = subscribed;
    if (subscribed_) subscribed_->publish_state(subscribed);
  }
  if (wifi_station_get_connect_status() != STATION_GOT_IP) {
    radio_.station_offline();
    if (pending_.active) ++dropped_;
    pending_.active = false;
    fast_.stop();
    if (online_) { ++wifiloss_; online_ = false; }
    return;
  }
  if (!online_) {
    online_ = true;
    if (stopped_ && rx_ != -6 && rx_ != -1 && radio_.after_reconnect()) {
      stopped_ = checked_ = false;
      failures_ = 0;
      ESP_LOGI(TAG, "WiFi reconnected, repeating BLE preflight");
    }
    ip_info info{};
    wifi_get_ip_info(STATION_IF, &info);
    const auto *ip = reinterpret_cast<const uint8_t *>(&info.ip.addr);
    ESP_LOGI(TAG, "WiFi %u.%u.%u.%u channel=%u",ip[0],ip[1],ip[2],ip[3],wifi_get_channel());
    due_ = now + 4500;
    publish_at_ = now;
    report_ = now + 10000;
  }
  check_memory_(now);
  if (frequent_() && !updating()) fast_.start();
  else fast_.stop();
  if (updating()) {
    budget_.defer(now, 250);
    return;
  }
  if (int32_t(now-report_) >= 0) {
    report_ = now + 15000;
    stats_();
    publish_at_ = now + 250;
    return;
  }
  if (pending_.active) {
    publish_advertisement_(now);
    return;
  }
  if (budget_.mode != Budget::HOLD) publish_one_(now);
  if (stopped_ || !budget_.ready(now) || int32_t(now-due_) < 0) return;
  if (checked_ && !subscribed) return;
  // Diverting the radio changes the UART clock. Wait for logs to drain.
  if ((U0S >> USTXC) & 0xffu) return;
  if (!checked_) {
    checked_ = true;
    stopped_ = !::ble8266::rx_ready();
    ESP_LOGI(TAG, "Receiver preflight=%s, free=%u, largest=%u", stopped_ ? "FAIL" : "OK",
             ESP.getFreeHeap(), ESP.getMaxFreeBlockSize());
    due_ = now + 100;
    return;
  }
  rx_ = 0;
  if (!radio_.start()) {
    recovery_ = 4;
    const unsigned delay_ms = frequent_() ? 12 : 300;
    due_ = now + delay_ms;
    budget_.defer(now, delay_ms);
    if (++refused_ <= 3) ESP_LOGW(TAG,"Waiting for radio: %s",radio_.last_error().text);
    return;
  }
  active_ = true;
  fast_.start();
}
}  // namespace esphome::ble8266_tracker
