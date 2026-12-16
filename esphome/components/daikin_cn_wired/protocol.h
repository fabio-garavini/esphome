#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace esphome::daikin_cn_wired {

inline constexpr size_t PACKET_SIZE = 8;
inline constexpr size_t FRAME_SYMBOL_COUNT = PACKET_SIZE * 8 + 2;
inline constexpr size_t FRAME_PULSE_COUNT = FRAME_SYMBOL_COUNT * 2;
inline constexpr size_t COMMAND_SYMBOL_COUNT = PACKET_SIZE * 8 + 3;

inline constexpr size_t CNW_TEMP_OFFSET = 0;
inline constexpr size_t CNW_MODE_OFFSET = 3;
inline constexpr size_t CNW_FAN_OFFSET = 4;
inline constexpr size_t CNW_SPECIALS_OFFSET = 5;
inline constexpr size_t CNW_CRC_TYPE_OFFSET = 7;

inline constexpr uint8_t CNW_MODE_POWEROFF = 0x10;
inline constexpr uint8_t CNW_MODE_MASK = 0x0F;
inline constexpr uint8_t CNW_DRY = 0;
inline constexpr uint8_t CNW_FAN = 1;
inline constexpr uint8_t CNW_COOL = 2;
inline constexpr uint8_t CNW_HEAT = 4;
inline constexpr uint8_t CNW_AUTO = 8;

inline constexpr uint8_t CNW_FAN_1 = 8;
inline constexpr uint8_t CNW_FAN_2 = 4;
inline constexpr uint8_t CNW_FAN_3 = 2;
inline constexpr uint8_t CNW_FAN_AUTO = 1;
inline constexpr uint8_t CNW_FAN_POWERFUL = 3;
inline constexpr uint8_t CNW_FAN_QUIET = 9;

inline constexpr uint8_t CNW_LED_ON = 0x80;
inline constexpr uint8_t CNW_V_SWING = 0x10;
inline constexpr uint8_t CNW_SLEEP = 0x20;

using Packet = std::array<uint8_t, PACKET_SIZE>;

enum class FrameDecodeResult : uint8_t {
  FRAME_DECODE_RESULT_OK,
  FRAME_DECODE_RESULT_WRONG_LENGTH,
  FRAME_DECODE_RESULT_BAD_START_POLARITY,
  FRAME_DECODE_RESULT_BAD_SYNC_DURATION,
  FRAME_DECODE_RESULT_BAD_START_DURATION,
  FRAME_DECODE_RESULT_BAD_SPACE_DURATION,
  FRAME_DECODE_RESULT_BAD_BIT_DURATION,
};

/// Decode 66 low/high pulse pairs. Bytes are transmitted least-significant bit first.
FrameDecodeResult decode_frame(std::span<const int32_t> pulses, Packet &packet);

/// Calculate the checksum and preserve the packet type in the low nibble.
uint8_t packet_checksum(const Packet &packet);
bool checksum_is_valid(const Packet &packet);
bool is_sensor_report(const Packet &packet);
bool is_mode_changed(const Packet &packet);
bool power_is_on(const Packet &packet);
void finalize_command(Packet &packet);

uint8_t decode_bcd(uint8_t value);
uint8_t encode_bcd(uint8_t value);

}  // namespace esphome::daikin_cn_wired
