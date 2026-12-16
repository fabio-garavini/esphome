#include <gtest/gtest.h>

#include "esphome/components/daikin_cn_wired/daikin_cn_wired_climate.h"
#include "esphome/components/host/preferences.h"

namespace esphome::daikin_cn_wired::testing {

static Packet mode_packet(uint8_t mode = CNW_COOL, uint8_t fan = CNW_FAN_AUTO) {
  Packet packet{0x24, 0x00, 0x00, mode, fan, CNW_LED_ON, 0x10, 0x01};
  packet[CNW_CRC_TYPE_OFFSET] = packet_checksum(packet);
  return packet;
}

class DaikinCnWiredClimateTest : public ::testing::Test {
 protected:
  void SetUp() override {
    host::host_preferences->reset();
    this->hub_.set_climate(&this->climate_);
    this->climate_.set_parent(&this->hub_);
    this->climate_.setup();
  }

  void receive_(const Packet &packet) { this->hub_.update_received_packet(packet, 1); }

  DaikinCnWiredComponent hub_{nullptr, nullptr};
  DaikinCnWiredClimate climate_;
};

TEST_F(DaikinCnWiredClimateTest, TraitsExposeSupportedFeatures) {
  const auto traits = this->climate_.get_traits();
  for (const auto mode : {climate::CLIMATE_MODE_OFF, climate::CLIMATE_MODE_FAN_ONLY, climate::CLIMATE_MODE_DRY,
                          climate::CLIMATE_MODE_COOL, climate::CLIMATE_MODE_HEAT, climate::CLIMATE_MODE_HEAT_COOL}) {
    EXPECT_TRUE(traits.supports_mode(mode));
  }
  for (const auto fan : {climate::CLIMATE_FAN_AUTO, climate::CLIMATE_FAN_LOW, climate::CLIMATE_FAN_MEDIUM,
                         climate::CLIMATE_FAN_HIGH, climate::CLIMATE_FAN_QUIET}) {
    EXPECT_TRUE(traits.supports_fan_mode(fan));
  }
  EXPECT_TRUE(traits.supports_preset(climate::CLIMATE_PRESET_NONE));
  EXPECT_TRUE(traits.supports_preset(climate::CLIMATE_PRESET_SLEEP));
  EXPECT_TRUE(traits.supports_custom_preset("Turbo"));
  EXPECT_TRUE(traits.supports_swing_mode(climate::CLIMATE_SWING_OFF));
  EXPECT_TRUE(traits.supports_swing_mode(climate::CLIMATE_SWING_VERTICAL));
  EXPECT_FALSE(traits.has_feature_flags(climate::CLIMATE_SUPPORTS_ACTION));
  EXPECT_EQ(traits.get_visual_min_temperature(), 16.0f);
  EXPECT_EQ(traits.get_visual_max_temperature(), 30.0f);
  EXPECT_EQ(traits.get_visual_target_temperature_step(), 1.0f);
}

TEST_F(DaikinCnWiredClimateTest, DecodesModesAndPowerState) {
  struct TestCase {
    uint8_t raw_mode;
    climate::ClimateMode mode;
  };
  static constexpr TestCase CASES[] = {
      {CNW_DRY, climate::CLIMATE_MODE_DRY},        {CNW_FAN, climate::CLIMATE_MODE_FAN_ONLY},
      {CNW_COOL, climate::CLIMATE_MODE_COOL},      {CNW_HEAT, climate::CLIMATE_MODE_HEAT},
      {CNW_AUTO, climate::CLIMATE_MODE_HEAT_COOL},
  };
  for (const auto &test : CASES) {
    auto packet = mode_packet(test.raw_mode);
    this->receive_(packet);
    EXPECT_EQ(this->climate_.mode, test.mode);
    EXPECT_EQ(this->climate_.target_temperature, 24.0f);
  }

  auto packet = mode_packet(CNW_HEAT);
  packet[CNW_MODE_OFFSET] |= CNW_MODE_POWEROFF;
  this->receive_(packet);
  EXPECT_EQ(this->climate_.mode, climate::CLIMATE_MODE_OFF);
}

TEST_F(DaikinCnWiredClimateTest, DecodesFanModes) {
  struct TestCase {
    uint8_t raw_fan;
    climate::ClimateFanMode fan_mode;
  };
  static constexpr TestCase CASES[] = {
      {CNW_FAN_AUTO, climate::CLIMATE_FAN_AUTO},   {CNW_FAN_1, climate::CLIMATE_FAN_LOW},
      {CNW_FAN_2, climate::CLIMATE_FAN_MEDIUM},    {CNW_FAN_3, climate::CLIMATE_FAN_HIGH},
      {CNW_FAN_QUIET, climate::CLIMATE_FAN_QUIET},
  };
  for (const auto &test : CASES) {
    this->receive_(mode_packet(CNW_COOL, test.raw_fan));
    EXPECT_EQ(this->climate_.fan_mode, test.fan_mode);
  }
}

TEST_F(DaikinCnWiredClimateTest, DecodesSwingAndPresets) {
  auto packet = mode_packet(CNW_HEAT, CNW_FAN_QUIET);
  packet[CNW_SPECIALS_OFFSET] |= CNW_V_SWING;
  this->receive_(packet);
  EXPECT_EQ(this->climate_.swing_mode, climate::CLIMATE_SWING_VERTICAL);

  // Raw specials captured from the AC: quiet, quiet + Sleep, low + Sleep, then low without Sleep.
  packet[CNW_SPECIALS_OFFSET] = 0x40;
  this->receive_(packet);
  EXPECT_EQ(this->climate_.preset, climate::CLIMATE_PRESET_NONE);
  EXPECT_EQ(this->climate_.fan_mode, climate::CLIMATE_FAN_QUIET);

  packet[CNW_SPECIALS_OFFSET] = 0x60;
  this->receive_(packet);
  EXPECT_EQ(this->climate_.preset, climate::CLIMATE_PRESET_SLEEP);
  EXPECT_EQ(this->climate_.fan_mode, climate::CLIMATE_FAN_QUIET);

  packet[CNW_FAN_OFFSET] = CNW_FAN_1;
  this->receive_(packet);
  EXPECT_EQ(this->climate_.preset, climate::CLIMATE_PRESET_SLEEP);
  EXPECT_EQ(this->climate_.fan_mode, climate::CLIMATE_FAN_LOW);

  packet[CNW_SPECIALS_OFFSET] = 0x40;
  this->receive_(packet);
  EXPECT_EQ(this->climate_.preset, climate::CLIMATE_PRESET_NONE);

  packet[CNW_FAN_OFFSET] = CNW_FAN_POWERFUL;
  this->receive_(packet);
  EXPECT_TRUE(this->climate_.has_custom_preset());
  EXPECT_EQ(this->climate_.get_custom_preset(), "Turbo");
}

TEST_F(DaikinCnWiredClimateTest, ReceivedModeIsRebuiltAsControllerCommand) {
  this->receive_(mode_packet());
  const Packet &packet = this->hub_.command_packet();
  EXPECT_EQ(packet[1], 0x04);
  EXPECT_EQ(packet[2], 0x50);
  EXPECT_EQ(packet[7] & 0x0F, 0);
  EXPECT_TRUE(checksum_is_valid(packet));
}

TEST_F(DaikinCnWiredClimateTest, BuildsCompleteClimateCommand) {
  this->receive_(mode_packet());
  auto call = this->climate_.make_call();
  call.set_mode(climate::CLIMATE_MODE_HEAT);
  call.set_target_temperature(26.4f);
  call.set_fan_mode(climate::CLIMATE_FAN_HIGH);
  call.set_swing_mode(climate::CLIMATE_SWING_VERTICAL);
  call.perform();

  const Packet &packet = this->hub_.command_packet();
  EXPECT_EQ(packet[1], 0x04);
  EXPECT_EQ(packet[2], 0x50);
  EXPECT_EQ(packet[CNW_TEMP_OFFSET], 0x26);
  EXPECT_EQ(packet[CNW_MODE_OFFSET] & CNW_MODE_MASK, CNW_HEAT);
  EXPECT_EQ(packet[CNW_FAN_OFFSET], CNW_FAN_3);
  EXPECT_EQ(packet[CNW_SPECIALS_OFFSET] & 0x70, 0x50);
  EXPECT_EQ(packet[6], 0x11);
  EXPECT_TRUE(power_is_on(packet));
  EXPECT_TRUE(checksum_is_valid(packet));
}

TEST_F(DaikinCnWiredClimateTest, OffRetainsPreviousModeForNextPowerOn) {
  this->receive_(mode_packet(CNW_HEAT));
  auto off = this->climate_.make_call();
  off.set_mode(climate::CLIMATE_MODE_OFF);
  off.perform();
  EXPECT_FALSE(power_is_on(this->hub_.command_packet()));
  EXPECT_EQ(this->hub_.command_packet()[CNW_MODE_OFFSET] & CNW_MODE_MASK, CNW_HEAT);

  auto on = this->climate_.make_call();
  on.set_mode(climate::CLIMATE_MODE_HEAT_COOL);
  on.perform();
  EXPECT_TRUE(power_is_on(this->hub_.command_packet()));
  EXPECT_EQ(this->hub_.command_packet()[CNW_MODE_OFFSET] & CNW_MODE_MASK, CNW_AUTO);
}

TEST_F(DaikinCnWiredClimateTest, PresetsRestorePreviousFanAndLed) {
  this->receive_(mode_packet(CNW_COOL, CNW_FAN_2));
  auto turbo = this->climate_.make_call();
  turbo.set_preset("Turbo");
  turbo.perform();
  EXPECT_EQ(this->hub_.command_packet()[CNW_FAN_OFFSET], CNW_FAN_POWERFUL);

  auto sleep = this->climate_.make_call();
  sleep.set_preset(climate::CLIMATE_PRESET_SLEEP);
  sleep.perform();
  EXPECT_EQ(this->hub_.command_packet()[CNW_FAN_OFFSET], CNW_FAN_2);
  EXPECT_TRUE(this->hub_.command_packet()[CNW_SPECIALS_OFFSET] & CNW_LED_ON);
  EXPECT_TRUE(this->hub_.command_packet()[CNW_SPECIALS_OFFSET] & CNW_SLEEP);

  auto swing = this->climate_.make_call();
  swing.set_swing_mode(climate::CLIMATE_SWING_VERTICAL);
  swing.perform();
  EXPECT_EQ(this->hub_.command_packet()[CNW_SPECIALS_OFFSET] & 0x70, 0x70);

  auto clear = this->climate_.make_call();
  clear.set_preset(climate::CLIMATE_PRESET_NONE);
  clear.perform();
  EXPECT_EQ(this->hub_.command_packet()[CNW_FAN_OFFSET], CNW_FAN_2);
  EXPECT_TRUE(this->hub_.command_packet()[CNW_SPECIALS_OFFSET] & CNW_LED_ON);
}

TEST_F(DaikinCnWiredClimateTest, ManualFanSelectionLeavesSleepAndRestoresLed) {
  this->receive_(mode_packet());
  auto sleep = this->climate_.make_call();
  sleep.set_preset(climate::CLIMATE_PRESET_SLEEP);
  sleep.perform();

  auto fan = this->climate_.make_call();
  fan.set_fan_mode(climate::CLIMATE_FAN_LOW);
  fan.perform();
  EXPECT_EQ(this->hub_.command_packet()[CNW_FAN_OFFSET], CNW_FAN_1);
  EXPECT_TRUE(this->hub_.command_packet()[CNW_SPECIALS_OFFSET] & CNW_LED_ON);
  EXPECT_FALSE(this->hub_.command_packet()[CNW_SPECIALS_OFFSET] & CNW_SLEEP);
  EXPECT_EQ(this->climate_.preset, climate::CLIMATE_PRESET_NONE);
}

TEST_F(DaikinCnWiredClimateTest, ExternallyActivatedPresetRestoresPreviousFan) {
  this->receive_(mode_packet(CNW_COOL, CNW_FAN_2));
  auto powerful = mode_packet(CNW_COOL, CNW_FAN_POWERFUL);
  this->receive_(powerful);

  auto clear = this->climate_.make_call();
  clear.set_preset(climate::CLIMATE_PRESET_NONE);
  clear.perform();
  EXPECT_EQ(this->hub_.command_packet()[CNW_FAN_OFFSET], CNW_FAN_2);
  EXPECT_EQ(this->climate_.fan_mode, climate::CLIMATE_FAN_MEDIUM);
}

TEST_F(DaikinCnWiredClimateTest, SleepToTurboToNoneRestoresBaseline) {
  this->receive_(mode_packet(CNW_COOL, CNW_FAN_2));
  auto sleep = this->climate_.make_call();
  sleep.set_preset(climate::CLIMATE_PRESET_SLEEP);
  sleep.perform();

  auto turbo = this->climate_.make_call();
  turbo.set_preset("Turbo");
  turbo.perform();
  EXPECT_TRUE(this->hub_.command_packet()[CNW_SPECIALS_OFFSET] & CNW_LED_ON);
  EXPECT_FALSE(this->hub_.command_packet()[CNW_SPECIALS_OFFSET] & CNW_SLEEP);

  auto clear = this->climate_.make_call();
  clear.set_preset(climate::CLIMATE_PRESET_NONE);
  clear.perform();
  EXPECT_EQ(this->hub_.command_packet()[CNW_FAN_OFFSET], CNW_FAN_2);
  EXPECT_TRUE(this->hub_.command_packet()[CNW_SPECIALS_OFFSET] & CNW_LED_ON);
}

TEST_F(DaikinCnWiredClimateTest, PresetBaselineAlsoRestoresLedOff) {
  auto packet = mode_packet(CNW_COOL, CNW_FAN_2);
  packet[CNW_SPECIALS_OFFSET] &= ~CNW_LED_ON;
  this->receive_(packet);
  auto sleep = this->climate_.make_call();
  sleep.set_preset(climate::CLIMATE_PRESET_SLEEP);
  sleep.perform();
  auto clear = this->climate_.make_call();
  clear.set_preset(climate::CLIMATE_PRESET_NONE);
  clear.perform();
  EXPECT_EQ(this->hub_.command_packet()[CNW_FAN_OFFSET], CNW_FAN_2);
  EXPECT_FALSE(this->hub_.command_packet()[CNW_SPECIALS_OFFSET] & CNW_LED_ON);
}

TEST_F(DaikinCnWiredClimateTest, NativeRoomTemperatureIsUsedWithoutExternalSensor) {
  this->climate_.update_room_temperature(0x23);
  EXPECT_EQ(this->climate_.current_temperature, 23.0f);
  EXPECT_EQ(this->climate_.target_temperature, 24.0f);
  EXPECT_EQ(this->climate_.mode, climate::CLIMATE_MODE_OFF);
  this->climate_.update_room_temperature(0x1A);
  EXPECT_EQ(this->climate_.current_temperature, 23.0f);
}

TEST_F(DaikinCnWiredClimateTest, InvalidTargetTemperatureDoesNotReplacePreviousValue) {
  auto packet = mode_packet();
  packet[CNW_TEMP_OFFSET] = 0xFF;
  packet[CNW_CRC_TYPE_OFFSET] = packet_checksum(packet);
  this->receive_(packet);
  EXPECT_EQ(this->climate_.target_temperature, 24.0f);
}

TEST_F(DaikinCnWiredClimateTest, UsesHomeAssistantDefaultsBeforeFirstModePacket) {
  auto call = this->climate_.make_call();
  call.set_mode(climate::CLIMATE_MODE_COOL);
  call.perform();
  const Packet &packet = this->hub_.command_packet();
  EXPECT_EQ(packet[CNW_TEMP_OFFSET], 0x24);
  EXPECT_EQ(packet[CNW_MODE_OFFSET] & CNW_MODE_MASK, CNW_COOL);
  EXPECT_EQ(packet[CNW_FAN_OFFSET], CNW_FAN_AUTO);
  EXPECT_EQ(packet[CNW_SPECIALS_OFFSET] & CNW_V_SWING, 0);
  EXPECT_TRUE(power_is_on(packet));
  EXPECT_TRUE(checksum_is_valid(packet));
}

TEST_F(DaikinCnWiredClimateTest, RestoresStateAfterReboot) {
  this->receive_(mode_packet(CNW_HEAT, CNW_FAN_2));
  auto call = this->climate_.make_call();
  call.set_target_temperature(26.0f);
  call.set_swing_mode(climate::CLIMATE_SWING_VERTICAL);
  call.set_preset("Turbo");
  call.perform();
  this->hub_.update_received_packet(this->hub_.command_packet(), 2);

  DaikinCnWiredComponent restarted_hub{nullptr, nullptr};
  DaikinCnWiredClimate restarted;
  restarted_hub.set_climate(&restarted);
  restarted.set_parent(&restarted_hub);
  restarted.setup();

  EXPECT_EQ(restarted.mode, climate::CLIMATE_MODE_HEAT);
  EXPECT_EQ(restarted.target_temperature, 26.0f);
  EXPECT_EQ(restarted.fan_mode, climate::CLIMATE_FAN_MEDIUM);
  EXPECT_EQ(restarted.swing_mode, climate::CLIMATE_SWING_VERTICAL);
  EXPECT_TRUE(restarted.has_custom_preset());
  EXPECT_EQ(restarted.get_custom_preset(), "Turbo");
  const Packet &packet = restarted_hub.command_packet();
  EXPECT_EQ(packet[CNW_TEMP_OFFSET], 0x26);
  EXPECT_EQ(packet[CNW_MODE_OFFSET] & CNW_MODE_MASK, CNW_HEAT);
  EXPECT_EQ(packet[CNW_FAN_OFFSET], CNW_FAN_POWERFUL);
  EXPECT_EQ(packet[CNW_SPECIALS_OFFSET] & 0x70, 0x50);
  EXPECT_TRUE(checksum_is_valid(packet));

  auto clear = restarted.make_call();
  clear.set_preset(climate::CLIMATE_PRESET_NONE);
  clear.perform();
  EXPECT_EQ(restarted_hub.command_packet()[CNW_FAN_OFFSET], CNW_FAN_2);
  EXPECT_TRUE(restarted_hub.command_packet()[CNW_SPECIALS_OFFSET] & CNW_LED_ON);

  restarted_hub.update_received_packet(mode_packet(CNW_COOL, CNW_FAN_3), 3);
  auto sleep = restarted.make_call();
  sleep.set_preset(climate::CLIMATE_PRESET_SLEEP);
  sleep.perform();
  auto clear_again = restarted.make_call();
  clear_again.set_preset(climate::CLIMATE_PRESET_NONE);
  clear_again.perform();
  EXPECT_EQ(restarted_hub.command_packet()[CNW_FAN_OFFSET], CNW_FAN_3);
}

TEST_F(DaikinCnWiredClimateTest, RestoresNormalFanBaselineAfterReboot) {
  this->receive_(mode_packet(CNW_COOL, CNW_FAN_3));

  DaikinCnWiredComponent restarted_hub{nullptr, nullptr};
  DaikinCnWiredClimate restarted;
  restarted_hub.set_climate(&restarted);
  restarted.set_parent(&restarted_hub);
  restarted.setup();

  auto turbo = restarted.make_call();
  turbo.set_preset("Turbo");
  turbo.perform();
  auto clear = restarted.make_call();
  clear.set_preset(climate::CLIMATE_PRESET_NONE);
  clear.perform();
  EXPECT_EQ(restarted_hub.command_packet()[CNW_FAN_OFFSET], CNW_FAN_3);
  EXPECT_EQ(restarted.fan_mode, climate::CLIMATE_FAN_HIGH);
}

TEST(DaikinCnWiredClimateSensors, ExternalSensorsUpdateClimate) {
  DaikinCnWiredComponent hub{nullptr, nullptr};
  DaikinCnWiredClimate climate;
  sensor::Sensor temperature;
  sensor::Sensor humidity;
  hub.set_climate(&climate);
  climate.set_parent(&hub);
  climate.set_temperature_sensor(&temperature);
  climate.set_humidity_sensor(&humidity);
  temperature.publish_state(23.2f);
  humidity.publish_state(48.0f);
  climate.setup();

  EXPECT_EQ(climate.current_temperature, 23.2f);
  EXPECT_EQ(climate.current_humidity, 48.0f);
  const auto traits = climate.get_traits();
  EXPECT_TRUE(traits.has_feature_flags(climate::CLIMATE_SUPPORTS_CURRENT_TEMPERATURE |
                                       climate::CLIMATE_SUPPORTS_CURRENT_HUMIDITY));

  temperature.publish_state(23.8f);
  humidity.publish_state(50.0f);
  EXPECT_EQ(climate.current_temperature, 23.8f);
  EXPECT_EQ(climate.current_humidity, 50.0f);
}

}  // namespace esphome::daikin_cn_wired::testing
