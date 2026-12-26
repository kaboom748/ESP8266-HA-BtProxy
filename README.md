beta version

<img width="1344" height="756" alt="Gemini_Generated_Image_93143410d6604016" src="https://github.com/user-attachments/assets/67b16861-f61b-4784-a9fb-bb908df6b95c" />
<img width="1374" height="591" alt="3333" src="https://github.com/user-attachments/assets/7279c58f-004a-4edd-9e06-1020d10116d1" />
<img width="1581" height="922" alt="222" src="https://github.com/user-attachments/assets/ec4d1f6c-2aa9-4038-9f4b-f7842d6e5ffc" />
<img width="1868" height="608" alt="111" src="https://github.com/user-attachments/assets/e5631da9-85af-4b83-bae0-c66e2f1faccb" />

# ESP8266 passive BLE receiver for ESPHome

Use a D1 mini to receive nearby Bluetooth Low Energy advertisements and forward them to Home Assistant over an encrypted ESPHome connection. The board needs no external Bluetooth module. It borrows the ESP8266 Wi-Fi radio for short listening windows and decodes the signal in software.

**Experimental hardware-specific project. Bluetooth packets can be missed.** A sensor that repeats its current temperature is a good candidate. A button that transmits a single event can go unheard. Do not rely on this receiver alone for alarms, access control or other events that must arrive.

[Installation](#installation) · [How the radio switches](docs/RADIO.md) · [Settings and diagnostics](docs/CONFIGURATION.md) · [Test results and limitations](docs/TESTS.md)

## What you get

- An ESPHome node with a passive Bluetooth advertisement source and English diagnostics.
- Reception of legacy LE 1M advertisements on channels 37, 38 and 39, one channel at a time.
- Public or random advertiser address, address type, estimated RSSI and up to 31 bytes of advertising data per accepted packet.
- Standard ESPHome raw advertisement messages. Home Assistant integrations such as BTHome interpret the payload.

The receiver sends **no BLE packets**. It cannot request a scan response, open a GATT connection, pair, or poll a sensor. It has no support for directed advertising, extended or periodic advertising chains, LE Coded PHY, or Bluetooth Classic. An address may change and an advertiser may omit its name.

## Tested configurations

| ESPHome | Configuration | Evidence |
| --- | --- | --- |
| **2026.6.5** | [ble-8266.yaml](ble-8266.yaml) · encrypted API · password-protected OTA | Built and run on a D1 mini. Raw advertisements reached an API client and appeared in Home Assistant. |
| **2026.12.2** | [ble-8266-2026.12.yaml.example](ble-8266-2026.12.yaml.example) · encrypted API and OTA | Configuration validated. Compiled with the dependency sources described in [Test results](docs/TESTS.md). No on-board test of this build. |

Both use the ESP8266 Arduino framework **3.1.2** at **160 MHz**. Other releases, including those between the two rows, have no compatibility guarantee. This project overrides ESPHome's built-in `bluetooth_proxy` component **for this node**. It is independent of the official ESP32 implementation.

## Installation

1. Use a D1 mini with an ESP8266 and a 2.4 GHz Wi-Fi network. Choose one YAML profile. For 2026.12.2, copy the example to `ble-8266.yaml` in your working directory. Keep one active configuration per node.
2. Place the YAML beside the supplied `components` directory. Copy **both** component directories intact. In particular, keep `ble8266/e20.py.script`. Use a clean directory when migrating from an older GATT build. Leaving old C++ files in the same directory can break compilation.
3. Copy [secrets.yaml.example](secrets.yaml.example) to `secrets.yaml`, or merge the required keys into your existing secrets file. Replace every placeholder you use. Keep the credentials private. To update an existing node, preserve its name and credentials unless you intend to reconfigure it.
4. Keep the CPU, memory layout, TCP profile and `power_save_mode: none` settings in the supplied YAML. Leave `web_server` disabled. Check that the SSID is visible or change `hidden` to match your network.
5. Validate, compile and install with ESPHome Device Builder or the CLI. Use USB for the first installation. A firmware upload replaces the program on the selected board.

The following commands assume the 2026.6.5 profile and a working Python environment for that release.

```sh
python -m pip install "esphome==2026.6.5"
esphome config ble-8266.yaml
esphome compile ble-8266.yaml
esphome upload ble-8266.yaml --device /dev/ttyUSB0
```

Replace `/dev/ttyUSB0` with the verified serial port of your board, such as `COM5` on Windows. For a later OTA update, use the node's IP address and the matching OTA credentials. Changing OTA authentication schemes may require USB.

## Check reception in Home Assistant

1. Add or reconnect the node in **Settings → Devices & services → ESPHome**. Use the API encryption key when prompted. Make sure Bluetooth is enabled in Home Assistant.
2. Open the [Bluetooth advertisement monitor](https://my.home-assistant.io/redirect/bluetooth_advertisement_monitor/) and group by source. Look for **BLE 8266**. The first valid frame can take time. Keep a known, frequently advertising sensor nearby.
3. On the ESPHome device, check **BLE subscriber connected**, **Radio windows**, **BLE advertisements received** and **BLE advertisements forwarded**. A raw advertisement subscriber must be present for scanning.
4. Add any supported devices discovered by Home Assistant. For example, a BTHome thermometer's measurements belong to its BTHome device. A generic advertisement can appear in the monitor without creating a sensor entity.

This ZIP contains the ESPHome side only. It does not automatically create or expire an entity for every MAC address. The separate BLE 8266 Inventory integration is optional and is not required to receive advertisements or use native BTHome discovery.

## Why packets are missed

The ESP8266 has one radio. Every Wi-Fi transfer, change of channel and return to the access point takes time. The receiver also captures at most one candidate per listening window. A nearby transmission can consume that opportunity before the target sensor transmits.

**Even a zero failure count cannot establish a 100% radio reception rate.** A transmission the receiver never heard leaves no trace in its counters. See [How the radio switches](docs/RADIO.md) for the timing and [Test results](docs/TESTS.md) for a way to measure missed updates with your own sensor.

## Source and attribution

| Directory | Purpose |
| --- | --- |
| [components/ble8266](components/ble8266/) | Radio scheduling, Wi-Fi coordination, capture memory, software decoding, RSSI and diagnostics |
| [components/bluetooth_proxy](components/bluetooth_proxy/) | ESPHome native API adapter for passive raw advertisements |

The receive path builds on [kaboom748/ESP8266-BluetoothLE](https://github.com/kaboom748/ESP8266-BluetoothLE/tree/main/NimBLE-ESP8266-9.5.3). Wi-Fi coordination draws from [kaboom748/ESPBoOm8266](https://github.com/kaboom748/ESPBoOm8266). See the source headers for individual credits and SPDX identifiers. Keep the [GPL license](LICENSE), [NimBLE license](LICENSE-NimBLE.txt) and [NimBLE notice](NOTICE-NimBLE.txt) with redistributed source.

### Related documentation

- [ESPHome external components](https://esphome.io/components/external_components/)
- [Official ESPHome Bluetooth proxy](https://esphome.io/components/bluetooth_proxy/)
- [Home Assistant Bluetooth](https://www.home-assistant.io/integrations/bluetooth/) and [BTHome](https://www.home-assistant.io/integrations/bthome/)
- [Espressif ESP8266 Wi-Fi SoC](https://www.espressif.com/en/products/socs/esp8266)

