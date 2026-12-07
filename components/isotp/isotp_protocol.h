#pragma once

// ISO-TP (ISO 15765-2) transport, receive side, for classic CAN.
//
// This file is deliberately free of ESPHome and ESP-IDF includes: it is plain
// C++17 so the exact same code that runs on the ESP32-C3 can be compiled and
// exercised on a PC against a simulated ECU (tests/host/isotp_tests.cpp).
//
// Scope, on purpose:
//   * Requests are single frames only (<= 7 payload bytes). That is all the
//     dongle ever needs, and it means the component cannot emit an ISO-TP
//     first frame / consecutive frame stream towards the car.
//   * Responses may be single frame or multi frame (first frame + consecutive
//     frames with a rolling sequence number 1..F, plus flow control with
//     configurable block size and STmin).
//
// SAFETY: the only UDS service this class will ever send is 0x22
// (ReadDataByIdentifier). Anything else is rejected before a single frame
// reaches the bus. Flow control frames are built internally and are the only
// other frame type the class can produce - there is no code path that accepts
// arbitrary frame bytes from the caller.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace isotp_tp {

/// The one and only UDS service allowed to leave this device.
constexpr uint8_t kAllowedService = 0x22;
/// Positive response to kAllowedService (0x22 + 0x40).
constexpr uint8_t kAllowedPositiveResponse = kAllowedService + 0x40;
/// Classic CAN frame payload size.
constexpr uint8_t kFrameLen = 8;
/// Largest request we can send: protocol control byte + 7 payload bytes.
constexpr size_t kMaxRequestLen = 7;

enum class Status : uint8_t {
  OK = 0,
  BUSY,
  ERR_GUARD_REJECTED,
  ERR_SEND_FAILED,
  ERR_TIMEOUT_FIRST_FRAME,
  ERR_TIMEOUT_CONSECUTIVE,
  ERR_TIMEOUT_TOTAL,
  ERR_SEQUENCE,
  ERR_NEGATIVE_RESPONSE,
  ERR_UNEXPECTED_SERVICE,
  ERR_DID_MISMATCH,
  ERR_OVERFLOW,
  ERR_BAD_FRAME,
  ERR_BAD_PAYLOAD,
};

/// Human readable name, for logs.
const char *status_name(Status status);

/// Log sink. level 0 = debug, 1 = info, 2 = warning/error.
using LogFn = void (*)(void *context, int level, const char *message);

struct Config {
  /// Padding byte for frames we send. Kia uses 0x00; 0xAA is accepted by most
  /// ECUs. Only relevant for the bytes after the used ones in the frame.
  uint8_t pad_byte{0x00};
  /// Flow control block size. 0 = "send everything, one FC is enough".
  uint8_t block_size{0x00};
  /// Flow control STmin, in milliseconds (0 = as fast as the sender can).
  uint8_t st_min{0x00};
  /// How long to wait for the first response frame (single or first frame).
  uint32_t first_frame_timeout_ms{150};
  /// How long to wait for each consecutive frame.
  uint32_t consecutive_frame_timeout_ms{150};
  /// Refuse multi frame responses longer than this.
  size_t max_response_len{256};
  /// Validate the UDS layer (0x62 + echoed data identifier).
  bool validate_response{true};
};

/// Sends one classic CAN frame. Returns false if the frame was not accepted.
class Sender {
 public:
  virtual ~Sender() = default;
  virtual bool send_frame(uint32_t can_id, const uint8_t *data, uint8_t len) = 0;
};

/// One ISO-TP exchange at a time. Call start(), then feed every received frame
/// to on_frame() and let poll() age the phase timers.
class Link {
 public:
  Link(Sender *sender, const Config &config) : sender_(sender), config_(config) {}
  Link(const Link &) = delete;
  Link &operator=(const Link &) = delete;

  void set_log(LogFn log, void *context) {
    this->log_ = log;
    this->log_context_ = context;
  }

  /// Sends the request as a single frame and starts waiting for an answer.
  /// Returns BUSY on success (exchange started) or an ERR_* value.
  Status start(uint32_t tx_id, uint32_t rx_id, const std::vector<uint8_t> &request, uint32_t now_ms);

  /// Feed a received frame. Frames from other CAN IDs are ignored.
  void on_frame(uint32_t can_id, const uint8_t *data, uint8_t len, uint32_t now_ms);

  /// Age the current phase timer. Returns the state: BUSY while running.
  Status poll(uint32_t now_ms);

  /// Give up the current exchange with the given reason.
  Status abort(Status reason);

  bool busy() const {
    return this->state_ == State::WAITING_FIRST_FRAME || this->state_ == State::WAITING_CONSECUTIVE;
  }
  Status status() const { return this->status_; }
  const std::vector<uint8_t> &response() const { return this->response_; }
  uint32_t deadline_ms() const { return this->deadline_ms_; }

  // Diagnostics, used by logs and tests.
  uint32_t tx_id() const { return this->tx_id_; }
  uint32_t rx_id() const { return this->rx_id_; }
  uint16_t announced_len() const { return this->announced_len_; }
  uint8_t consecutive_count() const { return this->consecutive_count_; }
  uint32_t frames_received() const { return this->frames_received_; }
  uint32_t frames_sent() const { return this->frames_sent_; }
  uint8_t last_nrc() const { return this->last_nrc_; }
  uint8_t last_pci() const { return this->last_pci_; }

 private:
  enum class State : uint8_t { IDLE, WAITING_FIRST_FRAME, WAITING_CONSECUTIVE, DONE, FAILED };

  Status fail_(Status status);
  void finish_();
  bool send_flow_control_();
  void logf_(int level, const char *format, ...);

  Sender *sender_;
  Config config_;
  LogFn log_{nullptr};
  void *log_context_{nullptr};

  State state_{State::IDLE};
  Status status_{Status::OK};
  uint32_t tx_id_{0};
  uint32_t rx_id_{0};
  std::vector<uint8_t> request_;
  std::vector<uint8_t> response_;
  uint16_t announced_len_{0};
  uint8_t expected_sn_{0};
  uint8_t consecutive_count_{0};
  uint8_t cf_since_fc_{0};
  uint8_t last_nrc_{0};
  uint8_t last_pci_{0};
  uint32_t frames_received_{0};
  uint32_t frames_sent_{0};
  uint32_t deadline_ms_{0};
};

}  // namespace isotp_tp
