#pragma once

#include "protocol.h"
#include "esphome/core/component.h"
#include "esphome/core/gpio_pin.h"
#include "esphome/core/helpers.h"

#ifdef USE_ESP32
#include <driver/rmt_rx.h>
#include <driver/rmt_tx.h>
#endif

namespace esphome::daikin_cn_wired {

class DaikinCnWiredClimate;

class DaikinCnWiredComponent final : public Component {
 public:
  DaikinCnWiredComponent(InternalGPIOPin *rx_pin, InternalGPIOPin *tx_pin) : pin_(rx_pin), tx_pin_(tx_pin) {
    finalize_command(this->last_mode_packet_);
  }

  void setup() override;
  void loop() override;
  void dump_config() override;

  void set_climate(DaikinCnWiredClimate *climate) { this->climate_ = climate; }
  void update_received_packet(const Packet &packet, uint32_t now);
  void set_command_packet(const Packet &packet) { this->last_mode_packet_ = packet; }
  bool has_mode_packet() const { return this->last_received_frame_ != 0; }
  const Packet &received_packet() const { return this->last_received_packet_; }
  const Packet &command_packet() const;
  bool queue_command(const Packet &packet);

 protected:
  enum class CommandState : uint8_t {
    COMMAND_STATE_IDLE,
    COMMAND_STATE_WAIT_FOR_FRAME,
    COMMAND_STATE_WAIT_TO_SEND,
    COMMAND_STATE_SENDING,
  };

  InternalGPIOPin *pin_;
  InternalGPIOPin *tx_pin_;
  DaikinCnWiredClimate *climate_{nullptr};
  Packet last_received_packet_{};
  Packet last_mode_packet_{encode_bcd(24), 0x04, 0x50, CNW_AUTO | CNW_MODE_POWEROFF, CNW_FAN_AUTO, 0x80, 0x10, 0x00};
  Packet pending_packet_{};
  Packet sent_packet_{};
  uint32_t last_valid_frame_{0};
  uint32_t last_received_frame_{0};
  uint32_t command_time_{0};
  CommandState command_state_{CommandState::COMMAND_STATE_IDLE};
  bool pending_updated_{false};

#ifdef USE_ESP32
  static bool IRAM_ATTR rmt_callback_(rmt_channel_handle_t channel, const rmt_rx_done_event_data_t *event, void *arg);
  static bool IRAM_ATTR rmt_tx_callback_(rmt_channel_handle_t channel, const rmt_tx_done_event_data_t *event,
                                         void *arg);
  esp_err_t IRAM_ATTR arm_receiver_();
  bool check_rmt_(esp_err_t error, const LogString *reason);
  void process_frame_(size_t symbol_count, uint32_t now);
  void send_command_();
  void update_command_(uint32_t now);
  void update_status_(uint32_t now);
  void retry_command_();
  void reset_transmitter_();

  std::array<rmt_symbol_word_t, 70> rx_symbols_{};
  std::array<int32_t, FRAME_PULSE_COUNT> pulses_{};
  std::array<rmt_symbol_word_t, COMMAND_SYMBOL_COUNT> tx_symbols_{};
  rmt_channel_handle_t channel_{nullptr};
  rmt_channel_handle_t tx_channel_{nullptr};
  rmt_encoder_handle_t tx_encoder_{nullptr};
  rmt_receive_config_t receive_config_{};
  rmt_transmit_config_t transmit_config_{};
  RateLimiter<1000> status_check_;
  RateLimiter<10000> error_log_;
  volatile size_t frame_length_{0};
  volatile esp_err_t receive_error_{ESP_OK};
  volatile bool tx_done_{false};
#endif
};

}  // namespace esphome::daikin_cn_wired
