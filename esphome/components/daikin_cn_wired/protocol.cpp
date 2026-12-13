#include "protocol.h"

// Protocol details and timings are derived from ESP32-Faikout (GPL-3.0):
// https://codeberg.org/RevK/ESP32-Faikout

namespace esphome::daikin_cn_wired {

static constexpr int32_t SYNC_US = 2600;
static constexpr int32_t SPACE_US = 300;
static constexpr int32_t ZERO_US = 400;
static constexpr int32_t ONE_US = 1000;
static constexpr int32_t MARGIN_US = 200;
static constexpr uint8_t PACKET_TYPE_MASK = 0x0F;
static constexpr uint8_t MODE_CHANGED_TYPE = 1;

static bool within_margin(int32_t value, int32_t expected) {
  return value >= expected - MARGIN_US && value <= expected + MARGIN_US;
}

FrameDecodeResult decode_frame(std::span<const int32_t> pulses, Packet &packet) {
  if (pulses.size() != FRAME_PULSE_COUNT)
    return FrameDecodeResult::FRAME_DECODE_RESULT_WRONG_LENGTH;
  if (pulses[0] >= 0)
    return FrameDecodeResult::FRAME_DECODE_RESULT_BAD_START_POLARITY;
  if (!within_margin(-pulses[0], SYNC_US))
    return FrameDecodeResult::FRAME_DECODE_RESULT_BAD_SYNC_DURATION;
  // Both the 900 us and 1000 us start marks seen by Faikout are accepted.
  if (pulses[1] < ONE_US - 2 * MARGIN_US || pulses[1] > ONE_US + MARGIN_US)
    return FrameDecodeResult::FRAME_DECODE_RESULT_BAD_START_DURATION;

  size_t position = 2;
  for (uint8_t &byte : packet) {
    byte = 0;
    for (uint8_t bit = 0; bit < 8; bit++) {
      const int32_t space = pulses[position++];
      const int32_t mark = pulses[position++];
      if (space >= 0 || !within_margin(-space, SPACE_US))
        return FrameDecodeResult::FRAME_DECODE_RESULT_BAD_SPACE_DURATION;
      if (mark <= 0)
        return FrameDecodeResult::FRAME_DECODE_RESULT_BAD_BIT_DURATION;
      if (within_margin(mark, ONE_US)) {
        byte |= 1U << bit;
      } else if (!within_margin(mark, ZERO_US)) {
        return FrameDecodeResult::FRAME_DECODE_RESULT_BAD_BIT_DURATION;
      }
    }
  }
  return FrameDecodeResult::FRAME_DECODE_RESULT_OK;
}

uint8_t packet_checksum(const Packet &packet) {
  const uint8_t type = packet[7] & PACKET_TYPE_MASK;
  uint8_t checksum = type;
  for (size_t i = 0; i < 7; i++)
    checksum += (packet[i] >> 4) + (packet[i] & 0x0F);
  if (type > MODE_CHANGED_TYPE)
    checksum = 0x0F - checksum;
  return (checksum << 4) | type;
}

bool checksum_is_valid(const Packet &packet) { return packet_checksum(packet) == packet[7]; }

bool is_sensor_report(const Packet &packet) { return (packet[7] & PACKET_TYPE_MASK) == 0; }

bool is_mode_changed(const Packet &packet) { return (packet[7] & PACKET_TYPE_MASK) == MODE_CHANGED_TYPE; }

bool power_is_on(const Packet &packet) { return (packet[CNW_MODE_OFFSET] & CNW_MODE_POWEROFF) == 0; }

void finalize_command(Packet &packet) {
  // Faikout uses these controller values even though incoming mode packets contain other values.
  packet[1] = 0x04;
  packet[2] = 0x50;
  packet[CNW_CRC_TYPE_OFFSET] = 0;
  packet[CNW_CRC_TYPE_OFFSET] = packet_checksum(packet);
}

uint8_t decode_bcd(uint8_t value) { return (value >> 4) * 10 + (value & 0x0F); }

uint8_t encode_bcd(uint8_t value) { return ((value / 10) << 4) | (value % 10); }

}  // namespace esphome::daikin_cn_wired
