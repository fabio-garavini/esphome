#pragma once

#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "esphome/components/remote_base/remote_base.h"
#ifdef USE_LIGHT
#include "esphome/components/light/light_state.h"
#endif
#ifdef USE_FAN
#include "esphome/components/fan/fan.h"
#endif

namespace esphome::inspire_remote {

// Commands are sent as 12-bit frames with this fixed value in the upper nibble.
static constexpr uint8_t INSPIRE_REMOTE_FIXED = 0xC;
static constexpr uint8_t INSPIRE_REMOTE_HEADER1 = 0x00;
static constexpr uint8_t INSPIRE_REMOTE_HEADER2 = 0x7F;
static constexpr uint8_t INSPIRE_REMOTE_HIGH = 0x01;
static constexpr uint8_t INSPIRE_REMOTE_MEDIUM = 0x04;
static constexpr uint8_t INSPIRE_REMOTE_LOW = 0x43;
static constexpr uint8_t INSPIRE_REMOTE_OFF = 0x10;
static constexpr uint8_t INSPIRE_REMOTE_LIGHT = 0x08;
static constexpr uint8_t INSPIRE_REMOTE_2H = 0x20;
static constexpr uint8_t INSPIRE_REMOTE_4H = 0x46;
static constexpr uint8_t INSPIRE_REMOTE_8H = 0x02;

static constexpr uint8_t INSPIRE_REMOTE_SPEED_COMMANDS[] PROGMEM = {
    INSPIRE_REMOTE_LOW,
    INSPIRE_REMOTE_MEDIUM,
    INSPIRE_REMOTE_HIGH,
};

uint8_t command_for_speed(uint8_t speed);
uint8_t speed_for_command(uint8_t code);

// IR timings in microseconds.
static constexpr uint32_t INSPIRE_REMOTE_ONE_MARK = 1340;
static constexpr uint32_t INSPIRE_REMOTE_ZERO_MARK = 460;
static constexpr uint32_t INSPIRE_REMOTE_ONE_SPACE = 400;
static constexpr uint32_t INSPIRE_REMOTE_ZERO_SPACE = 1200;
static constexpr uint32_t INSPIRE_REMOTE_MESSAGE_SPACE = 7000;
static constexpr uint32_t INSPIRE_REMOTE_END_SPACE = 100000;

static constexpr uint32_t INSPIRE_REMOTE_IR_FREQUENCY = 38000;
static constexpr uint8_t INSPIRE_REMOTE_FRAME_SIZE = 12;
// The physical fan and light expect every command to be repeated this many times.
static constexpr uint8_t INSPIRE_REMOTE_REPEATS = 8;
// Ignore our own transmission if the IR receiver reports it back.
static constexpr uint32_t INSPIRE_REMOTE_SELF_ECHO_DELAY = 500;

class InspireRemote final : public Component,
                            public remote_base::RemoteReceiverListener,
                            public remote_base::RemoteTransmittable {
 public:
  void dump_config() override;
  void transmit_code(uint8_t code);

#ifdef USE_LIGHT
  void set_light(light::LightState *light) { this->light_ = light; }
  void set_restored_light_state(bool state);
  void write_light_state(bool state);
#endif
#ifdef USE_FAN
  void set_fan(fan::Fan *fan) { this->fan_ = fan; }
#endif

 protected:
  bool on_receive(remote_base::RemoteReceiveData data) override;
  bool parse_code_(uint8_t code);
#ifdef USE_LIGHT
  void toggle_light_state_();
#endif
#ifdef USE_FAN
  void update_fan_(bool state, uint8_t speed = 0);
#endif

#ifdef USE_LIGHT
  light::LightState *light_{nullptr};
#endif
#ifdef USE_FAN
  fan::Fan *fan_{nullptr};
#endif
  uint32_t last_sent_time_{0};
  uint16_t recently_sent_commands_{0};
#ifdef USE_LIGHT
  bool assumed_light_state_{false};
#endif
};

}  // namespace esphome::inspire_remote
