#include "daikin_cn_wired.h"
#include "daikin_cn_wired_climate.h"
#include "esphome/core/application.h"
#include "esphome/core/log.h"

namespace esphome::daikin_cn_wired {

ESPHOME_LOG_TAG(TAG, "daikin_cn_wired");

void DaikinCnWiredComponent::update_received_packet(const Packet &packet, uint32_t now) {
  this->last_received_packet_ = packet;
  this->last_received_frame_ = now == 0 ? 1 : now;
  this->last_mode_packet_ = packet;
  finalize_command(this->last_mode_packet_);
  if (this->climate_ != nullptr)
    this->climate_->update_from_packet(packet);
}

const Packet &DaikinCnWiredComponent::command_packet() const {
  return this->command_state_ == CommandState::COMMAND_STATE_IDLE ? this->last_mode_packet_ : this->pending_packet_;
}

bool DaikinCnWiredComponent::queue_command(const Packet &packet) {
  if (this->is_failed())
    return false;

  this->pending_packet_ = packet;
  if (this->command_state_ == CommandState::COMMAND_STATE_SENDING) {
    this->pending_updated_ = true;
    return true;
  }
  if (this->command_state_ == CommandState::COMMAND_STATE_WAIT_TO_SEND)
    return true;
  this->pending_updated_ = false;
  this->command_time_ = App.get_loop_component_start_time();
  this->command_state_ = CommandState::COMMAND_STATE_WAIT_FOR_FRAME;
  return true;
}

#ifdef USE_ESP32

#include "esphome/core/wake.h"
#include <driver/gpio.h>

static constexpr uint32_t RMT_RESOLUTION_HZ = 1000000;
static constexpr size_t RMT_MEMORY_SYMBOLS = 72;
static constexpr size_t MIN_FRAME_SYMBOLS = 64;
static constexpr uint32_t VALID_FRAME_TIMEOUT_MS = 5000;
static constexpr uint32_t COMMAND_WAIT_TIMEOUT_MS = 5000;
static constexpr uint32_t COMMAND_TX_TIMEOUT_MS = 1000;
static constexpr uint32_t POWER_COMMAND_DELAY_ID = 0;
static constexpr bool TX_HIGH = false;
static constexpr bool TX_LOW = true;

static const LogString *decode_error_name(FrameDecodeResult error) {
  switch (error) {
    case FrameDecodeResult::FRAME_DECODE_RESULT_WRONG_LENGTH:
      return LOG_STR("wrong frame length");
    case FrameDecodeResult::FRAME_DECODE_RESULT_BAD_START_POLARITY:
      return LOG_STR("bad start polarity");
    case FrameDecodeResult::FRAME_DECODE_RESULT_BAD_SYNC_DURATION:
      return LOG_STR("bad sync duration");
    case FrameDecodeResult::FRAME_DECODE_RESULT_BAD_START_DURATION:
      return LOG_STR("bad start duration");
    case FrameDecodeResult::FRAME_DECODE_RESULT_BAD_SPACE_DURATION:
      return LOG_STR("bad space duration");
    case FrameDecodeResult::FRAME_DECODE_RESULT_BAD_BIT_DURATION:
      return LOG_STR("bad bit duration");
    case FrameDecodeResult::FRAME_DECODE_RESULT_OK:
      return LOG_STR("no error");
  }
  return LOG_STR("unknown error");
}

bool DaikinCnWiredComponent::check_rmt_(esp_err_t error, const LogString *reason) {
  if (error == ESP_OK)
    return true;
  ESP_LOGE(TAG, "%s: %s", LOG_STR_ARG(reason), esp_err_to_name(error));
  this->mark_failed(reason);
  return false;
}

esp_err_t DaikinCnWiredComponent::arm_receiver_() {
  return rmt_receive(this->channel_, this->rx_symbols_.data(), sizeof(this->rx_symbols_), &this->receive_config_);
}

bool DaikinCnWiredComponent::rmt_callback_(rmt_channel_handle_t channel, const rmt_rx_done_event_data_t *event,
                                           void *arg) {
  auto *self = static_cast<DaikinCnWiredComponent *>(arg);
  if (event->num_symbols < MIN_FRAME_SYMBOLS) {
    self->receive_error_ = self->arm_receiver_();
    if (self->receive_error_ == ESP_OK)
      return false;
  } else {
    self->frame_length_ = event->num_symbols;
  }

  BaseType_t task_woken = pdFALSE;
  wake_loop_isrsafe(&task_woken);
  return task_woken == pdTRUE;
}

bool DaikinCnWiredComponent::rmt_tx_callback_(rmt_channel_handle_t channel, const rmt_tx_done_event_data_t *event,
                                              void *arg) {
  auto *self = static_cast<DaikinCnWiredComponent *>(arg);
  self->tx_done_ = true;
  BaseType_t task_woken = pdFALSE;
  wake_loop_isrsafe(&task_woken);
  return task_woken == pdTRUE;
}

void DaikinCnWiredComponent::setup() {
  this->pin_->setup();
  this->tx_pin_->setup();

  rmt_rx_channel_config_t channel{};
  channel.clk_src = RMT_CLK_SRC_DEFAULT;
  channel.resolution_hz = RMT_RESOLUTION_HZ;
  channel.mem_block_symbols = RMT_MEMORY_SYMBOLS;
  channel.gpio_num = gpio_num_t(this->pin_->get_pin());
  channel.flags.invert_in = this->pin_->is_inverted();
  if (!this->check_rmt_(rmt_new_rx_channel(&channel, &this->channel_), LOG_STR("RMT RX channel creation failed")))
    return;

  if (this->pin_->get_flags() & gpio::FLAG_PULLUP) {
    gpio_pullup_en(gpio_num_t(this->pin_->get_pin()));
  } else {
    gpio_pullup_dis(gpio_num_t(this->pin_->get_pin()));
  }

  rmt_tx_channel_config_t tx_channel{};
  tx_channel.clk_src = RMT_CLK_SRC_DEFAULT;
  tx_channel.resolution_hz = RMT_RESOLUTION_HZ;
  tx_channel.gpio_num = gpio_num_t(this->tx_pin_->get_pin());
  tx_channel.mem_block_symbols = RMT_MEMORY_SYMBOLS;
  tx_channel.trans_queue_depth = 1;
  // The inverted RMT idle level keeps the physical TX line high between packets.
  tx_channel.flags.invert_out = this->tx_pin_->is_inverted() ^ TX_LOW;
  if (!this->check_rmt_(rmt_new_tx_channel(&tx_channel, &this->tx_channel_), LOG_STR("RMT TX channel creation failed")))
    return;

  rmt_copy_encoder_config_t encoder_config{};
  if (!this->check_rmt_(rmt_new_copy_encoder(&encoder_config, &this->tx_encoder_),
                        LOG_STR("RMT TX encoder creation failed")))
    return;

  rmt_rx_event_callbacks_t callbacks{};
  callbacks.on_recv_done = rmt_callback_;
  if (!this->check_rmt_(rmt_rx_register_event_callbacks(this->channel_, &callbacks, this),
                        LOG_STR("RMT RX callback registration failed")))
    return;
  rmt_tx_event_callbacks_t tx_callbacks{};
  tx_callbacks.on_trans_done = rmt_tx_callback_;
  if (!this->check_rmt_(rmt_tx_register_event_callbacks(this->tx_channel_, &tx_callbacks, this),
                        LOG_STR("RMT TX callback registration failed")))
    return;
  if (!this->check_rmt_(rmt_enable(this->channel_), LOG_STR("RMT RX enable failed")))
    return;
  if (!this->check_rmt_(rmt_enable(this->tx_channel_), LOG_STR("RMT TX enable failed")))
    return;

  this->receive_config_.signal_range_min_ns = 1000;
  this->receive_config_.signal_range_max_ns = 2800000;
  this->transmit_config_.flags.eot_level = TX_HIGH;
  if (!this->check_rmt_(this->arm_receiver_(), LOG_STR("RMT receive failed")))
    return;
  this->last_valid_frame_ = millis();
}

void DaikinCnWiredComponent::process_frame_(size_t symbol_count, uint32_t now) {
  if (symbol_count != FRAME_SYMBOL_COUNT) {
    if (this->error_log_.allow(now)) {
      ESP_LOGW(TAG, "Rejected CN_WIRED frame: wrong frame length (%u symbols)", symbol_count);
    }
    return;
  }

  for (size_t i = 0; i < FRAME_SYMBOL_COUNT; i++) {
    const auto &symbol = this->rx_symbols_[i];
    this->pulses_[i * 2] = symbol.level0 ? symbol.duration0 : -int32_t(symbol.duration0);
    this->pulses_[i * 2 + 1] = symbol.level1 ? symbol.duration1 : -int32_t(symbol.duration1);
  }

  Packet packet{};
  const FrameDecodeResult result = decode_frame(this->pulses_, packet);
  if (result != FrameDecodeResult::FRAME_DECODE_RESULT_OK) {
    if (this->error_log_.allow(now)) {
      ESP_LOGW(TAG, "Rejected CN_WIRED frame: %s", LOG_STR_ARG(decode_error_name(result)));
    }
    return;
  }

  ESP_LOGV(TAG, "Packet: %02X %02X %02X %02X %02X %02X %02X %02X", packet[0], packet[1], packet[2], packet[3],
           packet[4], packet[5], packet[6], packet[7]);
  if (!checksum_is_valid(packet)) {
    if (this->error_log_.allow(now)) {
      ESP_LOGW(TAG, "Rejected CN_WIRED packet: checksum %02X, expected %02X", packet[7], packet_checksum(packet));
    }
    return;
  }

  this->last_valid_frame_ = now;
  this->status_clear_warning();
  if (is_mode_changed(packet)) {
    this->update_received_packet(packet, now);
  } else if (is_sensor_report(packet) && this->climate_ != nullptr) {
    this->climate_->update_room_temperature(packet[CNW_TEMP_OFFSET]);
  }

  if (this->command_state_ == CommandState::COMMAND_STATE_IDLE) {
    this->pending_packet_ = this->last_mode_packet_;
    this->command_state_ = CommandState::COMMAND_STATE_WAIT_FOR_FRAME;
  }
  if (this->command_state_ == CommandState::COMMAND_STATE_WAIT_FOR_FRAME) {
    this->command_state_ = CommandState::COMMAND_STATE_WAIT_TO_SEND;
    this->set_timeout(POWER_COMMAND_DELAY_ID, 20, [this]() { this->send_command_(); });
  }
}

void DaikinCnWiredComponent::send_command_() {
  if (this->command_state_ != CommandState::COMMAND_STATE_WAIT_TO_SEND)
    return;

  this->sent_packet_ = this->pending_packet_;
  this->pending_updated_ = false;
  const Packet &command = this->sent_packet_;
  ESP_LOGV(TAG, "TX packet: %02X %02X %02X %02X %02X %02X %02X %02X", command[0], command[1], command[2], command[3],
           command[4], command[5], command[6], command[7]);

  size_t position = 0;
  this->tx_symbols_[position].duration0 = 1600;
  this->tx_symbols_[position].level0 = TX_LOW;
  this->tx_symbols_[position].duration1 = 1000;
  this->tx_symbols_[position++].level1 = TX_LOW;

  auto add_symbol = [this, &position](uint16_t mark) {
    this->tx_symbols_[position].duration0 = mark;
    this->tx_symbols_[position].level0 = TX_HIGH;
    this->tx_symbols_[position].duration1 = 300;
    this->tx_symbols_[position++].level1 = TX_LOW;
  };
  add_symbol(1000);
  for (const uint8_t byte : command) {
    for (uint8_t bit = 0; bit < 8; bit++)
      add_symbol(byte & (1U << bit) ? 1000 : 400);
  }
  this->tx_symbols_[position].duration0 = 16000;
  this->tx_symbols_[position].level0 = TX_HIGH;
  this->tx_symbols_[position].duration1 = 2000;
  this->tx_symbols_[position].level1 = TX_LOW;

  this->tx_done_ = false;
  const esp_err_t error = rmt_transmit(this->tx_channel_, this->tx_encoder_, this->tx_symbols_.data(),
                                       sizeof(this->tx_symbols_), &this->transmit_config_);
  if (error != ESP_OK) {
    this->status_set_warning(LOG_STR("RMT transmit failed"));
    ESP_LOGW(TAG, "RMT transmit failed: %s", esp_err_to_name(error));
    this->retry_command_();
    return;
  }
  this->command_time_ = App.get_loop_component_start_time();
  this->command_state_ = CommandState::COMMAND_STATE_SENDING;
}

void DaikinCnWiredComponent::update_command_(uint32_t now) {
  switch (this->command_state_) {
    case CommandState::COMMAND_STATE_IDLE:
    case CommandState::COMMAND_STATE_WAIT_TO_SEND:
      return;
    case CommandState::COMMAND_STATE_WAIT_FOR_FRAME:
      if (now - this->command_time_ > COMMAND_WAIT_TIMEOUT_MS) {
        ESP_LOGW(TAG, "Power command timed out waiting for an AC packet");
        this->retry_command_();
      }
      return;
    case CommandState::COMMAND_STATE_SENDING:
      break;
  }

  if (!this->tx_done_) {
    if (now - this->command_time_ > COMMAND_TX_TIMEOUT_MS) {
      this->status_set_warning(LOG_STR("RMT transmit timeout"));
      ESP_LOGW(TAG, "RMT transmit completion was not reported");
      this->reset_transmitter_();
      this->retry_command_();
    }
    return;
  }
  this->tx_done_ = false;
  this->last_mode_packet_ = this->sent_packet_;
  if (this->pending_updated_) {
    this->pending_updated_ = false;
    this->command_time_ = now;
    this->command_state_ = CommandState::COMMAND_STATE_WAIT_FOR_FRAME;
  } else {
    this->command_state_ = CommandState::COMMAND_STATE_IDLE;
  }
  ESP_LOGD(TAG, "Power %s command sent",
           power_is_on(this->sent_packet_) ? LOG_STR_LITERAL("on") : LOG_STR_LITERAL("off"));
}

void DaikinCnWiredComponent::retry_command_() {
  this->cancel_timeout(POWER_COMMAND_DELAY_ID);
  this->command_time_ = App.get_loop_component_start_time();
  this->command_state_ = CommandState::COMMAND_STATE_WAIT_FOR_FRAME;
}

void DaikinCnWiredComponent::reset_transmitter_() {
  this->tx_done_ = false;
  const esp_err_t disable_error = rmt_disable(this->tx_channel_);
  if (disable_error != ESP_OK) {
    ESP_LOGW(TAG, "RMT TX disable failed: %s", esp_err_to_name(disable_error));
  }
  const esp_err_t enable_error = rmt_enable(this->tx_channel_);
  if (enable_error != ESP_OK) {
    ESP_LOGW(TAG, "RMT TX enable failed: %s", esp_err_to_name(enable_error));
  }
}

void DaikinCnWiredComponent::update_status_(uint32_t now) {
  if (!this->status_check_.allow(now) || now - this->last_valid_frame_ <= VALID_FRAME_TIMEOUT_MS)
    return;
  this->status_set_warning(LOG_STR("No valid CN_WIRED frames"));
  this->last_received_frame_ = 0;
  if (this->command_state_ != CommandState::COMMAND_STATE_SENDING)
    this->retry_command_();
}

void DaikinCnWiredComponent::loop() {
  const uint32_t now = App.get_loop_component_start_time();
  bool rearm = false;
  if (this->receive_error_ != ESP_OK) {
    const esp_err_t error = this->receive_error_;
    this->receive_error_ = ESP_OK;
    rearm = true;
    this->status_set_warning(LOG_STR("RMT receive failed"));
    if (this->error_log_.allow(now)) {
      ESP_LOGW(TAG, "RMT receive failed: %s", esp_err_to_name(error));
    }
  }

  if (this->frame_length_ != 0) {
    const size_t symbol_count = this->frame_length_;
    this->frame_length_ = 0;
    this->process_frame_(symbol_count, now);
    rearm = true;
  }
  if (rearm) {
    const esp_err_t error = this->arm_receiver_();
    if (error != ESP_OK) {
      this->receive_error_ = error;
      this->status_set_warning(LOG_STR("RMT receive failed"));
      if (this->error_log_.allow(now)) {
        ESP_LOGW(TAG, "RMT receive failed: %s", esp_err_to_name(error));
      }
    }
  }

  this->update_command_(now);
  this->update_status_(now);
}

void DaikinCnWiredComponent::dump_config() {
  ESP_LOGCONFIG(TAG, "Daikin CN_WIRED:");
  LOG_PIN("  RX Pin: ", this->pin_);
  LOG_PIN("  TX Pin: ", this->tx_pin_);
}

#else
void DaikinCnWiredComponent::setup() {}
void DaikinCnWiredComponent::loop() {}
void DaikinCnWiredComponent::dump_config() {}
#endif  // USE_ESP32

}  // namespace esphome::daikin_cn_wired
