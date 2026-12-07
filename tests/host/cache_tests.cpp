// Host tests for the ISO-TP answer cache (components/isotp/isotp_cache.*).
//
// The point of the cache is that seventeen sensors reading the same data
// identifier cost one exchange per cycle instead of seventeen. That claim is
// only worth anything if it is exercised, so this file simulates whole poll
// cycles with the same intervals as niro-obd.yaml: 17 sensors every 10 s, 5
// sensors every 60 s, 1 sensor every 60 s, each staggered the way ESPHome's
// scheduler staggers them (a random offset inside the first half of the
// interval).
//
// Build and run: tests/host/run_cache_tests.sh

#include "../../components/isotp/isotp_cache.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace isotp_tp;

namespace {

int g_checks = 0;
int g_failures = 0;

void check(bool condition, const char *what, int line) {
  g_checks++;
  if (!condition) {
    g_failures++;
    printf("  FAIL line %d: %s\n", line, what);
  }
}

#define CHECK(cond) check((cond), #cond, __LINE__)

const std::vector<uint8_t> kBmsStatus = {0x22, 0x01, 0x01, 0x09};
const std::vector<uint8_t> kHealth = {0x22, 0x01, 0x05, 0x07};
const std::vector<uint8_t> kOdometer = {0x22, 0xB0, 0x02};
const std::vector<uint8_t> kAnswer = {0x62, 0x01, 0x01, 0xEF};

/// One sensor in the simulation: which request it reads, its interval and the
/// scheduler offset that spreads it out.
struct Sensor {
  const std::vector<uint8_t> *request;
  uint32_t tx_id;
  uint32_t rx_id;
  uint32_t interval_ms;
  uint32_t offset_ms;
};

struct Result {
  int exchanges = 0;
  int hits = 0;
};

/// Runs `duration_ms` of polling and counts how often the cache misses.
Result simulate(const std::vector<Sensor> &sensors, uint32_t duration_ms) {
  ResponseCache cache{4};
  Result result;
  // next execution per sensor, with the scheduler's random start offset.
  std::vector<uint32_t> next;
  for (const auto &sensor : sensors) {
    next.push_back(sensor.offset_ms);
  }
  for (uint32_t now = 0; now < duration_ms; now++) {
    for (size_t i = 0; i < sensors.size(); i++) {
      if (now != next[i]) {
        continue;
      }
      next[i] += sensors[i].interval_ms;
      const auto &request = *sensors[i].request;
      if (cache.find(sensors[i].tx_id, sensors[i].rx_id, request, now, sensors[i].interval_ms) != nullptr) {
        result.hits++;
      } else {
        result.exchanges++;  // this is where the component would talk to the ECU
        cache.store(sensors[i].tx_id, sensors[i].rx_id, request, true, kAnswer, now);
      }
    }
  }
  return result;
}

constexpr uint32_t kStatusTx = 0x7E4;
constexpr uint32_t kStatusRx = 0x7EC;

std::vector<Sensor> battery_status_group(uint32_t interval_ms) {
  // 17 sensors, staggered over the first half of the interval like ESPHome's
  // Scheduler does (calculate_interval_offset_: random in [0, min(delay/2, 5 s))).
  std::vector<Sensor> sensors;
  for (int i = 0; i < 17; i++) {
    sensors.push_back(Sensor{&kBmsStatus, kStatusTx, kStatusRx, interval_ms,
                             static_cast<uint32_t>(i) * (interval_ms / 2) / 17});
  }
  return sensors;
}

void test_one_exchange_per_cycle() {
  printf("\n-- 17 sensors, 10 s interval, staggered\n");
  const auto sensors = battery_status_group(10000);
  // 120 s of polling: one exchange per cycle, so 12 (plus the initial one).
  const Result result = simulate(sensors, 120000);
  CHECK(result.exchanges == 12);
  CHECK(result.hits == 17 * 12 - 12);
  CHECK(result.hits + result.exchanges == 17 * 12);
}

void test_all_sensors_at_the_same_time() {
  printf("\n-- 17 sensors firing in the same millisecond\n");
  std::vector<Sensor> sensors;
  for (int i = 0; i < 17; i++) {
    sensors.push_back(Sensor{&kBmsStatus, kStatusTx, kStatusRx, 10000, 0});
  }
  const Result result = simulate(sensors, 100000);
  CHECK(result.exchanges == 10);
  CHECK(result.hits == 17 * 10 - 10);
}

void test_groups_do_not_share() {
  printf("\n-- three groups, three intervals\n");
  std::vector<Sensor> sensors = battery_status_group(10000);
  for (int i = 0; i < 5; i++) {
    sensors.push_back(Sensor{&kHealth, kStatusTx, kStatusRx, 60000, static_cast<uint32_t>(i) * 6000});
  }
  sensors.push_back(Sensor{&kOdometer, 0x7C6, 0x7CE, 60000, 3000});
  const Result result = simulate(sensors, 180000);
  // 18 cycles of the status group, 3 of each minute group.
  CHECK(result.exchanges == 18 + 3 + 3);
}

void test_staleness_and_failures() {
  printf("\n-- the entry ages out, and failures are cached\n");
  ResponseCache cache{4};
  CHECK(cache.find(0x7E4, 0x7EC, kBmsStatus, 0, 10000) == nullptr);  // nothing stored yet
  cache.store(0x7E4, 0x7EC, kBmsStatus, true, kAnswer, 1000);
  CHECK(cache.find(0x7E4, 0x7EC, kBmsStatus, 1000, 10000) != nullptr);
  CHECK(cache.find(0x7E4, 0x7EC, kBmsStatus, 10999, 10000) != nullptr);   // 9.999 s old
  CHECK(cache.find(0x7E4, 0x7EC, kBmsStatus, 11000, 10000) == nullptr);   // 10 s old
  CHECK(cache.find(0x7E4, 0x7EC, kBmsStatus, 1000, 0) == nullptr);        // cache disabled
  // Another request or another CAN id is a different entry.
  CHECK(cache.find(0x7E4, 0x7EC, kHealth, 1000, 10000) == nullptr);
  CHECK(cache.find(0x7C6, 0x7CE, kBmsStatus, 1000, 10000) == nullptr);
  // A failure is returned as such instead of being retried per sensor.
  cache.store(0x7E4, 0x7EC, kBmsStatus, false, {}, 12000);
  const CacheSlot *failed = cache.find(0x7E4, 0x7EC, kBmsStatus, 12500, 10000);
  CHECK(failed != nullptr && !failed->ok);
}

void test_millis_wrap() {
  printf("\n-- across the millis() wrap\n");
  ResponseCache cache{4};
  const uint32_t before_wrap = 0xFFFFFFC0u;  // 64 ms before millis() wraps
  cache.store(0x7E4, 0x7EC, kBmsStatus, true, kAnswer, before_wrap);
  CHECK(cache.find(0x7E4, 0x7EC, kBmsStatus, before_wrap + 100, 10000) != nullptr);
  const uint32_t after_wrap = before_wrap + 100;
  CHECK(after_wrap < before_wrap);
  CHECK(cache.find(0x7E4, 0x7EC, kBmsStatus, before_wrap + 9999, 10000) != nullptr);
  CHECK(cache.find(0x7E4, 0x7EC, kBmsStatus, before_wrap + 10000, 10000) == nullptr);
}

void test_eviction() {
  printf("\n-- a fifth request evicts the oldest slot\n");
  ResponseCache cache{4};
  const std::vector<std::vector<uint8_t>> requests = {
      {0x22, 0x01, 0x01, 0x09}, {0x22, 0x01, 0x05, 0x07}, {0x22, 0xB0, 0x02}, {0x22, 0x01, 0x02}, {0x22, 0x01, 0x03}};
  for (size_t i = 0; i < requests.size(); i++) {
    cache.store(0x7E4, 0x7EC, requests[i], true, kAnswer, 1000 + static_cast<uint32_t>(i));
  }
  CHECK(cache.size() == 4);
  // The first request is the oldest and is gone; the last four are there.
  CHECK(cache.find(0x7E4, 0x7EC, requests[0], 1010, 10000) == nullptr);
  for (size_t i = 1; i < requests.size(); i++) {
    CHECK(cache.find(0x7E4, 0x7EC, requests[i], 1010, 10000) != nullptr);
  }
}

}  // namespace

int main() {
  printf("ISO-TP response cache tests\n");
  test_one_exchange_per_cycle();
  test_all_sensors_at_the_same_time();
  test_groups_do_not_share();
  test_staleness_and_failures();
  test_millis_wrap();
  test_eviction();

  printf("\n%d checks, %d failures\n", g_checks, g_failures);
  if (g_failures == 0) {
    printf("RESULT: OK\n");
    return 0;
  }
  printf("RESULT: FAILED\n");
  return 1;
}
