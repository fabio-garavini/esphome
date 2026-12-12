#include "inspire_light.h"

namespace esphome::inspire_remote {

light::LightTraits InspireLight::get_traits() {
  auto traits = light::LightTraits();
  traits.set_supported_color_modes({light::ColorMode::ON_OFF});
  return traits;
}

void InspireLight::setup_state(light::LightState *state) { this->parent_->set_light(state); }

void InspireLight::update_state(light::LightState *state) {
  // Restore modes and initial_state only seed the assumed physical state. Replaying them could toggle
  // an already-correct light, so startup never transmits. A later on_boot command still transmits when
  // it requests a different state before the first write.
  if (this->initial_update_seen_)
    return;
  this->initial_update_seen_ = true;

  bool state_value;
  state->current_values_as_binary(&state_value);
  this->parent_->set_restored_light_state(state_value);
}

void InspireLight::write_state(light::LightState *state) {
  bool state_value;
  state->current_values_as_binary(&state_value);
  this->parent_->write_light_state(state_value);
}

}  // namespace esphome::inspire_remote
