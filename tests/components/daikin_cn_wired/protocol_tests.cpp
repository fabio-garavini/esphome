#include <gtest/gtest.h>

#include "esphome/components/daikin_cn_wired/protocol.h"

namespace esphome::daikin_cn_wired::testing {

static Packet make_packet(bool power_on, uint8_t type = 1) {
  Packet packet{0x24, 0x04, 0x50, uint8_t(power_on ? 0x04 : 0x14), 0x01, 0x80, 0x10, type};
  packet[7] = packet_checksum(packet);
  return packet;
}

static std::array<int32_t, FRAME_PULSE_COUNT> encode_frame(const Packet &packet) {
  std::array<int32_t, FRAME_PULSE_COUNT> pulses{};
  pulses[0] = -2600;
  pulses[1] = 1000;
  size_t position = 2;
  for (const uint8_t byte : packet) {
    for (uint8_t bit = 0; bit < 8; bit++) {
      pulses[position++] = -300;
      pulses[position++] = byte & (1U << bit) ? 1000 : 400;
    }
  }
  return pulses;
}

TEST(DaikinCnWiredProtocol, DecodesPowerStateLeastSignificantBitFirst) {
  for (const bool power_on : {false, true}) {
    SCOPED_TRACE(power_on);
    const Packet expected = make_packet(power_on);
    Packet decoded{};
    EXPECT_EQ(decode_frame(encode_frame(expected), decoded), FrameDecodeResult::FRAME_DECODE_RESULT_OK);
    EXPECT_EQ(decoded, expected);
    ASSERT_TRUE(checksum_is_valid(decoded));
    ASSERT_TRUE(is_mode_changed(decoded));
    EXPECT_EQ(power_is_on(decoded), power_on);
  }
}

TEST(DaikinCnWiredProtocol, AcceptsAlternativeStartMark) {
  const Packet expected = make_packet(true);
  auto pulses = encode_frame(expected);
  pulses[1] = 900;
  Packet decoded{};
  EXPECT_EQ(decode_frame(pulses, decoded), FrameDecodeResult::FRAME_DECODE_RESULT_OK);
  EXPECT_EQ(decoded, expected);
}

TEST(DaikinCnWiredProtocol, PowerCommandsUseKnownGoodControllerFields) {
  for (const bool power_on : {false, true}) {
    SCOPED_TRACE(power_on);
    const Packet last_mode = make_packet(!power_on);
    Packet command = last_mode;
    if (power_on) {
      command[CNW_MODE_OFFSET] &= ~CNW_MODE_POWEROFF;
    } else {
      command[CNW_MODE_OFFSET] |= CNW_MODE_POWEROFF;
    }
    finalize_command(command);
    for (const size_t i : {0, 4, 5, 6})
      EXPECT_EQ(command[i], last_mode[i]);
    EXPECT_EQ(command[1], 0x04);
    EXPECT_EQ(command[2], 0x50);
    EXPECT_TRUE(checksum_is_valid(command));
    EXPECT_EQ(command[7] & 0x0F, 0);
    EXPECT_EQ(power_is_on(command), power_on);
  }
}

TEST(DaikinCnWiredProtocol, BcdTemperatureRoundTrip) {
  for (const uint8_t temperature : {16, 21, 24, 30})
    EXPECT_EQ(decode_bcd(encode_bcd(temperature)), temperature);
}

TEST(DaikinCnWiredProtocol, SensorReportHasNoPowerState) {
  Packet decoded{};
  ASSERT_EQ(decode_frame(encode_frame(make_packet(true, 0)), decoded), FrameDecodeResult::FRAME_DECODE_RESULT_OK);
  EXPECT_TRUE(checksum_is_valid(decoded));
  EXPECT_FALSE(is_mode_changed(decoded));
}

TEST(DaikinCnWiredProtocol, DistinguishesSensorReportsFromUnknownTypes) {
  EXPECT_TRUE(is_sensor_report(make_packet(true, 0)));
  EXPECT_FALSE(is_sensor_report(make_packet(true, 2)));
}

TEST(DaikinCnWiredProtocol, DetectsBadChecksum) {
  auto pulses = encode_frame(make_packet(true));
  Packet decoded{};
  ASSERT_EQ(decode_frame(pulses, decoded), FrameDecodeResult::FRAME_DECODE_RESULT_OK);
  decoded[3] ^= 0x01;
  EXPECT_FALSE(checksum_is_valid(decoded));
}

TEST(DaikinCnWiredProtocol, RejectsWrongLength) {
  auto pulses = encode_frame(make_packet(true));
  Packet decoded{};
  EXPECT_EQ(decode_frame(std::span<const int32_t>(pulses).first(128), decoded),
            FrameDecodeResult::FRAME_DECODE_RESULT_WRONG_LENGTH);
}

TEST(DaikinCnWiredProtocol, RejectsMalformedPulses) {
  struct TestCase {
    size_t index;
    int32_t value;
    FrameDecodeResult expected;
  };
  static constexpr TestCase CASES[] = {
      {0, 2600, FrameDecodeResult::FRAME_DECODE_RESULT_BAD_START_POLARITY},
      {0, -2000, FrameDecodeResult::FRAME_DECODE_RESULT_BAD_SYNC_DURATION},
      {1, 500, FrameDecodeResult::FRAME_DECODE_RESULT_BAD_START_DURATION},
      {2, -700, FrameDecodeResult::FRAME_DECODE_RESULT_BAD_SPACE_DURATION},
      {3, 700, FrameDecodeResult::FRAME_DECODE_RESULT_BAD_BIT_DURATION},
  };
  for (const auto &test : CASES) {
    auto pulses = encode_frame(make_packet(true));
    pulses[test.index] = test.value;
    Packet decoded{};
    EXPECT_EQ(decode_frame(pulses, decoded), test.expected);
  }
}

}  // namespace esphome::daikin_cn_wired::testing
