#pragma once

// A sensor fed by one UDS 0x22 ReadDataByIdentifier request over ISO-TP.
//
// The sensor owns the request (CAN ids, request bytes) and how to turn the
// response payload into a number (1-based start byte, byte count, scale,
// offset, sign). If the exchange fails, or the extracted value falls outside
// the configured min/max, the entity is published as unknown (NAN) - a
// missing answer must never look like a real 0.

#include <vector>

#include "esphome/components/sensor/sensor.h"
#include "esphome/core/component.h"
#include "isotp_component.h"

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
    this->start_byte_ = start_byte;
    this->byte_count_ = byte_count;
    this->scale_ = scale;
    this->offset_ = offset;
    this->signed_ = is_signed;
  }
  void set_min_value(float value) {
    this->min_value_ = value;
    this->has_min_ = true;
  }
  void set_max_value(float value) {
    this->max_value_ = value;
    this->has_max_ = true;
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
  uint8_t start_byte_{1};
  uint8_t byte_count_{1};
  float scale_{1.0f};
  float offset_{0.0f};
  bool signed_{false};
  bool has_min_{false};
  bool has_max_{false};
  float min_value_{0.0f};
  float max_value_{0.0f};
  uint32_t timeout_ms_{500};
};

}  // namespace esphome::isotp
