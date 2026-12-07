#include "isotp_component.h"

#include "esphome/core/log.h"

namespace esphome::isotp {

static const char *const TAG = "isotp";

void IsoTpComponent::setup() {
  if (this->can_bus_ == nullptr) {
    ESP_LOGE(TAG, "No canbus component configured");
    this->mark_failed();
    return;
  }
  this->link_.set_log(&IsoTpComponent::log_callback_, nullptr);
  this->can_bus_->add_callback([this](uint32_t can_id, bool extended_id, bool rtr,
                                      const std::vector<uint8_t> &data) {
    // The diagnostic bus uses 11-bit identifiers and no remote frames.
    if (extended_id || rtr) {
      return;
    }
    this->link_.on_frame(can_id, data.data(), static_cast<uint8_t>(data.size()), millis());
  });
}

void IsoTpComponent::dump_config() {
  ESP_LOGCONFIG(TAG, "ISO-TP:");
  ESP_LOGCONFIG(TAG, "  Only UDS service 0x22 (ReadDataByIdentifier) can be sent, plus ISO-TP flow control");
  ESP_LOGCONFIG(TAG, "  Padding: 0x%02X, flow control: block size %u, STmin %u ms",
                static_cast<unsigned>(this->config_.pad_byte), static_cast<unsigned>(this->config_.block_size),
                static_cast<unsigned>(this->config_.st_min));
  ESP_LOGCONFIG(TAG, "  First frame timeout: %u ms, consecutive frame timeout: %u ms",
                static_cast<unsigned>(this->config_.first_frame_timeout_ms),
                static_cast<unsigned>(this->config_.consecutive_frame_timeout_ms));
  ESP_LOGCONFIG(TAG, "  Max response length: %u bytes", static_cast<unsigned>(this->config_.max_response_len));
  ESP_LOGCONFIG(TAG, "  Answers are cached per data identifier for as long as the asking sensor's update interval,");
  ESP_LOGCONFIG(TAG, "  so the sensors of a group cost one exchange per cycle.");
}

bool IsoTpComponent::send_frame(uint32_t can_id, const uint8_t *data, uint8_t len) {
  if (this->can_bus_ == nullptr) {
    return false;
  }
  const canbus::Error error = this->can_bus_->send_data(can_id, false, false, data, len);
  if (error != canbus::ERROR_OK) {
    ESP_LOGW(TAG, "CAN controller refused the frame for 0x%03X (error %d)", can_id, static_cast<int>(error));
    return false;
  }
  return true;
}

void IsoTpComponent::log_callback_(void *context, int level, const char *message) {
  (void) context;
  if (level >= 2) {
    ESP_LOGW(TAG, "%s", message);
  } else if (level == 1) {
    ESP_LOGI(TAG, "%s", message);
  } else {
    ESP_LOGD(TAG, "%s", message);
  }
}

bool IsoTpComponent::request_read(uint32_t tx_id, uint32_t rx_id, const std::vector<uint8_t> &request,
                                  std::vector<uint8_t> &out, uint32_t timeout_ms, uint32_t max_age_ms) {
  out.clear();
  const uint32_t now = millis();
  this->last_cached_ = false;

  if (const isotp_tp::CacheSlot *entry =
          this->cache_.find(tx_id, rx_id, request, now, max_age_ms);
      entry != nullptr) {
    this->last_cached_ = true;
    ESP_LOGV(TAG, "using the answer for 0x%03X read %u ms ago", tx_id, static_cast<unsigned>(now - entry->stored_at_ms));
    if (!entry->ok) {
      return false;
    }
    out = entry->payload;
    return true;
  }

  if (this->can_bus_ == nullptr) {
    ESP_LOGE(TAG, "No canbus component configured");
    return false;
  }
  if (this->can_bus_->get_status().bus_off) {
    // Do not add traffic to a bus that is already in bus-off.
    ESP_LOGW(TAG, "CAN bus is off, skipping the request to 0x%03X", tx_id);
    return false;
  }

  const bool ok = this->exchange_(tx_id, rx_id, request, out, timeout_ms);
  // Failures are cached too, with the same lifetime as answers: ten sensors
  // reading one data identifier must not each wait out the timeout.
  this->cache_.store(tx_id, rx_id, request, ok, out, millis());
  return ok;
}

bool IsoTpComponent::exchange_(uint32_t tx_id, uint32_t rx_id, const std::vector<uint8_t> &request,
                               std::vector<uint8_t> &out, uint32_t timeout_ms) {
  out.clear();
  const uint32_t started = millis();
  isotp_tp::Status status = this->link_.start(tx_id, rx_id, request, started);
  if (status != isotp_tp::Status::BUSY) {
    // Guard rejection or a dead CAN controller: nothing more to wait for.
    ESP_LOGW(TAG, "request to 0x%03X not started: %s", tx_id, isotp_tp::status_name(status));
    return false;
  }

  const uint32_t deadline = started + timeout_ms;
  while (true) {
    status = this->link_.poll(millis());
    if (status != isotp_tp::Status::BUSY) {
      break;
    }
    if (static_cast<int32_t>(millis() - deadline) >= 0) {
      status = this->link_.abort(isotp_tp::Status::ERR_TIMEOUT_TOTAL);
      break;
    }
    // Pump the CAN driver from here: while this call blocks the main loop is
    // not running, so nobody else would move frames from the TWAI queue into
    // the component callbacks.
    this->can_bus_->loop();
    delay(1);
  }

  if (status != isotp_tp::Status::OK) {
    ESP_LOGW(TAG, "read from 0x%03X failed after %u ms: %s", tx_id, static_cast<unsigned>(millis() - started),
             isotp_tp::status_name(status));
    return false;
  }

  out = this->link_.response();
  ESP_LOGD(TAG, "read from 0x%03X took %u ms, %u bytes", tx_id, static_cast<unsigned>(millis() - started),
           static_cast<unsigned>(out.size()));
  return true;
}

}  // namespace esphome::isotp
