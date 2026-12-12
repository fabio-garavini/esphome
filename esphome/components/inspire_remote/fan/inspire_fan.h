#pragma once

#include "../inspire_remote.h"
#include "esphome/components/fan/fan.h"
#include "esphome/core/component.h"

namespace esphome::inspire_remote {

class InspireFan final : public fan::Fan, public Component, public Parented<InspireRemote> {
 public:
  void setup() override;
  void dump_config() override;
  fan::FanTraits get_traits() override { return this->traits_; }

 protected:
  void control(const fan::FanCall &call) override;
  void transmit_state_();

  fan::FanTraits traits_{false, true, false, sizeof(INSPIRE_REMOTE_SPEED_COMMANDS)};
};

}  // namespace esphome::inspire_remote
