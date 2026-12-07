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
  format_bytes(hex, sizeof(hex), this->request_, 8);
  ESP_LOGCONFIG(TAG, "ISO-TP sensor '%s':", LOG_STR_ARG(this->get_log_name()));
  ESP_LOGCONFIG(TAG, "  Request 0x%03X -> response 0x%03X: [%s]", this->tx_id_, this->rx_id_, hex);
  ESP_LOGCONFIG(TAG, "  Payload bytes %u..%u, scale %.4f, offset %.4f, %s", static_cast<unsigned>(this->start_byte_),
                static_cast<unsigned>(this->start_byte_ + this->byte_count_ - 1), this->scale_, this->offset_,
                this->signed_ ? "signed" : "unsigned");
  if (this->has_min_ && this->has_max_) {
    ESP_LOGCONFIG(TAG, "  Accepted range: %.1f .. %.1f", this->min_value_, this->max_value_);
  } else if (this->has_min_) {
    ESP_LOGCONFIG(TAG, "  Accepted range: >= %.1f", this->min_value_);
  } else if (this->has_max_) {
    ESP_LOGCONFIG(TAG, "  Accepted range: <= %.1f", this->max_value_);
  }
}

void IsoTpSensor::update() {
  if (this->parent_ == nullptr) {
    this->publish_state(NAN);
    return;
  }
  std::vector<uint8_t> response;
  if (!this->parent_->request_read(this->tx_id_, this->rx_id_, this->request_, response, this->timeout_ms_)) {
    ESP_LOGW(TAG, "'%s': no valid answer (%s) - publishing unknown", LOG_STR_ARG(this->get_log_name()),
             this->parent_->last_error().c_str());
    this->publish_state(NAN);
    return;
  }

  const size_t first = static_cast<size_t>(this->start_byte_) - 1;
  const size_t needed = first + this->byte_count_;
  if (this->start_byte_ == 0 || response.size() < needed) {
    ESP_LOGW(TAG, "'%s': answer has %u bytes, byte %u+%u does not fit - publishing unknown", LOG_STR_ARG(this->get_log_name()),
             static_cast<unsigned>(response.size()), static_cast<unsigned>(this->start_byte_),
             static_cast<unsigned>(this->byte_count_));
    this->publish_state(NAN);
    return;
  }

  int64_t raw = 0;
  for (uint8_t i = 0; i < this->byte_count_; i++) {
    raw = (raw << 8) | response[first + i];
  }
  if (this->signed_) {
    const int bits = 8 * this->byte_count_;
    if (bits < 64 && (raw & (int64_t{1} << (bits - 1))) != 0) {
      raw -= (int64_t{1} << bits);
    }
  }

  const float value = static_cast<float>(raw) * this->scale_ + this->offset_;
  const bool below = this->has_min_ && value < this->min_value_;
  const bool above = this->has_max_ && value > this->max_value_;
  if (!std::isfinite(value) || below || above) {
    // Do not invent a plausible number: an out-of-range value almost always
    // means the wrong byte offset, and publishing it as a real state would
    // hide that. Log the payload so the offset can be checked in one look.
    char hex[80] = {0};
    format_bytes(hex, sizeof(hex), response, 16);
    ESP_LOGW(TAG, "'%s': raw %lld -> %.3f is outside the accepted range - publishing unknown (payload: %s)",
             LOG_STR_ARG(this->get_log_name()), static_cast<long long>(raw), value, hex);
    this->publish_state(NAN);
    return;
  }

  ESP_LOGD(TAG, "'%s': bytes %u..%u -> raw %lld -> %.2f", LOG_STR_ARG(this->get_log_name()),
           static_cast<unsigned>(this->start_byte_), static_cast<unsigned>(this->start_byte_ + this->byte_count_ - 1),
           static_cast<long long>(raw), value);
  this->publish_state(value);
}

}  // namespace esphome::isotp
