// Host tests for the ISO-TP transport (components/isotp/isotp_protocol.*).
//
// The very same C++ that the ESP32 runs is compiled here with g++ and driven by
// a simulated ECU. Nothing in this file knows about ESPHome, so a failure here
// is a protocol failure, not a build-system failure.
//
// Build and run: tests/host/run_isotp_tests.sh

#include "../../components/isotp/isotp_protocol.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace isotp_tp;

namespace {

int g_checks = 0;
int g_failures = 0;
std::string g_last_log;

void check(bool condition, const char *what, int line) {
  g_checks++;
  if (!condition) {
    g_failures++;
    printf("  FAIL line %d: %s\n", line, what);
  }
}

#define CHECK(cond) check((cond), #cond, __LINE__)

/// Collected log lines, so a test can look at what the device would print.
void log_sink(void *context, int level, const char *message) {
  (void) context;
  static const char *prefix[] = {"D", "I", "W"};
  int index = level < 0 ? 0 : (level > 2 ? 2 : level);
  printf("    [%s] %s\n", prefix[index], message);
  g_last_log = message;
}

struct SentFrame {
  uint32_t id;
  uint8_t len;
  uint8_t data[8];
};

/// Records everything the link sends, and can be told to fail.
class FakeBus : public Sender {
 public:
  bool send_frame(uint32_t can_id, const uint8_t *data, uint8_t len) override {
    if (fail_send) {
      return false;
    }
    SentFrame frame{};
    frame.id = can_id;
    frame.len = len;
    memcpy(frame.data, data, len);
    sent.push_back(frame);
    return true;
  }

  std::vector<SentFrame> sent;
  bool fail_send{false};
};

/// Builds the CAN frames an ECU would send for a UDS response payload.
std::vector<std::vector<uint8_t>> ecu_frames(uint32_t rx_id, const std::vector<uint8_t> &payload,
                                             uint8_t pad = 0x00) {
  (void) rx_id;
  std::vector<std::vector<uint8_t>> frames;
  if (payload.size() <= 7) {
    std::vector<uint8_t> frame(8, pad);
    frame[0] = static_cast<uint8_t>(payload.size());
    memcpy(frame.data() + 1, payload.data(), payload.size());
    frames.push_back(frame);
    return frames;
  }
  // First frame: 12-bit length + the first six payload bytes.
  std::vector<uint8_t> first(8, pad);
  first[0] = static_cast<uint8_t>(0x10 | ((payload.size() >> 8) & 0x0F));
  first[1] = static_cast<uint8_t>(payload.size() & 0xFF);
  size_t offset = 0;
  for (; offset < 6 && offset < payload.size(); offset++) {
    first[2 + offset] = payload[offset];
  }
  frames.push_back(first);

  uint8_t sequence = 1;
  while (offset < payload.size()) {
    std::vector<uint8_t> consecutive(8, pad);
    consecutive[0] = static_cast<uint8_t>(0x20 | (sequence & 0x0F));
    for (size_t i = 0; i < 7 && offset < payload.size(); i++, offset++) {
      consecutive[1 + i] = payload[offset];
    }
    frames.push_back(consecutive);
    sequence = static_cast<uint8_t>((sequence + 1) & 0x0F);
  }
  return frames;
}

/// Feeds frames to the link with 1 ms spacing, returns the final status.
Status deliver(Link &link, uint32_t rx_id, const std::vector<std::vector<uint8_t>> &frames, uint32_t start_ms) {
  uint32_t now = start_ms;
  for (const auto &frame : frames) {
    link.on_frame(rx_id, frame.data(), static_cast<uint8_t>(frame.size()), now);
    now += 1;
  }
  return link.status();
}

const std::vector<uint8_t> kRequest = {0x22, 0x01, 0x01, 0x09};
const uint32_t kTxId = 0x7E4;
const uint32_t kRxId = 0x7EC;

/// Real capture from a Kona/Niro EV BMS answering 22 01 01: 62 payload bytes,
/// SOC (BMS) = 0x69 / 2 = 52.5 %. Taken from the trace documented in
/// JejuSoul/OBD-PIDs-for-HKMC-EVs and marius-coding/obd2_tool.
const std::vector<uint8_t> kBmsStatusPayload = {
    0x62, 0x01, 0x01, 0xEF, 0xFB, 0xE7, 0xED, 0x69, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0E,
    0x26, 0x0D, 0x0C, 0x0D, 0x0D, 0x0D, 0x00, 0x00, 0x00, 0x34, 0xBC, 0x18, 0xBC, 0x56, 0x00, 0x00,
    0x7C, 0x00, 0x02, 0xDE, 0x80, 0x00, 0x02, 0xC9, 0x55, 0x00, 0x01, 0x19, 0xAF, 0x00, 0x01, 0x07,
    0xC3, 0x00, 0xEC, 0x65, 0x6F, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x0B, 0xB8};

void test_single_frame() {
  printf("\n-- single frame response\n");
  FakeBus bus;
  Config config;
  Link link(&bus, config);
  link.set_log(log_sink, nullptr);

  CHECK(link.start(kTxId, kRxId, {0x22, 0xB0, 0x02}, 1000) == Status::BUSY);
  CHECK(bus.sent.size() == 1);
  CHECK(bus.sent[0].len == 8);
  CHECK(bus.sent[0].id == kTxId);
  CHECK(bus.sent[0].data[0] == 0x03);  // single frame, 3 payload bytes
  CHECK(bus.sent[0].data[1] == 0x22 && bus.sent[0].data[2] == 0xB0 && bus.sent[0].data[3] == 0x02);
  CHECK(bus.sent[0].data[4] == 0x00);  // padding

  const std::vector<uint8_t> payload = {0x62, 0xB0, 0x02, 0x12, 0x34};
  auto frames = ecu_frames(kRxId, payload);
  CHECK(frames.size() == 1);
  CHECK(deliver(link, kRxId, frames, 1001) == Status::OK);
  CHECK(link.response() == payload);
  CHECK(bus.sent.size() == 1);  // no flow control needed for a single frame
  CHECK(link.consecutive_count() == 0);
}

void test_multi_frame_real_trace() {
  printf("\n-- multi frame (real e-Niro BMS trace, 62 bytes)\n");
  FakeBus bus;
  Config config;
  Link link(&bus, config);
  link.set_log(log_sink, nullptr);

  CHECK(link.start(kTxId, kRxId, kRequest, 2000) == Status::BUSY);

  auto frames = ecu_frames(kRxId, kBmsStatusPayload);
  CHECK(frames.size() == 9);  // 1 first frame + 8 consecutive frames

  // Deliver the first frame only and inspect the flow control we answer with.
  link.on_frame(kRxId, frames[0].data(), 8, 2001);
  CHECK(link.busy());
  CHECK(link.announced_len() == 62);
  CHECK(bus.sent.size() == 2);  // request + flow control
  CHECK(bus.sent[1].id == kTxId);
  CHECK(bus.sent[1].data[0] == 0x30);  // continue to send
  CHECK(bus.sent[1].data[1] == 0x00);  // block size 0
  CHECK(bus.sent[1].data[2] == 0x00);  // STmin 0

  uint32_t now = 2002;
  for (size_t i = 1; i < frames.size(); i++) {
    link.on_frame(kRxId, frames[i].data(), 8, now++);
  }
  CHECK(link.status() == Status::OK);
  CHECK(link.consecutive_count() == 8);
  CHECK(link.response().size() == 62);
  CHECK(link.response() == kBmsStatusPayload);
  // SOC is payload byte 8 (1-based), i.e. index 7 in the reassembled payload.
  CHECK(link.response()[7] == 0x69);
  CHECK(std::fabs(link.response()[7] / 2.0 - 52.5) < 1e-9);
  CHECK(bus.sent.size() == 2);
}

void test_sequence_rollover() {
  printf("\n-- consecutive frame sequence number rollover (200 bytes)\n");
  FakeBus bus;
  Config config;
  Link link(&bus, config);
  link.set_log(log_sink, nullptr);

  std::vector<uint8_t> payload = {0x62, 0x01, 0x01};
  for (int i = 0; payload.size() < 200; i++) {
    payload.push_back(static_cast<uint8_t>(i & 0xFF));
  }
  CHECK(payload.size() == 200);
  CHECK(link.start(kTxId, kRxId, kRequest, 3000) == Status::BUSY);

  auto frames = ecu_frames(kRxId, payload);
  CHECK(frames.size() == 1 + 28);  // 6 in the first frame + 28 * 7 = 202 >= 200
  CHECK(deliver(link, kRxId, frames, 3001) == Status::OK);
  CHECK(link.response() == payload);
  CHECK(link.consecutive_count() == 28);
}

void test_sequence_error() {
  printf("\n-- wrong sequence number is rejected\n");
  FakeBus bus;
  Config config;
  Link link(&bus, config);
  link.set_log(log_sink, nullptr);

  CHECK(link.start(kTxId, kRxId, kRequest, 4000) == Status::BUSY);
  auto frames = ecu_frames(kRxId, kBmsStatusPayload);
  link.on_frame(kRxId, frames[0].data(), 8, 4001);
  link.on_frame(kRxId, frames[1].data(), 8, 4002);
  frames[2][0] = 0x29;  // jump from SN 2 to SN 9
  link.on_frame(kRxId, frames[2].data(), 8, 4003);
  CHECK(link.status() == Status::ERR_SEQUENCE);
  CHECK(link.response().empty());
}

void test_timeouts() {
  printf("\n-- timeouts\n");
  {
    FakeBus bus;
    Config config;
    config.first_frame_timeout_ms = 150;
    Link link(&bus, config);
    link.set_log(log_sink, nullptr);
    CHECK(link.start(kTxId, kRxId, kRequest, 5000) == Status::BUSY);
    CHECK(link.poll(5149) == Status::BUSY);
    CHECK(link.poll(5150) == Status::ERR_TIMEOUT_FIRST_FRAME);
    CHECK(!link.busy());
  }
  {
    FakeBus bus;
    Config config;
    config.consecutive_frame_timeout_ms = 120;
    Link link(&bus, config);
    link.set_log(log_sink, nullptr);
    CHECK(link.start(kTxId, kRxId, kRequest, 6000) == Status::BUSY);
    auto frames = ecu_frames(kRxId, kBmsStatusPayload);
    link.on_frame(kRxId, frames[0].data(), 8, 6001);
    link.on_frame(kRxId, frames[1].data(), 8, 6002);
    CHECK(link.poll(6121) == Status::BUSY);
    CHECK(link.poll(6122) == Status::ERR_TIMEOUT_CONSECUTIVE);
  }
  {
    FakeBus bus;
    Config config;
    Link link(&bus, config);
    link.set_log(log_sink, nullptr);
    CHECK(link.start(kTxId, kRxId, kRequest, 7000) == Status::BUSY);
    CHECK(link.abort(Status::ERR_TIMEOUT_TOTAL) == Status::ERR_TIMEOUT_TOTAL);
    CHECK(!link.busy());
  }
}

void test_negative_response() {
  printf("\n-- negative response\n");
  FakeBus bus;
  Config config;
  Link link(&bus, config);
  link.set_log(log_sink, nullptr);

  CHECK(link.start(kTxId, kRxId, kRequest, 8000) == Status::BUSY);
  auto frames = ecu_frames(kRxId, {0x7F, 0x22, 0x31});  // requestOutOfRange
  CHECK(deliver(link, kRxId, frames, 8001) == Status::ERR_NEGATIVE_RESPONSE);
  CHECK(link.last_nrc() == 0x31);
}

void test_did_mismatch() {
  printf("\n-- response for another data identifier\n");
  FakeBus bus;
  Config config;
  Link link(&bus, config);
  link.set_log(log_sink, nullptr);

  CHECK(link.start(kTxId, kRxId, kRequest, 8100) == Status::BUSY);
  auto frames = ecu_frames(kRxId, {0x62, 0x01, 0x05, 0xAA});
  CHECK(deliver(link, kRxId, frames, 8101) == Status::ERR_DID_MISMATCH);
}

void test_service_mismatch() {
  printf("\n-- response service byte is not 0x62\n");
  FakeBus bus;
  Config config;
  Link link(&bus, config);
  link.set_log(log_sink, nullptr);

  CHECK(link.start(kTxId, kRxId, kRequest, 8200) == Status::BUSY);
  auto frames = ecu_frames(kRxId, {0x6E, 0x01, 0x01, 0x00});
  CHECK(deliver(link, kRxId, frames, 8201) == Status::ERR_UNEXPECTED_SERVICE);
}

void test_guard_rejects_write_services() {
  printf("\n-- read-only guard: only 0x22 may be sent\n");
  const uint8_t forbidden[] = {0x10, 0x11, 0x14, 0x27, 0x28, 0x2E, 0x2F, 0x31, 0x34, 0x36, 0x3D, 0x3E, 0x85};
  for (uint8_t service : forbidden) {
    FakeBus bus;
    Config config;
    Link link(&bus, config);
    link.set_log(log_sink, nullptr);
    const std::vector<uint8_t> request = {service, 0x01, 0x01};
    CHECK(link.start(kTxId, kRxId, request, 9000) == Status::ERR_GUARD_REJECTED);
    CHECK(bus.sent.empty());  // nothing reached the bus
  }
  // Too short: 0x22 without a data identifier.
  {
    FakeBus bus;
    Config config;
    Link link(&bus, config);
    CHECK(link.start(kTxId, kRxId, {0x22, 0x01}, 9000) == Status::ERR_GUARD_REJECTED);
    CHECK(bus.sent.empty());
  }
  // Too long: would need a first frame of our own, which is not implemented.
  {
    FakeBus bus;
    Config config;
    Link link(&bus, config);
    const std::vector<uint8_t> request = {0x22, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00};
    CHECK(link.start(kTxId, kRxId, request, 9000) == Status::ERR_GUARD_REJECTED);
    CHECK(bus.sent.empty());
  }
  // Extended identifiers are not used on this bus.
  {
    FakeBus bus;
    Config config;
    Link link(&bus, config);
    CHECK(link.start(0x18DA, kRxId, kRequest, 9000) == Status::ERR_GUARD_REJECTED);
    CHECK(bus.sent.empty());
  }
}

void test_foreign_traffic_ignored() {
  printf("\n-- frames from other CAN ids are ignored\n");
  FakeBus bus;
  Config config;
  Link link(&bus, config);
  link.set_log(log_sink, nullptr);

  CHECK(link.start(kTxId, kRxId, kRequest, 9100) == Status::BUSY);
  uint8_t frame[8] = {0x03, 0x62, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00};
  for (uint32_t other : {0x7E8u, 0x7E9u, 0x1A0u, 0x7EAu}) {
    link.on_frame(other, frame, 8, 9101);
  }
  CHECK(link.frames_received() == 0);
  CHECK(link.busy());
  CHECK(link.status() == Status::BUSY);
}

void test_flow_control_block_size() {
  printf("\n-- flow control with block size and STmin\n");
  FakeBus bus;
  Config config;
  config.block_size = 2;
  config.st_min = 10;
  Link link(&bus, config);
  link.set_log(log_sink, nullptr);

  CHECK(link.start(kTxId, kRxId, kRequest, 9200) == Status::BUSY);
  auto frames = ecu_frames(kRxId, kBmsStatusPayload);
  CHECK(deliver(link, kRxId, frames, 9201) == Status::OK);

  // 1 request + 1 flow control + 3 more flow controls (after CF2, CF4, CF6).
  CHECK(bus.sent.size() == 5);
  for (size_t i = 1; i < bus.sent.size(); i++) {
    CHECK(bus.sent[i].data[0] == 0x30);
    CHECK(bus.sent[i].data[1] == 2);
    CHECK(bus.sent[i].data[2] == 10);
  }
}

void test_padding_variants() {
  printf("\n-- padding 0xAA, and truncation of the last consecutive frame\n");
  FakeBus bus;
  Config config;
  config.pad_byte = 0xAA;
  Link link(&bus, config);
  link.set_log(log_sink, nullptr);

  CHECK(link.start(kTxId, kRxId, {0x22, 0x01, 0x01}, 9300) == Status::BUSY);
  CHECK(bus.sent[0].data[4] == 0xAA && bus.sent[0].data[7] == 0xAA);

  // 30 byte payload: last consecutive frame carries 3 real bytes + 0xAA padding.
  std::vector<uint8_t> payload = {0x62, 0x01, 0x01};
  while (payload.size() < 30) {
    payload.push_back(static_cast<uint8_t>(payload.size()));
  }
  auto frames = ecu_frames(kRxId, payload, 0xAA);
  CHECK(deliver(link, kRxId, frames, 9301) == Status::OK);
  CHECK(link.response().size() == 30);
  CHECK(link.response() == payload);
}

void test_single_frame_zero_length_nibble() {
  printf("\n-- single frame with a zero length nibble is rejected, not guessed\n");
  FakeBus bus;
  Config config;
  Link link(&bus, config);
  link.set_log(log_sink, nullptr);

  CHECK(link.start(kTxId, kRxId, kRequest, 9400) == Status::BUSY);
  uint8_t frame[8] = {0x00, 0x62, 0x01, 0x01, 0xEF, 0xFB, 0xE7, 0xED};
  link.on_frame(kRxId, frame, 8, 9401);
  CHECK(link.status() == Status::ERR_BAD_FRAME);
  CHECK(link.response().empty());
}

void test_flow_control_while_waiting_is_ignored() {
  printf("\n-- flow control from the ECU is ignored while waiting for a response\n");
  FakeBus bus;
  Config config;
  Link link(&bus, config);
  link.set_log(log_sink, nullptr);

  CHECK(link.start(kTxId, kRxId, kRequest, 9500) == Status::BUSY);
  uint8_t fc[8] = {0x30, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  link.on_frame(kRxId, fc, 8, 9501);
  CHECK(link.busy());
  auto frames = ecu_frames(kRxId, kBmsStatusPayload);
  CHECK(deliver(link, kRxId, frames, 9502) == Status::OK);
}

void test_send_failure() {
  printf("\n-- CAN controller refusing the frame is reported\n");
  FakeBus bus;
  bus.fail_send = true;
  Config config;
  Link link(&bus, config);
  link.set_log(log_sink, nullptr);
  CHECK(link.start(kTxId, kRxId, kRequest, 9600) == Status::ERR_SEND_FAILED);
  CHECK(bus.sent.empty());
}

void test_overflow() {
  printf("\n-- first frame announcing more than max_response_len\n");
  FakeBus bus;
  Config config;
  config.max_response_len = 64;
  Link link(&bus, config);
  link.set_log(log_sink, nullptr);
  CHECK(link.start(kTxId, kRxId, kRequest, 9700) == Status::BUSY);
  uint8_t first[8] = {0x11, 0x00, 0x62, 0x01, 0x01, 0x00, 0x00, 0x00};  // 256 bytes
  link.on_frame(kRxId, first, 8, 9701);
  CHECK(link.status() == Status::ERR_OVERFLOW);
  CHECK(bus.sent.size() == 1);  // no flow control was sent
}

}  // namespace

int main() {
  printf("ISO-TP transport host tests\n");
  test_single_frame();
  test_multi_frame_real_trace();
  test_sequence_rollover();
  test_sequence_error();
  test_timeouts();
  test_negative_response();
  test_did_mismatch();
  test_service_mismatch();
  test_guard_rejects_write_services();
  test_foreign_traffic_ignored();
  test_flow_control_block_size();
  test_padding_variants();
  test_single_frame_zero_length_nibble();
  test_flow_control_while_waiting_is_ignored();
  test_send_failure();
  test_overflow();

  printf("\n%d checks, %d failures\n", g_checks, g_failures);
  if (g_failures != 0) {
    printf("RESULT: FAILED\n");
    return 1;
  }
  printf("RESULT: OK\n");
  return 0;
}
