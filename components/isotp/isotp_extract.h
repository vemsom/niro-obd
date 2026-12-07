#pragma once

// Turning an assembled UDS payload into a number.
//
// This file is free of ESPHome and ESP-IDF includes on purpose: the same code
// that runs on the ESP32-C3 is compiled and exercised on a PC
// (tests/host/extract_tests.sh) against the real 62-byte e-Niro BMS response.
//
// Byte numbering is 1-based and refers to the *assembled* UDS payload, i.e. the
// concatenation of the ISO-TP frames, including the UDS header. For
// `22 01 01 09` the payload starts with 62 01 01 09, so byte 1 is 0x62 and the
// state of charge sits in byte 8. Indexing per CAN frame would point at the
// wrong bytes - see docs/CANBUS.md.

#include <cstdint>
#include <vector>

namespace isotp_tp {

/// One field in the payload: 1..4 bytes, big-endian, scaled and offset.
struct Field {
  /// 1-based byte position in the assembled payload.
  uint8_t start_byte{1};
  uint8_t byte_count{1};
  float scale{1.0f};
  float offset{0.0f};
  bool is_signed{false};
};

enum class Extract : uint8_t {
  OK = 0,
  /// The answer is shorter than the configured byte range.
  TOO_SHORT,
  /// The scaled value is not finite (NaN/inf).
  NOT_FINITE,
  /// The value fell outside the configured min/max.
  OUT_OF_RANGE,
};

const char *extract_name(Extract result);

struct Extraction {
  /// The measured field.
  Field primary{};
  /// Optional second field, multiplied with the first (e.g. V * A for power).
  Field second{};
  bool has_second{false};
  bool has_min{false};
  bool has_max{false};
  float min_value{0.0f};
  float max_value{0.0f};
};

/// Raw big-endian read of one field, scaled and offset: `raw * scale + offset`.
/// Returns false when the range does not fit in `payload` (or start_byte is 0).
bool read_field(const std::vector<uint8_t> &payload, const Field &field, float *out);

/// Applies `spec` to `payload`. On anything but Extract::OK the caller must
/// publish "unknown" - a value that does not fit is never clamped or guessed.
Extract extract_value(const std::vector<uint8_t> &payload, const Extraction &spec, float *out);

}  // namespace isotp_tp
