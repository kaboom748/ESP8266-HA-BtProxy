// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
#include "esphome/core/defines.h"
#ifdef BLE8266_LEGACY_API
#include "esphome/components/api/api_pb2.h"
#endif
#include "esphome/core/helpers.h"

namespace esphome::api { class APIConnection; }
namespace esphome::bluetooth_proxy {

class BluetoothProxy {
 public:
  // ESPHome PASSIVE_SCAN + RAW_ADVERTISEMENTS only. No mode switching or GATT.
  uint32_t get_feature_flags() const { return (1u << 0) | (1u << 5); }
  void get_bluetooth_mac_address_pretty(char *out) const {
    uint8_t mac[6];
    get_mac_address_raw(mac);
    format_mac_addr_upper(mac, out);
  }
  api::APIConnection *get_api_connection() const { return subscriber_; }
  void subscribe_api_connection(api::APIConnection *client, uint32_t flags);
  void unsubscribe_api_connection(api::APIConnection *client);
  void bluetooth_scanner_set_mode(bool active);
  bool publish(const uint8_t *pdu, uint8_t len, int8_t rssi);
  bool has_advertisement_listener() const;
  bool api_ready_for_advertisement() const;
  uint32_t subscription_id() const { return subscription_id_; }
#ifdef BLE8266_LEGACY_API
  // ESPHome 2026.6.5 references these methods even on a receive-only proxy.
  void send_connections_free(api::APIConnection *client);
  void bluetooth_device_request(const api::BluetoothDeviceRequest &) {}
  void bluetooth_gatt_send_services(const api::BluetoothGATTGetServicesRequest &) {}
  void bluetooth_gatt_read(const api::BluetoothGATTReadRequest &) {}
  void bluetooth_gatt_write(const api::BluetoothGATTWriteRequest &) {}
  void bluetooth_gatt_read_descriptor(const api::BluetoothGATTReadDescriptorRequest &) {}
  void bluetooth_gatt_write_descriptor(const api::BluetoothGATTWriteDescriptorRequest &) {}
  void bluetooth_gatt_notify(const api::BluetoothGATTNotifyRequest &) {}
  void bluetooth_set_connection_params(const api::BluetoothSetConnectionParamsRequest &) {}
#endif
 private:
  uint32_t subscription_id_{};
  api::APIConnection *subscriber_{nullptr};
};

extern BluetoothProxy *global_bluetooth_proxy;
}  // namespace esphome::bluetooth_proxy
