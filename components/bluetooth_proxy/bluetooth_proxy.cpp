// SPDX-License-Identifier: GPL-3.0-only
#include "bluetooth_proxy.h"
#include "esphome/components/api/api_connection.h"
#include "esphome/core/log.h"

namespace esphome::bluetooth_proxy {
static BluetoothProxy receiver_bridge;
BluetoothProxy *global_bluetooth_proxy = &receiver_bridge;
static const char *const TAG = "ble8266.api";

#ifdef BLE8266_LEGACY_API
void BluetoothProxy::send_connections_free(api::APIConnection *client) {
  api::BluetoothConnectionsFreeResponse empty{};
  if (client) client->send_message(empty);
}
#endif

void BluetoothProxy::subscribe_api_connection(api::APIConnection *client, uint32_t flags) {
  if ((flags & 1u) == 0) {
    ESP_LOGW(TAG, "Raw advertisement subscription required");
    return;
  }
  subscriber_ = client;
  ++subscription_id_;
  ESP_LOGI(TAG, "Advertisement subscriber connected");
}
void BluetoothProxy::unsubscribe_api_connection(api::APIConnection *client) {
  if (subscriber_ == client) {
    subscriber_ = nullptr;
    ++subscription_id_;
  }
}
bool BluetoothProxy::has_advertisement_listener() const {
  return subscriber_ && !subscriber_->is_marked_for_removal();
}
bool BluetoothProxy::api_ready_for_advertisement() const {
  return has_advertisement_listener() && subscriber_->try_to_clear_buffer(false);
}
void BluetoothProxy::bluetooth_scanner_set_mode(bool active) {
  if (active) ESP_LOGW(TAG, "Active scanning unavailable");
}
bool BluetoothProxy::publish(const uint8_t *pdu, uint8_t len, int8_t rssi) {
  if (!has_advertisement_listener() || !pdu || len < 8 || len > 39 || pdu[1] != len - 2) return false;
  const unsigned type = pdu[0] & 15;
  if (type != 0 && type != 2 && type != 6) return false;
  api::BluetoothLERawAdvertisementsResponse message;
  auto &record = message.advertisements[0];
  // AdvA is transmitted least-significant octet first.
  for (int i = 7; i >= 2; --i) record.address = (record.address << 8) | pdu[i];
  record.address_type = (pdu[0] >> 6) & 1u;
  record.rssi = rssi;
  record.data_len = len - 8;
  std::memcpy(record.data, pdu + 8, record.data_len);
  message.advertisements_len = 1;
  return subscriber_->send_message(message);
}
}  // namespace esphome::bluetooth_proxy
