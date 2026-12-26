"""Experimental receiver-only override for ESP8266 and native API 2026.6.5 and 2026.12.2."""
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ACTIVE

DEPENDENCIES = ["esp8266", "api", "ble8266"]


def _passive_only(value):
    if cv.boolean(value):
        raise cv.Invalid("ESP8266 only forwards passive advertisements")
    return False


CONFIG_SCHEMA = cv.Schema({cv.Optional(CONF_ACTIVE, default=False): _passive_only})


async def to_code(config):
    cg.add_define("BLUETOOTH_PROXY_ADVERTISEMENT_BATCH_SIZE", 1)
    # Older ESPHome compiled all Bluetooth handlers together, even for
    # receive-only scanners. Advertise zero slots in that legacy API.
    from esphome.components import api
    from pathlib import Path
    header = Path(api.__file__).with_name("api_pb2.h")
    if "USE_BLUETOOTH_PROXY_CONNECTIONS" not in header.read_text(encoding="utf-8"):
        cg.add_define("BLUETOOTH_PROXY_MAX_CONNECTIONS", 0)
        cg.add_define("BLE8266_LEGACY_API")
    cg.add_define("USE_BLUETOOTH_PROXY")
