#include "isotp_sensor.h"

#include <cmath>
#include <cstdio>

#include "esphome/core/log.h"

namespace esphome::isotp {

static const char *const TAG = "isotp.sensor";

namespace {

/// "62 01 01 EF FB E7 ED 69 ..." for the log, capped at max_bytes.
void format_bytes(char *buffer, size_t buffer_len, const std::vector<uint8_t> &data, size_t max_bytes) {
  size_t used = 0;
  const size_t count = data.size() < max_bytes ? data.size() : max_bytes;
  for (size_t i = 0; i < count && used + 4 <= buffer_len; i++) {
    const int written = snprintf(buffer + used, buffer_len - used, i == 0 ? "%02X" : " %02X",
                                 static_cast<unsigned>(data[i]));
    if (written <= 0) {
      break;
    }
    used += static_cast<size_t>(written);
  }
  if (count < data.size() && used + 4 <= buffer_len) {
    snprintf(buffer + used, buffer_len - used, " ...");
  }
}

/// "bytes 16..17 x 0.1000" for the log.
void format_field(char *buffer, size_t buffer_len, const isotp_tp::Field &field) {
  snprintf(buffer, buffer_len, "bytes %u..%u, scale %.4f, offset %.4f, %s", static_cast<unsigned>(field.start_byte),
           static_cast<unsigned>(field.start_byte + field.byte_count - 1), field.scale, field.offset,
           field.is_signed ? "signed" : "unsigned");
}

}  // namespace

void IsoTpSensor::setup() {
  if (this->parent_ == nullptr) {
    ESP_LOGE(TAG, "'%s': no isotp component", LOG_STR_ARG(this->get_log_name()));
    this->mark_failed();
    return;
  }
  if (this->request_.empty() || this->request_[0] != isotp_tp::kAllowedService) {
    // Should be impossible: the Python schema rejects anything but 0x22.
    ESP_LOGE(TAG, "'%s': request is not a UDS 0x22 read, refusing to run", LOG_STR_ARG(this->get_log_name()));
    this->mark_failed();
    return;
  }
}

void IsoTpSensor::dump_config() {
  char hex[64] = {0};
  char field[80] = {0};
  format_bytes(hex, sizeof(hex), this->request_, 8);
  ESP_LOGCONFIG(TAG, "ISO-TP sensor '%s':", LOG_STR_ARG(this->get_log_name()));
  ESP_LOGCONFIG(TAG, "  Request 0x%03X -> response 0x%03X: [%s]", this->tx_id_, this->rx_id_, hex);
  format_field(field, sizeof(field), this->spec_.primary);
  ESP_LOGCONFIG(TAG, "  Payload %s", field);
  if (this->spec_.has_second) {
    format_field(field, sizeof(field), this->spec_.second);
    ESP_LOGCONFIG(TAG, "  Multiplied by payload %s", field);
  }
  if (this->spec_.has_min && this->spec_.has_max) {
    ESP_LOGCONFIG(TAG, "  Accepted range: %.2f .. %.2f", this->spec_.min_value, this->spec_.max_value);
  } else if (this->spec_.has_min) {
    ESP_LOGCONFIG(TAG, "  Accepted range: >= %.2f", this->spec_.min_value);
  } else if (this->spec_.has_max) {
    ESP_LOGCONFIG(TAG, "  Accepted range: <= %.2f", this->spec_.max_value);
  }
}

void IsoTpSensor::update() {
  if (this->parent_ == nullptr) {
    this->publish_state(NAN);
    return;
  }
  std::vector<uint8_t> response;
  // The answer may be reused from the component's cache if it is younger than
  // this sensor's own update interval: every sensor in a group then publishes
  // the same exchange instead of asking the ECU once each.
  if (!this->parent_->request_read(this->tx_id_, this->rx_id_, this->request_, response, this->timeout_ms_,
                                   this->get_update_interval())) {
    // One warning per cycle is enough: the sensor that actually waited for the
    // timeout reports at WARN, the rest of the group (which read the same
    // failure from the cache) at DEBUG.
    const bool shared_failure = this->parent_->last_answer_cached();
    if (shared_failure) {
      ESP_LOGD(TAG, "'%s': no valid answer (%s) - publishing unknown", LOG_STR_ARG(this->get_log_name()),
               this->parent_->last_error().c_str());
    } else {
      ESP_LOGW(TAG, "'%s': no valid answer (%s) - publishing unknown", LOG_STR_ARG(this->get_log_name()),
               this->parent_->last_error().c_str());
    }
    this->publish_state(NAN);
    return;
  }

  float value = 0.0f;
  const isotp_tp::Extract result = isotp_tp::extract_value(response, this->spec_, &value);
  if (result != isotp_tp::Extract::OK) {
    // Do not invent a plausible number: a wrong byte offset almost always shows
    // up as a value outside the accepted range, and publishing it as a real
    // state would hide that. Log the payload so the offset can be checked in
    // one look.
    char hex[80] = {0};
    format_bytes(hex, sizeof(hex), response, 16);
    ESP_LOGW(TAG, "'%s': %s - publishing unknown (payload: %s)", LOG_STR_ARG(this->get_log_name()),
             isotp_tp::extract_name(result), hex);
    this->publish_state(NAN);
    return;
  }

  ESP_LOGD(TAG, "'%s': bytes %u..%u -> %.3f", LOG_STR_ARG(this->get_log_name()),
           static_cast<unsigned>(this->spec_.primary.start_byte),
           static_cast<unsigned>(this->spec_.primary.start_byte + this->spec_.primary.byte_count - 1), value);
  this->publish_state(value);
}

}  // namespace esphome::isotp
