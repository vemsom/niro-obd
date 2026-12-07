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
#include "isotp_cache.h"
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

  /// Returns the answer to `request`, reusing a cached answer when one exists
  /// for the same (tx id, rx id, request) and is younger than `max_age_ms`.
  /// Sensors pass their own update interval, so a group of fields read from the
  /// same data identifier costs one exchange per cycle, not one per field.
  /// Blocks for at most `timeout_ms` on a cache miss, pumping the CAN driver
  /// while it waits. Returns false on any error - the caller must then publish
  /// "unknown", never 0.
  bool request_read(uint32_t tx_id, uint32_t rx_id, const std::vector<uint8_t> &request,
                    std::vector<uint8_t> &out, uint32_t timeout_ms, uint32_t max_age_ms = 0);

  isotp_tp::Status last_status() const { return this->link_.status(); }
  std::string last_error() const { return isotp_tp::status_name(this->link_.status()); }
  /// True if the last request_read() was answered from the cache instead of by
  /// the ECU. Used to keep the log quiet: a failing group would otherwise print
  /// one warning per sensor instead of one per cycle.
  bool last_answer_cached() const { return this->last_cached_; }

 protected:
  static void log_callback_(void *context, int level, const char *message);

  bool exchange_(uint32_t tx_id, uint32_t rx_id, const std::vector<uint8_t> &request, std::vector<uint8_t> &out,
                 uint32_t timeout_ms);

  canbus::Canbus *can_bus_{nullptr};
  // config_ must outlive link_, which keeps a reference to it.
  isotp_tp::Config config_{};
  isotp_tp::Link link_{this, config_};
  bool last_cached_{false};
  /// Answers are shared by every sensor reading the same request; see
  /// isotp_cache.h for why and tests/host/run_cache_tests.sh for the proof.
  isotp_tp::ResponseCache cache_{4};
};

}  // namespace esphome::isotp
