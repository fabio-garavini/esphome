#include "inspire_remote.h"

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::inspire_remote {

ESPHOME_LOG_TAG(TAG, "inspire_remote");

namespace {

// A frame contains 11 mark/space pairs, a final mark and the gap that follows it. Folding the final
// bit space into that gap produces the same waveform as two consecutive spaces without redundant entries.
void encode_frame(remote_base::RemoteTransmitData *data, uint16_t frame, uint32_t trailing_space) {
  for (uint8_t bit = 0; bit < INSPIRE_REMOTE_FRAME_SIZE; bit++) {
    const bool one = (frame & (1U << (INSPIRE_REMOTE_FRAME_SIZE - bit - 1))) != 0;
    data->mark(one ? INSPIRE_REMOTE_ONE_MARK : INSPIRE_REMOTE_ZERO_MARK);
    const uint32_t bit_space = one ? INSPIRE_REMOTE_ONE_SPACE : INSPIRE_REMOTE_ZERO_SPACE;
    data->space(bit + 1 == INSPIRE_REMOTE_FRAME_SIZE ? trailing_space + bit_space : bit_space);
  }
}

bool decode_frame(remote_base::RemoteReceiveData &data, uint16_t &frame) {
  frame = 0;
  for (uint8_t bit = 0; bit < INSPIRE_REMOTE_FRAME_SIZE; bit++) {
    bool one;
    if (data.expect_mark(INSPIRE_REMOTE_ONE_MARK)) {
      one = true;
    } else if (data.expect_mark(INSPIRE_REMOTE_ZERO_MARK)) {
      one = false;
    } else {
      return false;
    }

    frame |= static_cast<uint16_t>(one) << (INSPIRE_REMOTE_FRAME_SIZE - bit - 1);
    if (bit + 1 != INSPIRE_REMOTE_FRAME_SIZE &&
        !data.expect_space(one ? INSPIRE_REMOTE_ONE_SPACE : INSPIRE_REMOTE_ZERO_SPACE)) {
      return false;
    }
  }
  return true;
}

bool expect_frame(remote_base::RemoteReceiveData &data, uint16_t expected, uint32_t trailing_space) {
  uint16_t frame;
  if (!decode_frame(data, frame) || frame != expected)
    return false;
  const uint32_t bit_space = (frame & 1) != 0 ? INSPIRE_REMOTE_ONE_SPACE : INSPIRE_REMOTE_ZERO_SPACE;
  return data.expect_space(trailing_space + bit_space);
}

uint16_t command_bit(uint8_t code) {
  switch (code) {
    case INSPIRE_REMOTE_HIGH:
      return 1U << 0;
    case INSPIRE_REMOTE_MEDIUM:
      return 1U << 1;
    case INSPIRE_REMOTE_LOW:
      return 1U << 2;
    case INSPIRE_REMOTE_OFF:
      return 1U << 3;
    case INSPIRE_REMOTE_LIGHT:
      return 1U << 4;
    case INSPIRE_REMOTE_2H:
      return 1U << 5;
    case INSPIRE_REMOTE_4H:
      return 1U << 6;
    case INSPIRE_REMOTE_8H:
      return 1U << 7;
    default:
      return 0;
  }
}

}  // namespace

uint8_t command_for_speed(uint8_t speed) { return progmem_read_byte(&INSPIRE_REMOTE_SPEED_COMMANDS[speed - 1]); }

uint8_t speed_for_command(uint8_t code) {
  for (uint8_t speed = 1; speed <= sizeof(INSPIRE_REMOTE_SPEED_COMMANDS); speed++) {
    if (progmem_read_byte(&INSPIRE_REMOTE_SPEED_COMMANDS[speed - 1]) == code)
      return speed;
  }
  return 0;
}

void InspireRemote::dump_config() { ESP_LOGCONFIG(TAG, "Inspire Remote:"); }

void InspireRemote::transmit_code(uint8_t code) {
  auto transmit = this->transmitter_->transmit();
  auto *data = transmit.get_data();
  data->set_carrier_frequency(INSPIRE_REMOTE_IR_FREQUENCY);
  data->reserve((INSPIRE_REMOTE_REPEATS + 2) * INSPIRE_REMOTE_FRAME_SIZE * 2);

  const uint16_t prefix = INSPIRE_REMOTE_FIXED << 8;
  encode_frame(data, prefix | INSPIRE_REMOTE_HEADER1, INSPIRE_REMOTE_MESSAGE_SPACE);
  encode_frame(data, prefix | INSPIRE_REMOTE_HEADER2, INSPIRE_REMOTE_MESSAGE_SPACE);
  for (uint8_t repeat = 0; repeat < INSPIRE_REMOTE_REPEATS; repeat++) {
    const uint32_t trailing_space =
        repeat + 1 == INSPIRE_REMOTE_REPEATS ? INSPIRE_REMOTE_END_SPACE : INSPIRE_REMOTE_MESSAGE_SPACE;
    encode_frame(data, prefix | code, trailing_space);
  }

  ESP_LOGV(TAG, "Transmitting command 0x%02X", code);
  const uint32_t now = millis();
  if (now - this->last_sent_time_ >= INSPIRE_REMOTE_SELF_ECHO_DELAY)
    this->recently_sent_commands_ = 0;
  this->recently_sent_commands_ |= command_bit(code);
  this->last_sent_time_ = now;
  transmit.perform();
}

bool InspireRemote::on_receive(remote_base::RemoteReceiveData data) {
  // A transmission starts with two headers, followed by the repeated command. Decoding the first
  // command is enough to update the entities; its fixed prefix and both headers reject other protocols.
  const uint16_t prefix = INSPIRE_REMOTE_FIXED << 8;
  if (!expect_frame(data, prefix | INSPIRE_REMOTE_HEADER1, INSPIRE_REMOTE_MESSAGE_SPACE) ||
      !expect_frame(data, prefix | INSPIRE_REMOTE_HEADER2, INSPIRE_REMOTE_MESSAGE_SPACE)) {
    return false;
  }

  uint16_t frame;
  if (!decode_frame(data, frame) || (frame >> 8) != INSPIRE_REMOTE_FIXED)
    return false;

  const uint8_t code = frame & 0xFF;
  const uint16_t bit = command_bit(code);
  if ((this->recently_sent_commands_ & bit) != 0 && millis() - this->last_sent_time_ < INSPIRE_REMOTE_SELF_ECHO_DELAY) {
    return false;
  }

  ESP_LOGV(TAG, "Received command 0x%02X", code);
  return this->parse_code_(code);
}

bool InspireRemote::parse_code_(uint8_t code) {
  switch (code) {
    case INSPIRE_REMOTE_HIGH:
    case INSPIRE_REMOTE_MEDIUM:
    case INSPIRE_REMOTE_LOW: {
#ifdef USE_FAN
      this->update_fan_(true, speed_for_command(code));
#endif
      return true;
    }
    case INSPIRE_REMOTE_OFF:
#ifdef USE_FAN
      this->update_fan_(false);
#endif
      return true;
    case INSPIRE_REMOTE_LIGHT:
#ifdef USE_LIGHT
      this->toggle_light_state_();
#endif
      return true;
    case INSPIRE_REMOTE_2H:
    case INSPIRE_REMOTE_4H:
    case INSPIRE_REMOTE_8H:
      // Timer commands do not immediately change the fan or light state.
      return true;
    default:
      ESP_LOGV(TAG, "Unknown command 0x%02X", code);
      return false;
  }
}

#ifdef USE_LIGHT
void InspireRemote::set_restored_light_state(bool state) { this->assumed_light_state_ = state; }

void InspireRemote::write_light_state(bool state) {
  // A toggle-only light must not be commanded for an idempotent write.
  if (state == this->assumed_light_state_)
    return;

  this->assumed_light_state_ = state;
  this->transmit_code(INSPIRE_REMOTE_LIGHT);
}

void InspireRemote::toggle_light_state_() {
  if (this->light_ == nullptr)
    return;

  const bool state = !this->assumed_light_state_;
  this->assumed_light_state_ = state;
  auto call = this->light_->make_call();
  call.set_state(state);
  call.perform();
}
#endif

#ifdef USE_FAN
void InspireRemote::update_fan_(bool state, uint8_t speed) {
  if (this->fan_ == nullptr)
    return;

  bool changed = this->fan_->state != state;
  if (state) {
    changed |= this->fan_->speed != speed;
    this->fan_->speed = speed;
  }
  this->fan_->state = state;
  if (changed)
    this->fan_->publish_state();
}
#endif

}  // namespace esphome::inspire_remote
