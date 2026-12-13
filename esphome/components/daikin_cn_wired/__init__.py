from esphome import pins
import esphome.codegen as cg
from esphome.components import esp32, esp32_rmt
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_RX_PIN, CONF_TX_PIN
from esphome.types import ConfigType

AUTO_LOAD = ["climate", "sensor"]
CODEOWNERS = ["@fabio-garavini"]
DEPENDENCIES = ["esp32"]
DOMAIN = "daikin_cn_wired"

CONF_DAIKIN_CN_WIRED_ID = "daikin_cn_wired_id"

daikin_cn_wired_ns = cg.esphome_ns.namespace(DOMAIN)
DaikinCnWiredComponent = daikin_cn_wired_ns.class_(
    "DaikinCnWiredComponent", cg.Component
)

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(DaikinCnWiredComponent),
            cv.Required(CONF_RX_PIN): pins.internal_gpio_input_pin_schema,
            cv.Required(CONF_TX_PIN): pins.internal_gpio_output_pin_schema,
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
    # A frame needs 66 symbols, so each direction reserves two RMT memory blocks.
    .add_extra(esp32_rmt.request_rmt_channels((("RX", 2), ("TX", 2)), 600.0)),
    esp32.only_on_variant(
        unsupported=list(esp32_rmt.VARIANTS_NO_RMT),
        msg_prefix="daikin_cn_wired",
    ),
)

FINAL_VALIDATE_SCHEMA = esp32_rmt.final_validate_rmt_channels


async def to_code(config: ConfigType) -> None:
    pin = await cg.gpio_pin_expression(config[CONF_RX_PIN])
    tx_pin = await cg.gpio_pin_expression(config[CONF_TX_PIN])
    var = cg.new_Pvariable(config[CONF_ID], pin, tx_pin)
    await cg.register_component(var, config)
    esp32.include_builtin_idf_component("esp_driver_rmt")
    esp32_rmt.register_rmt_channel(config)
