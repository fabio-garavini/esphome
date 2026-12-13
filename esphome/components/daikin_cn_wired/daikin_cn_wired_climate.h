#pragma once

#include "daikin_cn_wired.h"
#include "esphome/components/climate/climate.h"
#include "esphome/components/sensor/sensor.h"

namespace esphome::daikin_cn_wired {

class DaikinCnWiredClimate final : public climate::Climate, public Component, public Parented<DaikinCnWiredComponent> {
 public:
  void setup() override;
  void dump_config() override;
  climate::ClimateTraits traits() override;
  void update_from_packet(const Packet &packet);
  void update_room_temperature(uint8_t encoded);
  void set_temperature_sensor(sensor::Sensor *sensor) { this->temperature_sensor_ = sensor; }
  void set_humidity_sensor(sensor::Sensor *sensor) { this->humidity_sensor_ = sensor; }

 protected:
  void control(const climate::ClimateCall &call) override;
  float sensor_temperature_(const sensor::Sensor *sensor, float state) const;
  bool encode_mode_(Packet &packet, climate::ClimateMode mode);
  bool encode_fan_(Packet &packet, climate::ClimateFanMode fan_mode);
  void encode_swing_(Packet &packet, climate::ClimateSwingMode swing_mode);
  void restore_packet_();
  void clear_presets_(Packet &packet);
  void apply_sleep_preset_(Packet &packet);
  void apply_turbo_preset_(Packet &packet);
  void save_preset_state_();

  struct PresetBaseline {
    uint8_t fan;
    uint8_t led;
  };

  sensor::Sensor *temperature_sensor_{nullptr};
  sensor::Sensor *humidity_sensor_{nullptr};
  ESPPreferenceObject preset_baseline_rtc_;
  uint8_t last_regular_fan_{CNW_FAN_AUTO};
  bool last_regular_led_{true};
  bool preset_saved_{false};
};

}  // namespace esphome::daikin_cn_wired
