#include "isotp_extract.h"

#include <cmath>

namespace isotp_tp {

const char *extract_name(Extract result) {
  switch (result) {
    case Extract::OK:
      return "OK";
    case Extract::TOO_SHORT:
      return "answer too short for the configured byte range";
    case Extract::NOT_FINITE:
      return "value is not a finite number";
    case Extract::OUT_OF_RANGE:
      return "value outside the accepted range";
  }
  return "unknown extraction result";
}

bool read_field(const std::vector<uint8_t> &payload, const Field &field, float *out) {
  if (out == nullptr || field.start_byte == 0 || field.byte_count == 0 || field.byte_count > 4) {
    return false;
  }
  const size_t first = static_cast<size_t>(field.start_byte) - 1;
  const size_t needed = first + field.byte_count;
  if (payload.size() < needed) {
    return false;
  }

  int64_t raw = 0;
  for (uint8_t i = 0; i < field.byte_count; i++) {
    raw = (raw << 8) | payload[first + i];
  }
  if (field.is_signed) {
    const int bits = 8 * field.byte_count;
    if (bits < 64 && (raw & (int64_t{1} << (bits - 1))) != 0) {
      raw -= (int64_t{1} << bits);
    }
  }

  *out = static_cast<float>(raw) * field.scale + field.offset;
  return true;
}

Extract extract_value(const std::vector<uint8_t> &payload, const Extraction &spec, float *out) {
  float first = 0.0f;
  if (!read_field(payload, spec.primary, &first)) {
    return Extract::TOO_SHORT;
  }
  float value = first;
  if (spec.has_second) {
    float second = 0.0f;
    if (!read_field(payload, spec.second, &second)) {
      return Extract::TOO_SHORT;
    }
    value = first * second;
  }
  if (!std::isfinite(value)) {
    return Extract::NOT_FINITE;
  }
  if (spec.has_min && value < spec.min_value) {
    return Extract::OUT_OF_RANGE;
  }
  if (spec.has_max && value > spec.max_value) {
    return Extract::OUT_OF_RANGE;
  }
  if (out != nullptr) {
    *out = value;
  }
  return Extract::OK;
}

}  // namespace isotp_tp
