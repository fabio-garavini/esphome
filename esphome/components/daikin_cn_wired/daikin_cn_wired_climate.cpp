#include "daikin_cn_wired_climate.h"
#include "esphome/core/log.h"

#include <cmath>

namespace esphome::daikin_cn_wired {

ESPHOME_LOG_TAG(TAG, "daikin_cn_wired.climate");

static constexpr float MIN_TEMPERATURE = 16.0f;
static constexpr float MAX_TEMPERATURE = 30.0f;
static constexpr char TURBO_PRESET[] = "Turbo";

static optional<climate::ClimateFanMode> decode_fan_mode_(uint8_t value);
static uint8_t encode_fan_mode_(climate::ClimateFanMode fan_mode);

void DaikinCnWiredClimate::setup() {
  this->set_supported_custom_presets({TURBO_PRESET});
  if (this->temperature_sensor_ != nullptr) {
    this->current_temperature = this->sensor_temperature_(this->temperature_sensor_, this->temperature_sensor_->state);
    this->temperature_sensor_->add_on_state_callback([this](float state) {
      this->current_temperature = this->sensor_temperature_(this->temperature_sensor_, state);
      this->publish_state();
    });
  }
  if (this->humidity_sensor_ != nullptr) {
    this->current_humidity = this->humidity_sensor_->state;
    this->humidity_sensor_->add_on_state_callback([this](float state) {
      this->current_humidity = state;
      this->publish_state();
    });
  }

  this->target_humidity = NAN;
  this->preset_baseline_rtc_ = this->make_entity_preference<PresetBaseline>();
  if (PresetBaseline baseline; this->preset_baseline_rtc_.load(&baseline)) {
    this->last_regular_fan_ = baseline.fan;
    this->last_regular_led_ = baseline.led != 0;
    this->preset_saved_ = true;
  }
  if (auto restore = this->restore_state_()) {
    restore->apply(this);
  } else {
    this->mode = climate::CLIMATE_MODE_OFF;
    this->action = climate::CLIMATE_ACTION_OFF;
    this->target_temperature = 24.0f;
    this->fan_mode = climate::CLIMATE_FAN_AUTO;
    this->preset = climate::CLIMATE_PRESET_NONE;
    this->swing_mode = climate::CLIMATE_SWING_OFF;
  }
  if (!this->preset_saved_ && this->fan_mode.has_value())
    this->last_regular_fan_ = encode_fan_mode_(*this->fan_mode);
  this->restore_packet_();
  this->publish_state();
}

void DaikinCnWiredClimate::dump_config() {
  LOG_CLIMATE("", "Daikin CN_WIRED Climate", this);
  LOG_SENSOR("  ", "Temperature", this->temperature_sensor_);
  LOG_SENSOR("  ", "Humidity", this->humidity_sensor_);
}

climate::ClimateTraits DaikinCnWiredClimate::traits() {
  climate::ClimateTraits traits;
  traits.set_supported_modes({
      climate::CLIMATE_MODE_OFF,
      climate::CLIMATE_MODE_FAN_ONLY,
      climate::CLIMATE_MODE_DRY,
      climate::CLIMATE_MODE_COOL,
      climate::CLIMATE_MODE_HEAT,
      climate::CLIMATE_MODE_HEAT_COOL,
  });
  traits.set_supported_fan_modes({
      climate::CLIMATE_FAN_AUTO,
      climate::CLIMATE_FAN_LOW,
      climate::CLIMATE_FAN_MEDIUM,
      climate::CLIMATE_FAN_HIGH,
      climate::CLIMATE_FAN_QUIET,
  });
  traits.set_supported_presets({climate::CLIMATE_PRESET_NONE, climate::CLIMATE_PRESET_SLEEP});
  traits.set_supported_swing_modes({climate::CLIMATE_SWING_OFF, climate::CLIMATE_SWING_VERTICAL});
  traits.set_visual_min_temperature(MIN_TEMPERATURE);
  traits.set_visual_max_temperature(MAX_TEMPERATURE);
  traits.set_visual_temperature_step(1.0f);
  traits.set_visual_current_temperature_step(0.1f);
  traits.add_feature_flags(climate::CLIMATE_SUPPORTS_CURRENT_TEMPERATURE);
  if (this->humidity_sensor_ != nullptr)
    traits.add_feature_flags(climate::CLIMATE_SUPPORTS_CURRENT_HUMIDITY);
  return traits;
}

float DaikinCnWiredClimate::sensor_temperature_(const sensor::Sensor *sensor, float state) const {
  const StringRef unit = sensor->get_unit_of_measurement_ref();
  if (unit == "°F")
    return (state - 32.0f) * 5.0f / 9.0f;
  if (unit == "K")
    return state - 273.15f;
  return state;
}

void DaikinCnWiredClimate::update_room_temperature(uint8_t encoded) {
  if (this->temperature_sensor_ != nullptr || (encoded & 0x0F) > 9 || (encoded >> 4) > 9)
    return;
  const float temperature = decode_bcd(encoded);
  if (temperature < -50.0f || temperature > 99.0f)
    return;
  this->current_temperature = temperature;
  this->publish_state();
}

static optional<climate::ClimateFanMode> decode_fan_mode_(uint8_t value) {
  switch (value) {
    case CNW_FAN_1:
      return climate::CLIMATE_FAN_LOW;
    case CNW_FAN_2:
      return climate::CLIMATE_FAN_MEDIUM;
    case CNW_FAN_3:
      return climate::CLIMATE_FAN_HIGH;
    case CNW_FAN_QUIET:
      return climate::CLIMATE_FAN_QUIET;
    case CNW_FAN_AUTO:
      return climate::CLIMATE_FAN_AUTO;
    default:
      return {};
  }
}

static uint8_t encode_fan_mode_(climate::ClimateFanMode fan_mode) {
  switch (fan_mode) {
    case climate::CLIMATE_FAN_LOW:
      return CNW_FAN_1;
    case climate::CLIMATE_FAN_MEDIUM:
      return CNW_FAN_2;
    case climate::CLIMATE_FAN_HIGH:
      return CNW_FAN_3;
    case climate::CLIMATE_FAN_QUIET:
      return CNW_FAN_QUIET;
    case climate::CLIMATE_FAN_AUTO:
      return CNW_FAN_AUTO;
    default:
      return 0;
  }
}

void DaikinCnWiredClimate::update_from_packet(const Packet &packet) {
  const uint8_t encoded = packet[CNW_TEMP_OFFSET];
  const uint8_t temperature = decode_bcd(encoded);
  if ((encoded & 0x0F) <= 9 && (encoded >> 4) <= 9 && temperature >= MIN_TEMPERATURE &&
      temperature <= MAX_TEMPERATURE) {
    this->target_temperature = temperature;
  } else {
    ESP_LOGV(TAG, "Ignoring invalid target temperature 0x%02X", encoded);
  }
  if (!power_is_on(packet)) {
    this->mode = climate::CLIMATE_MODE_OFF;
  } else {
    switch (packet[CNW_MODE_OFFSET] & CNW_MODE_MASK) {
      case CNW_DRY:
        this->mode = climate::CLIMATE_MODE_DRY;
        break;
      case CNW_FAN:
        this->mode = climate::CLIMATE_MODE_FAN_ONLY;
        break;
      case CNW_COOL:
        this->mode = climate::CLIMATE_MODE_COOL;
        break;
      case CNW_HEAT:
        this->mode = climate::CLIMATE_MODE_HEAT;
        break;
      case CNW_AUTO:
        this->mode = climate::CLIMATE_MODE_HEAT_COOL;
        break;
      default:
        break;
    }
  }

  if (const auto fan_mode = decode_fan_mode_(packet[CNW_FAN_OFFSET])) {
    this->fan_mode = *fan_mode;
  } else if (packet[CNW_FAN_OFFSET] == CNW_FAN_POWERFUL && !this->fan_mode.has_value()) {
    this->fan_mode = climate::CLIMATE_FAN_AUTO;
  }

  if (packet[CNW_FAN_OFFSET] == CNW_FAN_POWERFUL) {
    this->save_preset_state_();
    this->set_custom_preset_(TURBO_PRESET);
  } else if ((packet[CNW_SPECIALS_OFFSET] & CNW_SLEEP) != 0) {
    this->save_preset_state_();
    this->set_preset_(climate::CLIMATE_PRESET_SLEEP);
  } else {
    this->last_regular_fan_ = packet[CNW_FAN_OFFSET];
    this->last_regular_led_ = (packet[CNW_SPECIALS_OFFSET] & CNW_LED_ON) != 0;
    this->set_preset_(climate::CLIMATE_PRESET_NONE);
    this->preset_saved_ = false;
  }

  this->swing_mode =
      (packet[CNW_SPECIALS_OFFSET] & CNW_V_SWING) != 0 ? climate::CLIMATE_SWING_VERTICAL : climate::CLIMATE_SWING_OFF;
  this->publish_state();
}

bool DaikinCnWiredClimate::encode_mode_(Packet &packet, climate::ClimateMode mode) {
  if (mode == climate::CLIMATE_MODE_OFF) {
    packet[CNW_MODE_OFFSET] |= CNW_MODE_POWEROFF;
    return true;
  }

  packet[CNW_MODE_OFFSET] &= ~CNW_MODE_POWEROFF;
  switch (mode) {
    case climate::CLIMATE_MODE_DRY:
      packet[CNW_MODE_OFFSET] = (packet[CNW_MODE_OFFSET] & ~CNW_MODE_MASK) | CNW_DRY;
      return true;
    case climate::CLIMATE_MODE_FAN_ONLY:
      packet[CNW_MODE_OFFSET] = (packet[CNW_MODE_OFFSET] & ~CNW_MODE_MASK) | CNW_FAN;
      return true;
    case climate::CLIMATE_MODE_COOL:
      packet[CNW_MODE_OFFSET] = (packet[CNW_MODE_OFFSET] & ~CNW_MODE_MASK) | CNW_COOL;
      return true;
    case climate::CLIMATE_MODE_HEAT:
      packet[CNW_MODE_OFFSET] = (packet[CNW_MODE_OFFSET] & ~CNW_MODE_MASK) | CNW_HEAT;
      return true;
    case climate::CLIMATE_MODE_HEAT_COOL:
      packet[CNW_MODE_OFFSET] = (packet[CNW_MODE_OFFSET] & ~CNW_MODE_MASK) | CNW_AUTO;
      return true;
    default:
      return false;
  }
}

bool DaikinCnWiredClimate::encode_fan_(Packet &packet, climate::ClimateFanMode fan_mode) {
  const uint8_t encoded = encode_fan_mode_(fan_mode);
  if (encoded == 0)
    return false;
  packet[CNW_FAN_OFFSET] = encoded;
  return true;
}

void DaikinCnWiredClimate::encode_swing_(Packet &packet, climate::ClimateSwingMode swing_mode) {
  if (swing_mode == climate::CLIMATE_SWING_VERTICAL) {
    packet[CNW_SPECIALS_OFFSET] |= 0x50;
    packet[6] = 0x11;
  } else {
    packet[CNW_SPECIALS_OFFSET] &= (CNW_LED_ON | CNW_SLEEP);
    packet[6] = 0x10;
  }
}

void DaikinCnWiredClimate::restore_packet_() {
  Packet packet = this->parent_->command_packet();
  const float temperature = std::isnan(this->target_temperature) ? 24.0f : this->target_temperature;
  packet[CNW_TEMP_OFFSET] = encode_bcd(static_cast<uint8_t>(temperature));
  this->encode_mode_(packet, this->mode);
  this->encode_fan_(packet, this->fan_mode.value_or(climate::CLIMATE_FAN_AUTO));
  this->encode_swing_(packet, this->swing_mode);
  if (this->has_custom_preset()) {
    this->apply_turbo_preset_(packet);
  } else if (this->preset.value_or(climate::CLIMATE_PRESET_NONE) == climate::CLIMATE_PRESET_SLEEP) {
    this->apply_sleep_preset_(packet);
  } else {
    this->clear_presets_(packet);
  }
  finalize_command(packet);
  this->parent_->set_command_packet(packet);
}

void DaikinCnWiredClimate::save_preset_state_() {
  const bool preset_active =
      this->has_custom_preset() || this->preset.value_or(climate::CLIMATE_PRESET_NONE) != climate::CLIMATE_PRESET_NONE;
  if (preset_active)
    return;
  this->preset_saved_ = true;
  const PresetBaseline baseline{this->last_regular_fan_, this->last_regular_led_};
  this->preset_baseline_rtc_.save(&baseline);
}

void DaikinCnWiredClimate::clear_presets_(Packet &packet) {
  const bool sleep_active = this->preset.value_or(climate::CLIMATE_PRESET_NONE) == climate::CLIMATE_PRESET_SLEEP;
  const bool preset_active =
      this->has_custom_preset() || this->preset.value_or(climate::CLIMATE_PRESET_NONE) != climate::CLIMATE_PRESET_NONE;
  if (preset_active) {
    packet[CNW_SPECIALS_OFFSET] &= ~CNW_SLEEP;
    packet[CNW_FAN_OFFSET] = this->preset_saved_ ? this->last_regular_fan_ : CNW_FAN_AUTO;
    if (const auto fan_mode = decode_fan_mode_(packet[CNW_FAN_OFFSET]))
      this->fan_mode = *fan_mode;
    if (sleep_active) {
      if (!this->preset_saved_ || this->last_regular_led_) {
        packet[CNW_SPECIALS_OFFSET] |= CNW_LED_ON;
      } else {
        packet[CNW_SPECIALS_OFFSET] &= ~CNW_LED_ON;
      }
    }
  }
  this->preset_saved_ = false;
  this->set_preset_(climate::CLIMATE_PRESET_NONE);
}

void DaikinCnWiredClimate::apply_sleep_preset_(Packet &packet) {
  this->save_preset_state_();
  if (this->has_custom_preset())
    packet[CNW_FAN_OFFSET] = this->last_regular_fan_;
  packet[CNW_SPECIALS_OFFSET] |= CNW_SLEEP;
  this->set_preset_(climate::CLIMATE_PRESET_SLEEP);
}

void DaikinCnWiredClimate::apply_turbo_preset_(Packet &packet) {
  this->save_preset_state_();
  packet[CNW_SPECIALS_OFFSET] &= ~CNW_SLEEP;
  if (this->preset.value_or(climate::CLIMATE_PRESET_NONE) == climate::CLIMATE_PRESET_SLEEP) {
    if (this->last_regular_led_) {
      packet[CNW_SPECIALS_OFFSET] |= CNW_LED_ON;
    } else {
      packet[CNW_SPECIALS_OFFSET] &= ~CNW_LED_ON;
    }
  }
  packet[CNW_FAN_OFFSET] = CNW_FAN_POWERFUL;
  this->set_custom_preset_(TURBO_PRESET);
}

void DaikinCnWiredClimate::control(const climate::ClimateCall &call) {
  Packet packet = this->parent_->command_packet();
  if (const auto target = call.get_target_temperature()) {
    const float temperature = clamp<float>(roundf(*target), MIN_TEMPERATURE, MAX_TEMPERATURE);
    packet[CNW_TEMP_OFFSET] = encode_bcd(static_cast<uint8_t>(temperature));
    this->target_temperature = temperature;
  }

  if (const auto mode = call.get_mode()) {
    if (!this->encode_mode_(packet, *mode))
      return;
    this->mode = *mode;
  }

  if (const auto fan_mode = call.get_fan_mode()) {
    this->clear_presets_(packet);
    if (!this->encode_fan_(packet, *fan_mode))
      return;
    this->fan_mode = *fan_mode;
  }

  if (const auto swing_mode = call.get_swing_mode()) {
    this->encode_swing_(packet, *swing_mode);
    this->swing_mode = *swing_mode;
  }

  if (call.has_custom_preset()) {
    if (call.get_custom_preset() == TURBO_PRESET)
      this->apply_turbo_preset_(packet);
  } else if (const auto preset = call.get_preset()) {
    if (*preset == climate::CLIMATE_PRESET_SLEEP) {
      this->apply_sleep_preset_(packet);
    } else {
      this->clear_presets_(packet);
    }
  }

  finalize_command(packet);
  if (!this->parent_->queue_command(packet)) {
    ESP_LOGW(TAG, "Unable to queue the CN_WIRED command");
    if (this->parent_->has_mode_packet())
      this->update_from_packet(this->parent_->received_packet());
    return;
  }
  this->publish_state();
}

}  // namespace esphome::daikin_cn_wired
