#pragma once

// A tiny cache for ISO-TP answers, shared by every sensor that reads the same
// data identifier.
//
// Seventeen fields come out of one `22 01 01 09` answer. Without a cache each
// sensor would run its own exchange every 10 s: seventeen requests to the same
// identifier and, while each one waits for its answer, a main loop that stands
// still. With the cache the first sensor of a cycle asks the ECU and the rest
// read the same bytes.
//
// The lifetime of an entry is chosen by the caller (a sensor passes its own
// update interval), so a slow group cannot serve stale data to a fast one.
// Failed exchanges are cached too - otherwise seventeen sensors would each sit
// out the timeout in turn.
//
// This file is free of ESPHome and ESP-IDF includes so that the cache can be
// exercised on a PC: tests/host/run_cache_tests.sh.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace isotp_tp {

struct CacheSlot {
  bool used{false};
  bool ok{false};
  uint32_t tx_id{0};
  uint32_t rx_id{0};
  std::vector<uint8_t> request{};
  std::vector<uint8_t> payload{};
  uint32_t stored_at_ms{0};
};

class ResponseCache {
 public:
  /// Four slots cover the three requests this dongle sends; a fourth request
  /// evicts the oldest entry.
  explicit ResponseCache(size_t slots = 4) : slots_(slots == 0 ? 1 : slots) {}

  /// The entry for this request if it is younger than `max_age_ms`, otherwise
  /// nullptr. `max_age_ms == 0` disables the cache for that call.
  /// Age is computed with unsigned subtraction, so it is correct across the
  /// millis() wrap.
  const CacheSlot *find(uint32_t tx_id, uint32_t rx_id, const std::vector<uint8_t> &request, uint32_t now_ms,
                        uint32_t max_age_ms) const;

  /// Stores an answer, or a failure, and starts its lifetime.
  void store(uint32_t tx_id, uint32_t rx_id, const std::vector<uint8_t> &request, bool ok,
             const std::vector<uint8_t> &payload, uint32_t now_ms);

  size_t size() const { return this->slots_.size(); }
  const CacheSlot &slot(size_t index) const { return this->slots_[index]; }

 private:
  std::vector<CacheSlot> slots_;
};

}  // namespace isotp_tp
