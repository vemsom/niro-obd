#include "isotp_protocol.h"

#include <algorithm>
#include <cstdarg>
#include <cstring>

namespace isotp_tp {

const char *status_name(Status status) {
  switch (status) {
    case Status::OK:
      return "OK";
    case Status::BUSY:
      return "BUSY";
    case Status::ERR_GUARD_REJECTED:
      return "rejected by the read-only guard";
    case Status::ERR_SEND_FAILED:
      return "CAN controller refused the frame";
    case Status::ERR_TIMEOUT_FIRST_FRAME:
      return "timeout waiting for the first response frame";
    case Status::ERR_TIMEOUT_CONSECUTIVE:
      return "timeout waiting for the next consecutive frame";
    case Status::ERR_TIMEOUT_TOTAL:
      return "timeout for the whole exchange";
    case Status::ERR_SEQUENCE:
      return "consecutive frame out of sequence";
    case Status::ERR_NEGATIVE_RESPONSE:
      return "ECU answered with a negative response";
    case Status::ERR_UNEXPECTED_SERVICE:
      return "response service byte is not 0x62";
    case Status::ERR_DID_MISMATCH:
      return "response data identifier does not match the request";
    case Status::ERR_OVERFLOW:
      return "response longer than max_response_len";
    case Status::ERR_BAD_FRAME:
      return "malformed ISO-TP frame";
    case Status::ERR_BAD_PAYLOAD:
      return "response too short for the requested byte range";
  }
  return "unknown status";
}

namespace {

/// Formats up to 8 bytes as "AA BB CC".
size_t format_hex(char *buf, size_t buf_len, const uint8_t *data, size_t len) {
  size_t used = 0;
  for (size_t i = 0; i < len && used + 4 <= buf_len; i++) {
    int written = snprintf(buf + used, buf_len - used, i == 0 ? "%02X" : " %02X", static_cast<unsigned>(data[i]));
    if (written <= 0) {
      break;
    }
    used += static_cast<size_t>(written);
  }
  return used;
}

}  // namespace

void Link::logf_(int level, const char *format, ...) {
  if (this->log_ == nullptr) {
    return;
  }
  char buffer[160];
  va_list args;
  va_start(args, format);
  vsnprintf(buffer, sizeof(buffer), format, args);
  va_end(args);
  this->log_(this->log_context_, level, buffer);
}

Status Link::fail_(Status status) {
  this->state_ = State::FAILED;
  this->status_ = status;
  // A partial payload is never handed to the caller.
  this->response_.clear();
  return status;
}

Status Link::abort(Status reason) {
  if (!this->busy()) {
    return this->status_;
  }
  this->response_.clear();
  return this->fail_(reason);
}

Status Link::start(uint32_t tx_id, uint32_t rx_id, const std::vector<uint8_t> &request, uint32_t now_ms) {
  // Reset everything except the diagnostics counters.
  this->state_ = State::IDLE;
  this->status_ = Status::BUSY;
  this->request_.clear();
  this->response_.clear();
  this->announced_len_ = 0;
  this->expected_sn_ = 0;
  this->consecutive_count_ = 0;
  this->cf_since_fc_ = 0;
  this->last_nrc_ = 0;
  this->last_pci_ = 0;
  this->tx_id_ = tx_id;
  this->rx_id_ = rx_id;

  // ---- Read-only guard -------------------------------------------------
  // Only 11-bit identifiers are used on this bus.
  if (tx_id > 0x7FF || rx_id > 0x7FF) {
    this->logf_(2, "guard: CAN id out of 11-bit range (tx=0x%X rx=0x%X), nothing sent", tx_id, rx_id);
    return this->fail_(Status::ERR_GUARD_REJECTED);
  }
  if (request.empty() || request.size() > kMaxRequestLen) {
    // Never send a first frame of our own: requests are single frames only.
    this->logf_(2, "guard: request length %u not supported (1..%u bytes, single frame only), nothing sent",
                static_cast<unsigned>(request.size()), static_cast<unsigned>(kMaxRequestLen));
    return this->fail_(Status::ERR_GUARD_REJECTED);
  }
  if (request[0] != kAllowedService) {
    this->logf_(2, "guard: UDS service 0x%02X is not allowed, only 0x%02X is ever sent. Nothing sent.",
                static_cast<unsigned>(request[0]), static_cast<unsigned>(kAllowedService));
    return this->fail_(Status::ERR_GUARD_REJECTED);
  }
  if (request.size() < 3) {
    // 0x22 needs a 2-byte data identifier.
    this->logf_(2, "guard: 0x22 request needs at least a two-byte data identifier, nothing sent");
    return this->fail_(Status::ERR_GUARD_REJECTED);
  }

  // ---- Send the request as a single frame ------------------------------
  uint8_t frame[kFrameLen];
  memset(frame, this->config_.pad_byte, sizeof(frame));
  frame[0] = static_cast<uint8_t>(request.size() & 0x0F);
  memcpy(frame + 1, request.data(), request.size());

  if (!this->sender_->send_frame(tx_id, frame, kFrameLen)) {
    this->logf_(2, "could not send the request to 0x%X", tx_id);
    return this->fail_(Status::ERR_SEND_FAILED);
  }
  this->frames_sent_++;
  this->request_ = request;

  char hex[32] = {0};
  format_hex(hex, sizeof(hex), frame, kFrameLen);
  this->logf_(1, "request  tx=0x%03X [%s]", tx_id, hex);

  this->state_ = State::WAITING_FIRST_FRAME;
  this->deadline_ms_ = now_ms + this->config_.first_frame_timeout_ms;
  return Status::BUSY;
}

bool Link::send_flow_control_() {
  uint8_t frame[kFrameLen];
  memset(frame, this->config_.pad_byte, sizeof(frame));
  frame[0] = 0x30;  // flow status = continue to send
  frame[1] = this->config_.block_size;
  frame[2] = this->config_.st_min;
  if (!this->sender_->send_frame(this->tx_id_, frame, kFrameLen)) {
    return false;
  }
  this->frames_sent_++;
  this->logf_(1, "flow control -> 0x%03X [BS=%u STmin=%u]", this->tx_id_, static_cast<unsigned>(frame[1]),
              static_cast<unsigned>(frame[2]));
  return true;
}

void Link::finish_() {
  if (this->config_.validate_response) {
    if (this->response_.empty()) {
      this->fail_(Status::ERR_BAD_FRAME);
      return;
    }
    if (this->response_[0] == 0x7F) {
      // Negative response: 7F <service> <NRC>
      this->last_nrc_ = this->response_.size() > 2 ? this->response_[2] : 0;
      this->logf_(2, "ECU rejected the request: NRC 0x%02X", static_cast<unsigned>(this->last_nrc_));
      this->fail_(Status::ERR_NEGATIVE_RESPONSE);
      return;
    }
    if (this->response_[0] != kAllowedPositiveResponse) {
      this->logf_(2, "unexpected response service 0x%02X (expected 0x%02X)", static_cast<unsigned>(this->response_[0]),
                  static_cast<unsigned>(kAllowedPositiveResponse));
      this->fail_(Status::ERR_UNEXPECTED_SERVICE);
      return;
    }
    if (this->response_.size() < 3 || this->request_.size() < 3 || this->response_[1] != this->request_[1] ||
        this->response_[2] != this->request_[2]) {
      this->logf_(2, "response is for another data identifier (0x%02X%02X, requested 0x%02X%02X)",
                  static_cast<unsigned>(this->response_.size() > 1 ? this->response_[1] : 0),
                  static_cast<unsigned>(this->response_.size() > 2 ? this->response_[2] : 0),
                  static_cast<unsigned>(this->request_[1]), static_cast<unsigned>(this->request_[2]));
      this->fail_(Status::ERR_DID_MISMATCH);
      return;
    }
  }
  this->state_ = State::DONE;
  this->status_ = Status::OK;
  this->logf_(1, "response complete: %u bytes", static_cast<unsigned>(this->response_.size()));
}

void Link::on_frame(uint32_t can_id, const uint8_t *data, uint8_t len, uint32_t now_ms) {
  if (!this->busy() || data == nullptr || len < 1) {
    return;
  }
  if (can_id != this->rx_id_) {
    return;  // traffic for other ECUs is not ours
  }
  this->frames_received_++;
  const uint8_t pci = data[0] & 0xF0;
  this->last_pci_ = pci;

  char hex[32] = {0};
  format_hex(hex, sizeof(hex), data, std::min<size_t>(len, kFrameLen));

  if (this->state_ == State::WAITING_FIRST_FRAME) {
    if (pci == 0x00) {
      // Single frame: the low nibble is the number of payload bytes. A nibble
      // of 0 would mean 8 bytes, which cannot fit behind a PCI byte in a
      // classic CAN frame, so treat it as malformed instead of guessing.
      const uint8_t payload_len = data[0] & 0x0F;
      if (payload_len == 0 || payload_len > 7 || len < static_cast<uint8_t>(payload_len + 1)) {
        this->logf_(2, "malformed single frame 0x%03X [%s]", can_id, hex);
        this->fail_(Status::ERR_BAD_FRAME);
        return;
      }
      this->logf_(1, "single frame 0x%03X [%s] (%u bytes)", can_id, hex, static_cast<unsigned>(payload_len));
      this->response_.assign(data + 1, data + 1 + payload_len);
      this->finish_();
      return;
    }
    if (pci == 0x10) {
      if (len < 2) {
        this->fail_(Status::ERR_BAD_FRAME);
        return;
      }
      const uint16_t total = static_cast<uint16_t>(((data[0] & 0x0F) << 8) | data[1]);
      if (total <= 7) {
        // A first frame announcing 7 bytes or less is a malformed response.
        this->logf_(2, "first frame announces only %u bytes 0x%03X [%s]", static_cast<unsigned>(total), can_id, hex);
        this->fail_(Status::ERR_BAD_FRAME);
        return;
      }
      if (total > this->config_.max_response_len) {
        this->logf_(2, "first frame announces %u bytes, more than max_response_len=%u", static_cast<unsigned>(total),
                    static_cast<unsigned>(this->config_.max_response_len));
        this->fail_(Status::ERR_OVERFLOW);
        return;
      }
      this->announced_len_ = total;
      this->response_.clear();
      this->response_.reserve(total);
      const size_t first_bytes = std::min<size_t>(static_cast<size_t>(len) - 2, 6);
      this->response_.assign(data + 2, data + 2 + first_bytes);
      this->logf_(1, "first frame 0x%03X [%s] total=%u bytes, %u in this frame", can_id, hex,
                  static_cast<unsigned>(total), static_cast<unsigned>(first_bytes));
      if (!this->send_flow_control_()) {
        this->fail_(Status::ERR_SEND_FAILED);
        return;
      }
      this->state_ = State::WAITING_CONSECUTIVE;
      this->expected_sn_ = 1;
      this->consecutive_count_ = 0;
      this->cf_since_fc_ = 0;
      this->deadline_ms_ = now_ms + this->config_.consecutive_frame_timeout_ms;
      return;
    }
    if (pci == 0x30) {
      // A flow control frame from the ECU: only meaningful if we had sent a
      // first frame, which we never do. Ignore and keep waiting.
      this->logf_(0, "ignoring flow control from 0x%03X (we only send single frames)", can_id);
      return;
    }
    this->logf_(2, "unexpected frame while waiting for the response: 0x%03X [%s]", can_id, hex);
    this->fail_(Status::ERR_BAD_FRAME);
    return;
  }

  if (this->state_ == State::WAITING_CONSECUTIVE) {
    if (pci != 0x20) {
      this->logf_(2, "expected a consecutive frame, got 0x%03X [%s]", can_id, hex);
      this->fail_(Status::ERR_BAD_FRAME);
      return;
    }
    const uint8_t sequence = data[0] & 0x0F;
    if (sequence != this->expected_sn_) {
      this->logf_(2, "consecutive frame sequence %u, expected %u (0x%03X [%s])", static_cast<unsigned>(sequence),
                  static_cast<unsigned>(this->expected_sn_), can_id, hex);
      this->fail_(Status::ERR_SEQUENCE);
      return;
    }
    const size_t remaining = static_cast<size_t>(this->announced_len_) - this->response_.size();
    const size_t available = std::min<size_t>(static_cast<size_t>(len) - 1, 7);
    const size_t take = std::min(available, remaining);
    this->response_.insert(this->response_.end(), data + 1, data + 1 + take);
    this->consecutive_count_++;
    this->logf_(0, "consecutive frame %u SN=%u [%s] %u bytes (%u/%u)", static_cast<unsigned>(this->consecutive_count_),
                static_cast<unsigned>(sequence), hex, static_cast<unsigned>(take),
                static_cast<unsigned>(this->response_.size()), static_cast<unsigned>(this->announced_len_));
    this->expected_sn_ = static_cast<uint8_t>((sequence + 1) & 0x0F);
    this->deadline_ms_ = now_ms + this->config_.consecutive_frame_timeout_ms;

    if (this->response_.size() >= this->announced_len_) {
      this->finish_();
      return;
    }
    if (this->config_.block_size != 0 && ++this->cf_since_fc_ >= this->config_.block_size) {
      this->cf_since_fc_ = 0;
      if (!this->send_flow_control_()) {
        this->fail_(Status::ERR_SEND_FAILED);
      }
    }
    return;
  }
}

Status Link::poll(uint32_t now_ms) {
  if (!this->busy()) {
    return this->status_;
  }
  if (static_cast<int32_t>(now_ms - this->deadline_ms_) >= 0) {
    const bool first = this->state_ == State::WAITING_FIRST_FRAME;
    this->logf_(2, "%s (%u ms)", first ? "timeout waiting for the first response frame"
                                       : "timeout waiting for the next consecutive frame",
                static_cast<unsigned>(first ? this->config_.first_frame_timeout_ms
                                            : this->config_.consecutive_frame_timeout_ms));
    this->response_.clear();
    return this->fail_(first ? Status::ERR_TIMEOUT_FIRST_FRAME : Status::ERR_TIMEOUT_CONSECUTIVE);
  }
  return Status::BUSY;
}

}  // namespace isotp_tp
