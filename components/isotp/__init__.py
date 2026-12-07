import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components.canbus import CONF_CANBUS_ID, CanbusComponent
from esphome.const import CONF_ID

CODEOWNERS = ["@vemsom"]
DEPENDENCIES = ["canbus"]

CONF_PADDING = "padding"
CONF_BLOCK_SIZE = "block_size"
CONF_ST_MIN = "st_min"
CONF_FIRST_FRAME_TIMEOUT = "first_frame_timeout"
CONF_CONSECUTIVE_FRAME_TIMEOUT = "consecutive_frame_timeout"
CONF_MAX_RESPONSE_LENGTH = "max_response_length"

isotp_ns = cg.esphome_ns.namespace("isotp")
IsoTpComponent = isotp_ns.class_("IsoTpComponent", cg.Component)

# ISO-TP (ISO 15765-2) on top of the canbus component, receive side.
#
# Only UDS service 0x22 (ReadDataByIdentifier) can be sent; that is enforced in
# C++ (isotp_tp::Link::start) and again here for the configured request bytes.
CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(IsoTpComponent),
        cv.Required(CONF_CANBUS_ID): cv.use_id(CanbusComponent),
        cv.Optional(CONF_PADDING, default=0x00): cv.hex_uint8_t,
        cv.Optional(CONF_BLOCK_SIZE, default=0x00): cv.hex_uint8_t,
        cv.Optional(CONF_ST_MIN, default=0x00): cv.hex_uint8_t,
        cv.Optional(
            CONF_FIRST_FRAME_TIMEOUT, default="150ms"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(
            CONF_CONSECUTIVE_FRAME_TIMEOUT, default="150ms"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(CONF_MAX_RESPONSE_LENGTH, default=256): cv.int_range(
            min=8, max=4095
        ),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    canbus_component = await cg.get_variable(config[CONF_CANBUS_ID])
    cg.add(var.set_canbus(canbus_component))
    cg.add(var.set_padding(config[CONF_PADDING]))
    cg.add(var.set_block_size(config[CONF_BLOCK_SIZE]))
    cg.add(var.set_st_min(config[CONF_ST_MIN]))
    cg.add(
        var.set_first_frame_timeout(
            config[CONF_FIRST_FRAME_TIMEOUT].total_milliseconds
        )
    )
    cg.add(
        var.set_consecutive_frame_timeout(
            config[CONF_CONSECUTIVE_FRAME_TIMEOUT].total_milliseconds
        )
    )
    cg.add(var.set_max_response_len(config[CONF_MAX_RESPONSE_LENGTH]))
