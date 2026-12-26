"""ESP8266 LE 1M receiver. The native build backend is version-specific."""
import hashlib
from pathlib import Path
import esphome.codegen as cg
import esphome.config_validation as cv
import esphome.final_validate as fv
from esphome.components import binary_sensor, sensor
from esphome.helpers import copy_file_if_changed
from esphome.core import CORE
from esphome.const import CONF_ID, ENTITY_CATEGORY_DIAGNOSTIC, STATE_CLASS_MEASUREMENT, STATE_CLASS_TOTAL_INCREASING


DEPENDENCIES = ["wifi", "esp8266", "api"]
AUTO_LOAD = ["sensor", "binary_sensor"]

COUNTERS = ("advertisements", "windows", "errors", "forwarded", "dropped", "wifi_losses",
            "bthome", "reduced_windows", "memory_holds", "radio_busy")
GAUGES = (("min_free_block", "B", 0), ("free_memory", "B", 0))
Receiver = cg.esphome_ns.namespace("ble8266_tracker").class_("Receiver", cg.Component)
CONFIG_SCHEMA = cv.Schema({
    cv.GenerateID(): cv.declare_id(Receiver),
    cv.Optional("interval_ms", default=1): cv.int_range(min=1, max=2000),
    cv.Optional("scan_window_us", default=10000): cv.int_range(min=500, max=10000),
    cv.Optional("rssi_offset_db", default=0): cv.int_range(min=-30, max=30),
    cv.Optional("subscribed"): binary_sensor.binary_sensor_schema(
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
    cv.Optional("memory_protection"): binary_sensor.binary_sensor_schema(
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC, device_class="problem", icon="mdi:shield-alert"),
    **{cv.Optional(k): sensor.sensor_schema(
        accuracy_decimals=0, entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        state_class=STATE_CLASS_TOTAL_INCREASING) for k in COUNTERS},
    **{cv.Optional(k): sensor.sensor_schema(
        accuracy_decimals=digits, entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        **({"unit_of_measurement": unit} if unit else {}),
        **({"state_class": STATE_CLASS_MEASUREMENT} if k in ("free_memory", "min_free_block") else {}))
       for k, unit, digits in GAUGES},
}).extend(cv.COMPONENT_SCHEMA)


def _validate_receiver(config):
    full = fv.full_config.get()
    if "bluetooth_proxy" not in full:
        raise cv.Invalid("ble8266 requires bluetooth_proxy with active: false")
    api = full["api"]
    if not (api.get("encryption") or {}).get("key") or api.get("max_connections") != 1:
        raise cv.Invalid("Use api.encryption.key and api.max_connections: 1")
    return config


FINAL_VALIDATE_SCHEMA = _validate_receiver


def _reserve_capture_bank():
    # Scope the linker edit to this build process. Do not modify the user's SDK.
    # Retain ESPHome's Wi-Fi rate-table relocation *after* the complete E20 bank.
    if CORE.using_toolchain_platformio:
        copy_file_if_changed(
            Path(__file__).with_name("e20.py.script"),
            CORE.relative_build_path("ble8266_e20.py"),
        )
        cg.add_platformio_option("extra_scripts", ["pre:ble8266_e20.py"])
        return
    from esphome.components.esp8266 import build_surgery as ld
    if getattr(ld, "_ble8266_bank", False):
        return
    original = ld.relocate_ratetable
    fingerprint = ld.surgery_fingerprint
    reservation = """KEEP(*(.ble8266_bank))
    ASSERT(ABSOLUTE(ble8266_bank) == 0x3ffe8000, "E20 bank misplaced");
    ASSERT(ABSOLUTE(.) == 0x3fff0008, "E20 bank size mismatch");
    . = ALIGN(16);
    """
    def reserve(script):
        script = original(script)
        if script.count(ld.RATETABLE_RULE) != 1:
            raise RuntimeError("Unsupported ESP8266 linker script")
        return script.replace(ld.RATETABLE_RULE, reservation + ld.RATETABLE_RULE, 1)
    ld.relocate_ratetable = reserve
    ld.surgery_fingerprint = lambda: hashlib.sha256(
        (fingerprint() + reservation).encode()).hexdigest()
    ld._ble8266_bank = True


async def to_code(config):
    _reserve_capture_bank()
    if "ota" in CORE.config:
        from esphome.components import ota
        header = Path(ota.__file__).with_name("ota_backend.h")
        if "class UpdateLock" not in header.read_text(encoding="utf-8"):
            ota.request_ota_state_listeners()
            cg.add_define("BLE8266_OTA_LISTENER")
    cg.add_define("BLE8266_RSSI_OFFSET_DB", config["rssi_offset_db"])
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_interval_ms(config["interval_ms"]))
    cg.add(var.set_scan_window(config["scan_window_us"]))
    if "subscribed" in config:
        cg.add(var.set_subscribed(await binary_sensor.new_binary_sensor(config["subscribed"])))
    if "memory_protection" in config:
        cg.add(var.set_memory_protection(await binary_sensor.new_binary_sensor(config["memory_protection"])))
    for index, key in enumerate(COUNTERS + tuple(k for k, _, _ in GAUGES)):
        if key in config:
            cg.add(var.set_counter(index, await sensor.new_sensor(config[key])))
