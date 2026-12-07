from typing import Any

import esphome.codegen as cg
from esphome.components import sensor
import esphome.config_validation as cv
from esphome.const import (
    CONF_ID,
    CONF_TIMEOUT,
    STATE_CLASS_MEASUREMENT,
)
from esphome.cpp_generator import RawExpression
from esphome.types import ConfigType

from . import IsoTpComponent, isotp_ns

DEPENDENCIES = ["isotp"]

CONF_ISOTP_ID = "isotp_id"
CONF_TX_ID = "tx_id"
CONF_RX_ID = "rx_id"
CONF_REQUEST = "request"
CONF_BYTE = "byte"
CONF_BYTES = "bytes"
CONF_SCALE = "scale"
CONF_OFFSET = "offset"
CONF_SIGNED = "signed"
CONF_MIN_VALUE = "min_value"
CONF_MAX_VALUE = "max_value"
CONF_TIMES = "times"

IsoTpSensor = isotp_ns.class_(
    "IsoTpSensor", sensor.Sensor, cg.PollingComponent
)


def validate_request(value: Any) -> list[int]:
    """Accept "22 01 01 09" or [0x22, 0x01, 0x01, 0x09] and refuse anything but 0x22."""
    if isinstance(value, str):
        parts = value.replace(",", " ").split()
        try:
            request = [int(part, 16) for part in parts]
        except ValueError as err:
            raise cv.Invalid(
                f"request must be space separated hex bytes, e.g. '22 01 01 09' ({err})"
            ) from err
    elif isinstance(value, list):
        request = cv.Schema([cv.hex_uint8_t])(value)
    else:
        raise cv.Invalid("request must be a hex string or a list of bytes")

    if not request:
        raise cv.Invalid("request must not be empty")
    if len(request) > 7:
        raise cv.Invalid(
            "only ISO-TP single frames are sent, so the request can hold at most 7 bytes"
        )
    if request[0] != 0x22:
        raise cv.Invalid(
            f"only UDS service 0x22 (ReadDataByIdentifier) may be sent, got 0x{request[0]:02X}. "
            "This device is read-only."
        )
    if len(request) < 3:
        raise cv.Invalid("a 0x22 request needs at least a two-byte data identifier")
    return request


FIELD_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_BYTE): cv.int_range(min=1, max=255),
        cv.Optional(CONF_BYTES, default=1): cv.int_range(min=1, max=4),
        cv.Optional(CONF_SCALE, default=1.0): cv.float_,
        cv.Optional(CONF_OFFSET, default=0.0): cv.float_,
        cv.Optional(CONF_SIGNED, default=False): cv.boolean,
    }
)

CONFIG_SCHEMA = (
    sensor.sensor_schema(
        IsoTpSensor,
        accuracy_decimals=1,
        state_class=STATE_CLASS_MEASUREMENT,
    )
    .extend(cv.polling_component_schema("10s"))
    .extend(
        {
            cv.GenerateID(CONF_ISOTP_ID): cv.use_id(IsoTpComponent),
            cv.Required(CONF_TX_ID): cv.hex_int_range(min=0, max=0x7FF),
            cv.Required(CONF_RX_ID): cv.hex_int_range(min=0, max=0x7FF),
            cv.Required(CONF_REQUEST): validate_request,
            cv.Required(CONF_BYTE): cv.int_range(min=1, max=255),
            cv.Optional(CONF_BYTES, default=1): cv.int_range(min=1, max=4),
            cv.Optional(CONF_SCALE, default=1.0): cv.float_,
            cv.Optional(CONF_OFFSET, default=0.0): cv.float_,
            cv.Optional(CONF_SIGNED, default=False): cv.boolean,
            # Optional second field in the same answer, multiplied with the
            # first: volts x kiloamperes = kilowatts, for instance.
            cv.Optional(CONF_TIMES): FIELD_SCHEMA,
            cv.Optional(CONF_MIN_VALUE): cv.float_,
            cv.Optional(CONF_MAX_VALUE): cv.float_,
            cv.Optional(CONF_TIMEOUT, default="500ms"): cv.positive_time_period_milliseconds,
        }
    )
)


async def to_code(config: ConfigType) -> None:
    var = await sensor.new_sensor(config)
    await cg.register_component(var, config)

    parent = await cg.get_variable(config[CONF_ISOTP_ID])
    cg.add(var.set_parent(parent))
    cg.add(var.set_can_ids(config[CONF_TX_ID], config[CONF_RX_ID]))

    request = ", ".join(f"0x{byte:02X}" for byte in config[CONF_REQUEST])
    cg.add(var.set_request(RawExpression(f"std::vector<uint8_t>{{{request}}}")))

    cg.add(
        var.set_extraction(
            config[CONF_BYTE],
            config[CONF_BYTES],
            config[CONF_SCALE],
            config[CONF_OFFSET],
            config[CONF_SIGNED],
        )
    )
    if CONF_MIN_VALUE in config:
        cg.add(var.set_min_value(config[CONF_MIN_VALUE]))
    if CONF_MAX_VALUE in config:
        cg.add(var.set_max_value(config[CONF_MAX_VALUE]))
    if CONF_TIMES in config:
        times = config[CONF_TIMES]
        cg.add(
            var.set_times(
                times[CONF_BYTE],
                times[CONF_BYTES],
                times[CONF_SCALE],
                times[CONF_OFFSET],
                times[CONF_SIGNED],
            )
        )
    cg.add(var.set_timeout_ms(config[CONF_TIMEOUT].total_milliseconds))
