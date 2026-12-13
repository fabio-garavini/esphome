import esphome.codegen as cg
from esphome.components import climate, sensor
import esphome.config_validation as cv
from esphome.const import CONF_HUMIDITY_SENSOR, CONF_SENSOR
import esphome.final_validate as fv
from esphome.types import ConfigType

from . import (
    CONF_DAIKIN_CN_WIRED_ID,
    DOMAIN,
    DaikinCnWiredComponent,
    daikin_cn_wired_ns,
)

DEPENDENCIES = ["daikin_cn_wired"]

DaikinCnWiredClimate = daikin_cn_wired_ns.class_(
    "DaikinCnWiredClimate",
    climate.Climate,
    cg.Component,
    cg.Parented.template(DaikinCnWiredComponent),
)

CONFIG_SCHEMA = (
    climate.climate_schema(DaikinCnWiredClimate)
    .extend(
        {
            cv.GenerateID(CONF_DAIKIN_CN_WIRED_ID): cv.use_id(DaikinCnWiredComponent),
            cv.Optional(CONF_SENSOR): cv.use_id(sensor.Sensor),
            cv.Optional(CONF_HUMIDITY_SENSOR): cv.use_id(sensor.Sensor),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
)

FINAL_VALIDATE_SCHEMA = fv.unique_platform_key(
    domain="climate",
    platform=DOMAIN,
    keys=(CONF_DAIKIN_CN_WIRED_ID,),
    message="Only one climate entity per daikin_cn_wired hub is allowed",
)


async def to_code(config: ConfigType) -> None:
    var = await climate.new_climate(config)
    await cg.register_component(var, config)
    await cg.register_parented(var, config[CONF_DAIKIN_CN_WIRED_ID])
    hub = await cg.get_variable(config[CONF_DAIKIN_CN_WIRED_ID])
    cg.add(hub.set_climate(var))
    await cg.add_variable(var.set_temperature_sensor, config.get(CONF_SENSOR))
    await cg.add_variable(var.set_humidity_sensor, config.get(CONF_HUMIDITY_SENSOR))
