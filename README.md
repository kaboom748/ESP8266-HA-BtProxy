beta version

# ESP8266 BLE Proxy for Home Assistant

**Receive Bluetooth Low Energy advertisements on a Wi-Fi-only ESP8266.** A D1 mini running ESPHome listens to nearby BLE sensors and forwards their broadcasts to Home Assistant over Wi-Fi. All it needs is the radio already on the board.

![A BLE sensor broadcasts to a D1 mini which forwards the packet over Wi-Fi to Home Assistant](https://github.com/user-attachments/assets/67b16861-f61b-4784-a9fb-bb908df6b95c)

The [ESP8266](https://www.espressif.com/en/products/socs/esp8266) has no native Bluetooth controller. The trick is to borrow its 2.4 GHz receiver for a few milliseconds, capture radio samples and decode BLE in software. Between captures the same radio carries the encrypted ESPHome connection. A successful cycle keeps the board associated with its Wi-Fi access point.

> [!IMPORTANT]
> **Experimental and receive-only.** Use it for sensors that repeat their readings, such as BTHome thermometers. The radio can miss several broadcasts in a row. A one-shot button press can disappear entirely. Use a different receiver for critical alarms, access control or devices that require a connection.

[Install](#installation) · [Use in Home Assistant](#home-assistant) · [Radio design](#how-one-radio-does-both-jobs) · [Settings](#configuration) · [Troubleshooting](#troubleshooting) · [Test results](#bench-results)

## What it can receive

| Capability | Support |
| --- | --- |
| Passive BLE reception | Legacy LE 1M advertising on channels 37, 38 and 39, one at a time |
| Accepted packets | `ADV_IND`, `ADV_NONCONN_IND` and `ADV_SCAN_IND` |
| Data sent to Home Assistant | Advertiser address, public or random address type, estimated RSSI and up to 31 bytes of advertising data |
| Sensor decoding | Home Assistant integrations, including [BTHome](https://www.home-assistant.io/integrations/bthome/), interpret supported payloads |
| Outside the scope | BLE transmission, scan requests, GATT connections, pairing, polling, directed or extended advertising, LE Coded PHY and Bluetooth Classic |

A connectable sensor can still broadcast useful data. If its temperature is in the advertisement, Home Assistant can decode it with a matching integration. If the sensor requires a GATT read, this receiver cannot retrieve the temperature.

## Installation

### 1. Choose a build

Start with a **D1 mini (ESP8266)**, a USB data cable, a 2.4 GHz Wi-Fi network and a Home Assistant instance that can reach the board. The build machine needs access to GitHub and the ESPHome build dependencies.

| ESPHome | What was verified |
| --- | --- |
| **2026.6.5** | Recommended starting point. Validated, compiled and run on a D1 mini. Verified raw advertisements and BTHome discovery in Home Assistant. |
| **2026.12.2** | Validated the published YAML and the encrypted OTA variant. Firmware compilation required alternate dependency sources on the test machine. No on-board test of this version. [Build details](#bench-results) |

Both builds use Arduino ESP8266 **3.1.2** at **160 MHz**. Other ESPHome releases are unverified. The low-level radio code depends on the SDK and memory layout. Start with the exact board, framework and build flags in the example.

### 2. Get the configuration

Open [ble-8266.yaml](https://github.com/kaboom748/ESP8266-HA-BtProxy/blob/main/ble-8266.yaml) and copy the [raw YAML](https://raw.githubusercontent.com/kaboom748/ESP8266-HA-BtProxy/main/ble-8266.yaml) into a file named `ble-8266.yaml`. If you use ESPHome Device Builder, create or open the node there and replace the generated YAML. Keep the existing name and credentials when updating an installed node.

The file already downloads both [external components](https://esphome.io/components/external_components/) from GitHub. No manual component installation is necessary.

```yaml
external_components:
  - source: github://kaboom748/ESP8266-HA-BtProxy@main
    refresh: 0d
    components: [ble8266, bluetooth_proxy]
```

- [ble8266](https://github.com/kaboom748/ESP8266-HA-BtProxy/tree/main/components/ble8266) controls the radio, decodes packets and publishes diagnostics.
- [bluetooth_proxy](https://github.com/kaboom748/ESP8266-HA-BtProxy/tree/main/components/bluetooth_proxy) replaces the built-in component for this node and sends raw advertisements through the standard ESPHome API. This is an independent implementation for ESP8266.
- `refresh: 0d` checks `main` whenever ESPHome processes the configuration. It can slow down frequent validation. Use `1d` for a daily check. The running board gets new code only when you build and install firmware.

<details>
<summary>Build from a local copy of both components</summary>

Download a [repository snapshot](https://github.com/kaboom748/ESP8266-HA-BtProxy/archive/refs/heads/main.zip) and extract it. Keep `components/` beside `ble-8266.yaml`. Replace the entire `external_components:` section with this block.

```yaml
external_components:
  - source:
      type: local
      path: components
    components: [ble8266, bluetooth_proxy]
```

Keep `components/ble8266/e20.py.script`. Start with clean component directories if migrating from an earlier GATT experiment. Old C++ files can still be compiled even if the YAML no longer refers to them.

</details>

### 3. Set credentials

Merge these entries into `secrets.yaml` beside the configuration, or use **Secrets** in Device Builder. Replace each placeholder. If your secrets file already uses these names for another node, choose unique names and update the matching `!secret` references.

```yaml
wifi_ssid: "YOUR_2_4_GHZ_SSID"
wifi_password: "YOUR_WIFI_PASSWORD"
api_key: "REPLACE_WITH_A_BASE64_ENCODED_32_BYTE_KEY"
ota_password: "REPLACE_WITH_A_UNIQUE_OTA_PASSWORD"
```

For a new node, generate a random API key and OTA password locally. The first line of output is the API key. The second is the password.

```sh
python -c "import base64, secrets; print(base64.b64encode(secrets.token_bytes(32)).decode()); print(secrets.token_hex(24))"
```

Keep these values, `secrets.yaml` and compiled firmware private. Set `hidden: true` only for a hidden Wi-Fi network.

<details>
<summary>ESPHome 2026.12.2 — enable encrypted OTA</summary>

The supplied password-based OTA block works with 2026.6.5. On 2026.12.2 it produces a memory warning. For a fresh **USB** installation on 2026.12.2, replace the whole `ota:` section with the following. Keep `api.encryption.key` unchanged.

```yaml
ota:
  - platform: esphome
    encryption:
      key: !secret api_key
```

For an over-the-air migration from 2026.6.5, first install 2026.12.2 with the original OTA password and API key. Check the device log for `Encryption: offered, plaintext accepted`. Then install again with the encrypted block above and verify `Encryption: required`. The first update can transfer the firmware in plaintext. Use USB if you cannot trust the network or are unsure which credentials are installed. See the [ESPHome OTA migration guide](https://esphome.io/components/ota/esphome/).

</details>

### 4. Compile and flash

Choose either method. Connect the D1 mini by USB for the first installation. Verify the port before uploading, since this replaces the firmware on the selected board.

#### ESPHome Device Builder

1. In [ESPHome Device Builder](https://esphome.io/install/getting-started/), save the configuration and choose **Validate** from the node menu.
2. Select **Install**. ESPHome downloads dependencies and compiles the firmware.
3. Select the USB port on the machine the board is attached to. If it is connected to your computer, use **Plug into this computer** in a browser with Web Serial support. If it is plugged into the server, select the server's serial port.
4. Open the serial logs at **115200 baud**. Note the IP address. A few seconds after Wi-Fi connects, look for `Receiver preflight=OK`.

#### Command line

Run the commands in the folder containing both YAML files. Python 3.12 was used for the tests. Create an isolated environment with `python -m venv .venv`, then activate it with `source .venv/bin/activate` on Linux or macOS, or `.\.venv\Scripts\Activate.ps1` in Windows PowerShell.

```sh
python -m pip install "esphome==2026.6.5"
esphome config ble-8266.yaml
esphome compile ble-8266.yaml
esphome upload ble-8266.yaml --device /dev/ttyUSB0
esphome logs ble-8266.yaml --device /dev/ttyUSB0
```

Substitute the board's actual port, for example `COM5` on Windows or `/dev/cu.usbserial-…` on macOS. To build with 2026.12.2, change the version in the install command. For subsequent wireless updates, compile again and use `esphome upload ble-8266.yaml --device ble-8266.local` or substitute the node's IP address. Scanning pauses during updates.

## Home Assistant

### Connect the receiver

1. Open **Settings → Devices & services**. Configure the discovered **ESPHome** node or choose **Add integration → ESPHome**. Enter `ble-8266.local` or the board's IP address, port `6053` and the value of `api_key` when prompted.
2. Make sure the [Bluetooth integration](https://www.home-assistant.io/integrations/bluetooth/) is enabled. On the **BLE 8266** ESPHome device, look for **BLE subscriber connected**. Scanning requires an API client subscribed to raw BLE advertisements.
3. Put a known, frequently advertising BLE sensor nearby. **Radio windows** should increase. **BLE advertisements received** and **BLE advertisements forwarded** should follow as valid packets arrive.

![BLE 8266 ESPHome device showing subscriber state, memory and advertisement counters](https://github.com/user-attachments/assets/ec4d1f6c-2aa9-4038-9f4b-f7842d6e5ffc)

*The ESPHome device shows receiver health. Its counters help distinguish radio activity from API forwarding.*

### Inspect the broadcasts

Go to **Settings → Devices & services → Bluetooth → Advertisement monitor** or [open the monitor directly](https://my.home-assistant.io/redirect/bluetooth_advertisement_monitor/). Group by **Source** and expand **BLE 8266**. Select an address to inspect the raw data, signal estimate and last update.

![Home Assistant advertisement monitor grouped by the BLE 8266 source](https://github.com/user-attachments/assets/e5631da9-85af-4b83-bae0-c66e2f1faccb)

*Grouping by source tells you which receiver heard the packet, even when Home Assistant has several Bluetooth adapters.*

### Add a sensor

Return to **Settings → Devices & services**. For a supported BTHome sensor, choose **Add** on its discovery card. If it uses encrypted BTHome broadcasts, enter the sensor's own bindkey. The ESPHome API key secures the connection between the proxy and Home Assistant.

![Home Assistant showing BTHome discovery and the Bluetooth and BTHome integrations](https://github.com/user-attachments/assets/7279c58f-004a-4edd-9e06-1020d10116d1)

*Bluetooth provides the advertisement stream. BTHome creates the thermometer device and its measurement entities.*

An unfamiliar MAC address may appear in the monitor without a corresponding device. Home Assistant needs a matching integration to create entities. The firmware creates no per-address entities or expiry timers. An unnamed advertiser may omit its name or provide it only in a scan response. A device using private addresses can appear under several addresses over time.

## How one radio does both jobs

Wi-Fi and BLE share the 2.4 GHz band, but their waveforms and packet formats differ. Tuning to a BLE frequency alone cannot turn a Wi-Fi packet decoder into a Bluetooth receiver. This project uses the ESP8266 as a **software-defined radio (SDR)** during each listening window. It takes raw in-phase and quadrature (I/Q) samples and reconstructs the BLE packet on the CPU.

The second challenge is keeping Wi-Fi alive while the receiver is tuned elsewhere. Here is one successful cycle. The sensor broadcasts independently of the ESP8266.

```mermaid
sequenceDiagram
    participant AP as Wi-Fi access point
    participant D as ESP8266
    participant B as BLE sensor
    participant H as Home Assistant
    D->>AP: Null Data, PM=1
    Note over D: Wait for transmission and an idle Wi-Fi MAC
    Note over D: Pause Wi-Fi RX and tune to one BLE channel
    B-->>D: Broadcast advertisement
    Note over D: Capture I/Q, restore clocks and decode
    Note over D: Verify CRC and restore the Wi-Fi radio
    D->>AP: Null Data, PM=0
    Note over D: Wait for wake transmission to complete
    D->>H: Encrypted ESPHome advertisement report
```

### 1. Give Wi-Fi a chance to buffer traffic

The [Wi-Fi coordinator](https://github.com/kaboom748/ESP8266-HA-BtProxy/blob/main/components/ble8266/wifi_lease.cpp) sends an 802.11 Null Data frame with the power management bit set (`PM=1`). This tells the access point the station is entering power save so it can buffer eligible downlink traffic. Buffer space and delivery depend on the access point.

The firmware waits for the transmit result and an idle Wi-Fi MAC. A busy radio can postpone the scan. The YAML keeps `power_save_mode: none` because the receiver controls the timing of these notifications itself. Automatic SDK sleep would introduce another timing decision.

### 2. Capture a short burst

The [receiver](https://github.com/kaboom748/ESP8266-HA-BtProxy/blob/main/components/ble8266/ble_rx.cpp) saves radio state, pauses Wi-Fi reception and retunes the hardware. It rotates through channels **38 → 39 → 37** after completed windows. Their on-air center frequencies are 2426, 2480 and 2402 MHz respectively.

The time-critical code executes from instruction RAM (IRAM). It briefly masks interrupts, adjusts the baseband clock and captures samples in a **32,776-byte bank reserved by the linker** at `0x3FFE8000`. This lets the receiver use a predictable address even when network activity has fragmented the heap. The trade-off is less RAM for the rest of ESPHome.

With the default settings, the receiver waits up to **10 ms** for a burst above the estimated noise floor. Once triggered, it captures up to **8,120 complex samples** at a nominal 20 million samples per second, about **406 microseconds** of waveform. Another transmitter can consume the only capture opportunity in that window.

### 3. Decode the packet in software

After restoring clocks and interrupts, the decoder finds the BLE advertising access address `0x8E89BED6`, demodulates the bits, reverses channel whitening and checks the packet type, length and 24-bit CRC. It can retry decoding at different sampling positions in the same recording. A retry cannot recover a transmission that occurred outside the capture.

The [RSSI estimator](https://github.com/kaboom748/ESP8266-HA-BtProxy/blob/main/components/ble8266/rssi.h) measures signal power over the access address. Use RSSI to compare trends on the same board. Antenna position, gain and clipping affect it. A value of `-127` means the estimate is unavailable.

### 4. Restore Wi-Fi and forward the report

The receiver restores and checks its original Wi-Fi tuning, receive gate and station state. It sends `PM=0` to resume normal delivery. A failed restoration can stop scanning to prevent transmission at an unverified frequency.

After Wi-Fi resumes, the [API adapter](https://github.com/kaboom748/ESP8266-HA-BtProxy/blob/main/components/bluetooth_proxy/bluetooth_proxy.cpp) hands the decoded advertisement to the subscriber. Under temporary memory or network pressure it can hold one pending report for up to 1.5 seconds. New scans wait during that time.

**Why a ten-second sensor can take much longer to update** — At one broadcast the board may be serving Wi-Fi. At the next it may be listening on another channel. A third broadcast could overlap a stronger signal. Missing three consecutive updates would turn a ten-second interval into a forty-second gap between readings. There is no guaranteed upper bound. TCP can protect data already handed to the network, but it cannot recover a missed radio packet.

## Configuration

Keep the complete example for initial testing. The receiver requires an encrypted API and `max_connections: 1`. Leave that slot free for Home Assistant and use USB serial logs while it is connected. Keep `web_server` disabled to conserve heap. Preserve the 48 KiB IRAM / 16 KiB instruction cache split and both lwIP build options for the 536-byte TCP profile.

| YAML setting | Default | Allowed values and effect |
| --- | ---: | --- |
| `ble8266.interval_ms` | `1` | 1–2000 ms. Minimum delay after a cycle. Longer delays give Wi-Fi more time. |
| `ble8266.scan_window_us` | `10000` | 500–10000 µs. Maximum trigger wait on one channel. Shorter windows reduce Wi-Fi interruptions. |
| `ble8266.rssi_offset_db` | `0` | −30 to +30 dB. Adjusts the reported estimate without changing sensitivity. |
| `bluetooth_proxy.active` | `false` | Only `false` is accepted. Setting `true` fails validation. |

The scheduler adds a small random delay to reduce repeated alignment with the same transmitter. Retuning, Wi-Fi traffic and processing also take time. The two timing settings alone cannot predict the listening duty cycle.

### Reading the diagnostics

Counters restart at boot. Home Assistant can display slightly different sampling times for individual counters.

| Diagnostic | Interpretation |
| --- | --- |
| BLE subscriber connected | A client has requested raw advertisements. |
| Radio windows / Radio deferrals / Radio errors | Completed windows, including empty ones / postponed opportunities / radio cycle faults. A failed packet CRC does not count as a radio fault. |
| BLE advertisements received / BTHome advertisements received | Valid supported packets / packets carrying a matching service signature. Repeated broadcasts count. |
| BLE advertisements forwarded / BLE forwarding failures | Reports accepted by the local API send call / local send failures and discarded pending reports. |
| Wi-Fi signal / Wi-Fi disconnections | Signal from the access point and observed losses of the Wi-Fi connection. Individual BLE RSSI values appear in the advertisement monitor. |
| Free heap / Largest free block (15 s minimum) | Available RAM and the smallest sampled value of the largest contiguous allocation during the reporting interval. |
| Reduced BLE scan windows / Low memory scan deferrals | Windows run at a reduced budget / checks that postponed scanning under memory pressure. |
| Memory protection (limited features) | A memory hold has lasted at least 750 ms. Shorter pauses can occur while the flag is clear. |

## Troubleshooting

| Symptom | What to check |
| --- | --- |
| Component import or linker failure | Check GitHub access, both component names and the ESPHome version. Clean the node's build files after switching from an older build. |
| `Receiver preflight=FAIL` | Restore the example's board, framework, CPU and memory settings. Keep the hardware checks enabled. |
| No new radio windows | Verify Wi-Fi and **BLE subscriber connected**. Close competing API clients. Check serial logs for an update, memory hold or radio fault. |
| Windows increase but the sensor is missing | Try a known legacy BLE advertiser at moderate range. Check whether the required data is available in a broadcast. |
| Packets appear without temperature entities | Check the sensor integration, complete discovery and supply its bindkey if required. |
| Frequent Wi-Fi interruptions | Increase `interval_ms` or reduce `scan_window_us` in small steps. Compare Wi-Fi stability and the longest gap between sensor updates after each change. |
| Frequent memory holds | Disable the web server and unrelated components. Check the largest free block as well as total heap. |

## Bench results

On December 26, 2026, a D1 mini running ESPHome 2026.6.5 used the default scan settings and an encrypted API. During a 60-second test, a dedicated API client received **857 advertisements from six addresses**. Of these, **340** were BTHome reports from two ESP32 test beacons repeating simulated measurements.

| Test beacon | Temperature reports | Longest observed gap between reports |
| --- | ---: | ---: |
| ESP32C6Sim | 185 | 1.84 s |
| Climat02 | 155 | 1.09 s |

Home Assistant subsequently displayed the receiver as a Bluetooth source and discovered both BTHome devices.

A later cumulative snapshot from the same boot showed 99,995 completed windows, 22,924 valid advertisements, 22,923 local API submissions and one forwarding failure of unknown cause. It also recorded 1,736 radio deferrals, 191 Wi-Fi wake retries, zero radio errors and zero observed Wi-Fi disconnections.

**These figures cannot establish a radio reception percentage.** The number of broadcasts sent over the air was unknown. The local counters start with what the receiver heard. The two sets of totals overlap.

To measure delivery for your own application, give every new reading a sequence number and log it at the transmitter. Count distinct sequence numbers received over the same period, remove duplicates and record the longest gap. Repeat with realistic Wi-Fi traffic and sensor placement. Compare sending each update once with repeating it several times.

### Build notes

The hardware test used local copies of the same component sources available on GitHub. The GitHub and local configurations passed validation and C++ generation on both listed ESPHome versions. The 2026.12.2 build used [noise-c v0.1.31](https://github.com/esphome/noise-c/tree/v0.1.31) and a local copy of ESPHome's libsodium 1.10021.12 after registry downloads timed out. A clean build using only the default registry remains unverified for that version.

## Credits and license

The receive path builds on [ESP8266-BluetoothLE / NimBLE-ESP8266 9.5.3](https://github.com/kaboom748/ESP8266-BluetoothLE/tree/main/NimBLE-ESP8266-9.5.3). Wi-Fi coordination draws on the WebSDR work in [ESPBoOm8266](https://github.com/kaboom748/ESPBoOm8266). See the [GNU GPL v3 license](https://github.com/kaboom748/ESP8266-HA-BtProxy/blob/main/LICENSE) and individual source headers for attribution and SPDX identifiers.

[Back to top](#esp8266-ble-proxy-for-home-assistant)
