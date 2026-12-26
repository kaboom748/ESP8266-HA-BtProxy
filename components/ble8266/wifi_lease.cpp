// SPDX-License-Identifier: GPL-3.0-only
// Adapted from kaboom748/ESPBoOm8266, ESP8266_WebSDR_V4.ino (6f50a34):
// Esp8266PmNull, PowerSaveControl and WebSdrCapture's session RX gate.
// The station stays associated. Only the short hardware gate runs synchronously.
#include "wifi_lease.h"
#include <Arduino.h>
#include <string.h>
extern "C" {
#include <user_interface.h>
bool lmacIsActive(void);
bool lmacIsIdle(uint8_t ac);
extern int16_t phy_freq_offset;
}

#if !defined(NONOSDK22x_190703) || F_CPU != 160000000L
#error "BLE8266 requires the ESP8266 Arduino 3.1.2 default SDK at 160 MHz"
#endif

namespace ble8266 {
namespace {
constexpr uint32_t MAC_RX = 0x3ff20004u, ENABLE_RX = 1u << 31;
constexpr uint32_t PHY_RX = 0x60009b08u, STOP_RX = 1u << 27;
constexpr uint32_t RETUNE = 0x600005c8u, RETUNE_MASK = 0x00f00000u;
constexpr uint32_t TX_TIMEOUT_US = 150000, TX_STUCK_US = 1000000;
constexpr uint32_t RETRY_US = 10000, ADMISSION_US = 4000;
constexpr uint8_t WAKE_ATTEMPTS = 5;

// The SDK may complete late. Neither the frame nor the callback slot may be
// reused until its completion has been observed. Status zero is a TX result,
// not proof that the access point buffered any data.
alignas(4) uint8_t frame[24];
volatile bool pending;
volatile uint8_t status;
void IRAM_ATTR tx_done(uint8_t result) {
  status = result;
  pending = false;
}

inline uint32_t rd(uint32_t address) {
  asm volatile("memw" ::: "memory");
  return *reinterpret_cast<volatile uint32_t *>(address);
}
inline void wr(uint32_t address, uint32_t value) {
  *reinterpret_cast<volatile uint32_t *>(address) = value;
  asm volatile("memw" ::: "memory");
}
inline uint32_t irq_lock() {
  uint32_t ps;
  asm volatile("rsil %0, 15\n\trsync" : "=a"(ps) :: "memory");
  return ps;
}
inline void irq_restore(uint32_t ps) {
  asm volatile("wsr.ps %0\n\trsync" :: "a"(ps) : "memory");
}
inline uint32_t cycles() {
  uint32_t c;
  asm volatile("rsr.ccount %0" : "=a"(c));
  return c;
}
bool associated() {
  return wifi_get_opmode() == STATION_MODE && wifi_station_get_connect_status() == STATION_GOT_IP;
}
bool hw_idle() {
  return !(rd(0x3ff20410u) & 15u) && !(rd(0x3ff201d0u) & 0xf000u);
}
bool mac_idle() {
  if (lmacIsActive()) return false;
  for (uint8_t i = 0; i < 8; ++i) if (!lmacIsIdle(i)) return false;
  return hw_idle();
}
bool read_divider(uint32_t &value) {
  using Read = uint32_t (*)(uint32_t, uint32_t, uint32_t);
  const auto read_reg = reinterpret_cast<Read>(0x40007268u);
  value = 0;
  for (unsigned i = 3; i <= 5; ++i) value = (value << 8) | (read_reg(0x63, 0, i) & 255u);
  return (read_reg(0x62, 1, 7) & 0x80u) != 0;
}
}  // namespace

bool WifiLease::context_() const {
  if (!associated() || wifi_get_channel() != home_) return false;
  uint8_t mac[6];
  station_config ap{};
  ip_info net{};
  return wifi_get_macaddr(STATION_IF, mac) && !memcmp(mac, own_, 6) &&
         wifi_station_get_config(&ap) && !memcmp(ap.bssid, bssid_, 6) &&
         wifi_get_ip_info(STATION_IF, &net) && net.ip.addr == ip_ &&
         net.netmask.addr == mask_ && net.gw.addr == gateway_;
}

bool WifiLease::queue_(bool sleep) {
  if (pending || !associated()) return false;
  if (wifi_register_send_pkt_freedom_cb(tx_done) != 0) return false;
  memset(frame, 0, sizeof(frame));
  frame[0] = 0x48;  // IEEE 802.11 Null Data, ToDS, SDK sequence number.
  frame[1] = sleep ? 0x11 : 0x01;
  memcpy(frame + 4, bssid_, 6);
  memcpy(frame + 10, own_, 6);
  memcpy(frame + 16, bssid_, 6);
  status = 255;
  pending = true;
  if (wifi_send_pkt_freedom(frame, sizeof(frame), true) != 0) {
    pending = false;
    return false;
  }
  since_ = micros();
  expired_ = false;
  phase_ = sleep ? Phase::SLEEP_TX : Phase::WAKE_TX;
  return true;
}

bool WifiLease::start() {
  if (phase_ != Phase::IDLE || pending) return false;
  error_ = PSTR("not_associated");
  if (!associated()) return false;
  error_ = PSTR("wifi_sleep_enabled");
  if (wifi_get_sleep_type() != NONE_SLEEP_T) return false;
  home_ = wifi_get_channel();
  station_config ap{};
  ip_info net{};
  error_ = PSTR("invalid_station");
  if (home_ < 1 || home_ > 13 || !wifi_station_get_config(&ap) ||
      !wifi_get_macaddr(STATION_IF, own_) || !wifi_get_ip_info(STATION_IF, &net) || !net.ip.addr) return false;
  uint8_t any = 0;
  for (uint8_t b : ap.bssid) any |= b;
  if (!any || (ap.bssid[0] & 1)) return false;
  memcpy(bssid_, ap.bssid, 6);
  ip_ = net.ip.addr;
  mask_ = net.netmask.addr;
  gateway_ = net.gw.addr;
  fatal_ = captured_ = false;
  wake_attempts_ = 0;
  error_ = PSTR("pm1_queue");
  if (!queue_(true)) return false;
  error_ = PSTR("none");
  return true;
}

bool WifiLease::acquire_() {
  error_ = PSTR("mac_busy");
  if (!mac_idle()) return false;
  offset_ = phy_freq_offset;
  if (!read_divider(divider_) || offset_ != phy_freq_offset) {
    error_ = PSTR("pll_unstable");
    return false;
  }
  retune_ = rd(RETUNE) & RETUNE_MASK;
  const uint32_t ps = irq_lock();
  if (!mac_idle() || wifi_get_sleep_type() != NONE_SLEEP_T) {
    irq_restore(ps);
    return false;
  }
  // Temporarily stop PHY RX to close the MAC gate. Return PHY RX to the
  // previous value before any RF SDK call. BLE owns its own inner PHY stop.
  const uint32_t stop = rd(PHY_RX) & STOP_RX;
  enable_ = rd(MAC_RX) & ENABLE_RX;
  wr(PHY_RX, rd(PHY_RX) | STOP_RX);
  wr(MAC_RX, rd(MAC_RX) & ~ENABLE_RX);
  const uint32_t begin = cycles();
  while (!hw_idle() && uint32_t(cycles() - begin) < 160u * 250u) {}
  const bool gated = hw_idle() && !(rd(MAC_RX) & ENABLE_RX) && (rd(PHY_RX) & STOP_RX);
  wr(PHY_RX, (rd(PHY_RX) & ~STOP_RX) | stop);
  const bool ready = gated && (rd(PHY_RX) & STOP_RX) == stop;
  if (!ready) {
    wr(MAC_RX, (rd(MAC_RX) & ~ENABLE_RX) | enable_);
    fatal_ = (rd(MAC_RX) & ENABLE_RX) != enable_ || (rd(PHY_RX) & STOP_RX) != stop;
  }
  irq_restore(ps);
  error_ = ready ? PSTR("none") : (fatal_ ? PSTR("gate_restore") : PSTR("gate_busy"));
  return ready;
}

bool WifiLease::release_() {
  const bool held = !(rd(MAC_RX) & ENABLE_RX) && wifi_get_sleep_type() == NONE_SLEEP_T;
  // The SDK restores its native CFO/AFC on the home channel. Always call it,
  // even though the logical channel was never changed, including after RX errors.
  bool home_ok = false;
  for (uint8_t attempt = 0; attempt < 2 && !home_ok; ++attempt) {
    const bool set_ok = wifi_set_channel(home_);
    wr(RETUNE, (rd(RETUNE) & ~RETUNE_MASK) | retune_);
    uint32_t observed;
    home_ok = set_ok && read_divider(observed) && observed == divider_ &&
              offset_ == phy_freq_offset && (rd(RETUNE) & RETUNE_MASK) == retune_;
  }
  const uint32_t ps = irq_lock();
  wr(MAC_RX, (rd(MAC_RX) & ~ENABLE_RX) | enable_);
  const bool opened = (rd(MAC_RX) & ENABLE_RX) == enable_;
  irq_restore(ps);
  if (!home_ok || !opened) {
    fatal_ = true;
    error_ = !opened ? PSTR("gate_restore") : PSTR("home_pll_restore");
    return false;
  }
  if (!held || !context_()) {
    error_ = held ? PSTR("station_changed") : PSTR("gate_reopened");
    return false;
  }
  return true;
}

void WifiLease::wake_() {
  // Even a PM=1 completion failure can mean a lost ACK. Return PM=0 before
  // allowing any new cycle. A changed association does not inherit that loan.
  if (wake_attempts_++) ++retries_;
  if (associated() && context_() && queue_(false)) return;
  phase_ = Phase::WAKE_RETRY;
  since_ = micros();
  if (!fatal_) error_ = PSTR("pm0_queue");
}

int WifiLease::settle_() {
  phase_ = fatal_ ? Phase::FAULT : Phase::IDLE;
  return fatal_ ? -2 : (captured_ ? 2 : -1);
}

WifiLease::Reason WifiLease::last_error() const {
  Reason reason{};
  strncpy_P(reason.text, error_ ? error_ : PSTR("none"), sizeof(reason.text) - 1);
  return reason;
}

int WifiLease::fault_(const char *reason) {
  error_ = reason;
  phase_ = Phase::FAULT;
  // Exceptional recovery only. End an association whose AP might still
  // think the STA sleeps. Never reuse an outstanding frame after timeout.
  if (associated()) wifi_station_disconnect();
  return -2;
}

void WifiLease::station_offline() {
  if (phase_ == Phase::WAIT_DOWN && !pending && !associated()) phase_ = Phase::WAIT_UP;
}

bool WifiLease::after_reconnect() {
  if (phase_ != Phase::WAIT_UP || pending || fatal_ || !associated()) return false;
  // All wake attempts have completed. start() will sample the new station
  // context and verify the current radio configuration before transmitting.
  phase_ = Phase::IDLE;
  return true;
}

int WifiLease::poll() {
  if (phase_ == Phase::FAULT || phase_ == Phase::WAIT_DOWN || phase_ == Phase::WAIT_UP) return -2;
  if (phase_ == Phase::IDLE) return -1;
  if (phase_ == Phase::LOAN) {
    // A missed finish() must not strand the radio off channel.
    finish();
    captured_ = false;
    if (!fatal_) error_ = PSTR("missed_finish");
    return 0;
  }
  const uint32_t elapsed = micros() - since_;
  if (pending) {
    if (elapsed >= TX_TIMEOUT_US && !expired_) {
      expired_ = true;
      ++timeouts_;
    }
    if (elapsed >= TX_STUCK_US) return fault_(PSTR("pm_callback_timeout"));
    return 0;
  }
  if (!context_()) {
    captured_ = false;
    if (!fatal_) error_ = PSTR("station_changed");
    // A changed IP on the same BSSID still needs a wake notification.
    station_config ap{};
    if (associated() && wifi_station_get_config(&ap) && !memcmp(bssid_, ap.bssid, 6)) {
      ip_info net{};
      if (!wifi_get_ip_info(STATION_IF, &net)) return fault_(PSTR("invalid_wake_context"));
      ip_ = net.ip.addr;
      mask_ = net.netmask.addr;
      gateway_ = net.gw.addr;
      home_ = wifi_get_channel();
      if (phase_ == Phase::SLEEP_TX || phase_ == Phase::ACQUIRE) {
        wake_();
        return 0;
      }
    } else {
      return settle_();
    }
  }
  if (phase_ == Phase::WAKE_TX) {
    if (!status) return settle_();
    if (!fatal_) error_ = PSTR("pm0_tx");
    phase_ = Phase::WAKE_RETRY;
    since_ = micros();
    return 0;
  }
  if (phase_ == Phase::WAKE_RETRY) {
    if (wake_attempts_ >= WAKE_ATTEMPTS) {
      // The pending branch above always wins. A stuck callback or a failed
      // radio restore stays latched until reboot, even across Wi-Fi drops.
      const int result = fault_(PSTR("pm0_exhausted"));
      if (!fatal_ && !pending) phase_ = Phase::WAIT_DOWN;
      return result;
    }
    if (elapsed >= RETRY_US) wake_();
    return 0;
  }
  if (phase_ == Phase::SLEEP_TX) {
    if (status || expired_ || elapsed >= TX_TIMEOUT_US) {
      error_ = status ? PSTR("pm1_tx") : PSTR("pm1_late");
      wake_();
      return 0;
    }
    phase_ = Phase::ACQUIRE;
    since_ = micros();
  }
  if (wifi_get_sleep_type() != NONE_SLEEP_T) {
    error_ = PSTR("wifi_sleep_enabled");
    wake_();
    return 0;
  }
  if (acquire_()) {
    phase_ = Phase::LOAN;
    return 1;
  }
  if (fatal_ || uint32_t(micros() - since_) >= ADMISSION_US) wake_();
  return 0;
}

bool WifiLease::finish() {
  if (phase_ != Phase::LOAN) return false;
  captured_ = release_();
  if (fatal_) {
    // Never send a wake frame at an unverified RF frequency. Relinquish
    // the association and let ESPHome reconnect with the native driver.
    fault_(error_);
    return false;
  }
  wake_();
  return captured_;
}
}  // namespace ble8266
