#include "inspire_fan.h"

#include "esphome/core/log.h"

namespace esphome::inspire_remote {

ESPHOME_LOG_TAG(TAG, "inspire_remote.fan");

void InspireFan::setup() {
  auto restore = this->restore_state_();
  if (!restore.has_value())
    return;

  // Fan commands are absolute, so replaying restore is safe and applies ALWAYS_ON/OFF to the device.
  // Normalize a missing or stale restored speed before transmitting.
  const int speed_count = this->traits_.supported_speed_count();
  this->state = restore->state;
  this->speed = restore->speed == 0 ? speed_count : restore->speed;
  this->speed = clamp(this->speed, 1, speed_count);
  this->transmit_state_();
  this->publish_state();
}

void InspireFan::dump_config() { LOG_FAN("", "Inspire Fan", this); }

void InspireFan::control(const fan::FanCall &call) {
  if (call.get_state().has_value())
    this->state = *call.get_state();
  if (call.get_speed().has_value())
    this->speed = *call.get_speed();

  this->transmit_state_();
  this->publish_state();
}

void InspireFan::transmit_state_() {
  const uint8_t code = this->state ? command_for_speed(this->speed) : INSPIRE_REMOTE_OFF;
  this->parent_->transmit_code(code);
}

}  // namespace esphome::inspire_remote
