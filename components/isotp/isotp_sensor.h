#pragma once

// A sensor fed by one UDS 0x22 ReadDataByIdentifier request over ISO-TP.
//
// The sensor owns the request (CAN ids, request bytes) and how to turn the
// response payload into a number (see isotp_extract.h). Several sensors may
// share a request: the component answers from a cache that is as old as the
// asking sensor's own update interval, so a group of fifteen fields still costs
// one exchange per cycle instead of fifteen.
//
// If the exchange fails, or the extracted value falls outside the configured
// min/max, the entity is published as unknown (NAN) - a missing answer must
// never look like a real 0.

#include <vector>

#include "esphome/components/sensor/sensor.h"
#include "esphome/core/component.h"
#include "isotp_component.h"
#include "isotp_extract.h"

namespace esphome::isotp {

class IsoTpSensor : public sensor::Sensor, public PollingComponent {
 public:
  void set_parent(IsoTpComponent *parent) { this->parent_ = parent; }
  void set_can_ids(uint32_t tx_id, uint32_t rx_id) {
    this->tx_id_ = tx_id;
    this->rx_id_ = rx_id;
  }
  void set_request(const std::vector<uint8_t> &request) { this->request_ = request; }
  void set_extraction(uint8_t start_byte, uint8_t byte_count, float scale, float offset, bool is_signed) {
    this->spec_.primary.start_byte = start_byte;
    this->spec_.primary.byte_count = byte_count;
    this->spec_.primary.scale = scale;
    this->spec_.primary.offset = offset;
    this->spec_.primary.is_signed = is_signed;
  }
  /// Optional second field, multiplied with the first (volts * kiloamperes =
  /// kilowatts, for instance).
  void set_times(uint8_t start_byte, uint8_t byte_count, float scale, float offset, bool is_signed) {
    this->spec_.second.start_byte = start_byte;
    this->spec_.second.byte_count = byte_count;
    this->spec_.second.scale = scale;
    this->spec_.second.offset = offset;
    this->spec_.second.is_signed = is_signed;
    this->spec_.has_second = true;
  }
  void set_min_value(float value) {
    this->spec_.min_value = value;
    this->spec_.has_min = true;
  }
  void set_max_value(float value) {
    this->spec_.max_value = value;
    this->spec_.has_max = true;
  }
  void set_timeout_ms(uint32_t timeout_ms) { this->timeout_ms_ = timeout_ms; }

  void setup() override;
  void update() override;
  void dump_config() override;

 protected:
  IsoTpComponent *parent_{nullptr};
  uint32_t tx_id_{0x7E4};
  uint32_t rx_id_{0x7EC};
  std::vector<uint8_t> request_{};
  isotp_tp::Extraction spec_{};
  uint32_t timeout_ms_{500};
};

}  // namespace esphome::isotp
