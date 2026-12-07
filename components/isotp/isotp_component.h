#pragma once

// ESPHome glue around the ISO-TP transport in isotp_protocol.h.
//
// The component is a plain Component (not a polling one): sensor platforms ask
// it for a value with request_read(). It owns one exchange at a time, which is
// all this dongle needs - one BMS request every few seconds.

#include <string>
#include <vector>

#include "esphome/components/canbus/canbus.h"
#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "isotp_protocol.h"

namespace esphome::isotp {

class IsoTpComponent : public Component, public isotp_tp::Sender {
 public:
  void set_canbus(canbus::Canbus *can_bus) { this->can_bus_ = can_bus; }
  void set_padding(uint8_t padding) { this->config_.pad_byte = padding; }
  void set_block_size(uint8_t block_size) { this->config_.block_size = block_size; }
  void set_st_min(uint8_t st_min) { this->config_.st_min = st_min; }
  void set_first_frame_timeout(uint32_t timeout_ms) { this->config_.first_frame_timeout_ms = timeout_ms; }
  void set_consecutive_frame_timeout(uint32_t timeout_ms) {
    this->config_.consecutive_frame_timeout_ms = timeout_ms;
  }
  void set_max_response_len(size_t len) { this->config_.max_response_len = len; }

  void setup() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  // isotp_tp::Sender
  bool send_frame(uint32_t can_id, const uint8_t *data, uint8_t len) override;

  /// Runs one ISO-TP exchange: sends `request` as a single frame, waits for the
  /// response (single or multi frame) and returns it in `out`. Blocks for at
  /// most `timeout_ms`, pumping the CAN driver while it waits, and returns
  /// false on any error - the caller must then publish "unknown", never 0.
  bool request_read(uint32_t tx_id, uint32_t rx_id, const std::vector<uint8_t> &request,
                    std::vector<uint8_t> &out, uint32_t timeout_ms);

  isotp_tp::Status last_status() const { return this->link_.status(); }
  std::string last_error() const { return isotp_tp::status_name(this->link_.status()); }

 protected:
  static void log_callback_(void *context, int level, const char *message);

  canbus::Canbus *can_bus_{nullptr};
  // config_ must outlive link_, which keeps a reference to it.
  isotp_tp::Config config_{};
  isotp_tp::Link link_{this, config_};
};

}  // namespace esphome::isotp
