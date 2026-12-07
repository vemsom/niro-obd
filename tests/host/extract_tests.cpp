// Host tests for the payload extraction (components/isotp/isotp_extract.*).
//
// The very same C++ that the ESP32 runs is compiled here with g++ and fed the
// real 62-byte e-Niro BMS response. The specs below mirror niro-obd.yaml; if a
// byte offset in the YAML drifts from this file, tests/host/spec_tests.py
// fails, because it reads the YAML and decodes the same trace independently.
//
// Build and run: tests/host/run_extract_tests.sh

#include "../../components/isotp/isotp_extract.h"

#include <cmath>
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

/// Real capture of a Kona/Niro EV BMS answering `22 01 01 09`: 62 payload
/// bytes, SOC 52.5 %, 362.2 V, 0.0 A, 12.4 V auxiliary battery.
const std::vector<uint8_t> kBmsStatusPayload = {
    0x62, 0x01, 0x01, 0xEF, 0xFB, 0xE7, 0xED, 0x69, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0E,
    0x26, 0x0D, 0x0C, 0x0D, 0x0D, 0x0D, 0x00, 0x00, 0x00, 0x34, 0xBC, 0x18, 0xBC, 0x56, 0x00, 0x00,
    0x7C, 0x00, 0x02, 0xDE, 0x80, 0x00, 0x02, 0xC9, 0x55, 0x00, 0x01, 0x19, 0xAF, 0x00, 0x01, 0x07,
    0xC3, 0x00, 0xEC, 0x65, 0x6F, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x0B, 0xB8};

/// Builds the spec the way niro-obd.yaml does.
Extraction spec(uint8_t byte, uint8_t count, float scale, bool is_signed, float min_value, float max_value) {
  Extraction s{};
  s.primary.start_byte = byte;
  s.primary.byte_count = count;
  s.primary.scale = scale;
  s.primary.is_signed = is_signed;
  s.has_min = true;
  s.min_value = min_value;
  s.has_max = true;
  s.max_value = max_value;
  return s;
}

bool near(float a, float b, float tolerance = 0.001f) { return std::fabs(a - b) <= tolerance; }

/// Extracts and asserts OK + value.
void expect_value(const std::vector<uint8_t> &payload, const Extraction &s, float expected, const char *name,
                  int line) {
  float value = 0.0f;
  const Extract result = extract_value(payload, s, &value);
  g_checks++;
  if (result != Extract::OK || !near(value, expected)) {
    g_failures++;
    printf("  FAIL line %d: %s -> %s %.3f (expected %.3f)\n", line, name, extract_name(result), value, expected);
  }
}

#define EXPECT(payload, s, expected, name) expect_value((payload), (s), (expected), (name), __LINE__)

void test_battery_status_fields() {
  printf("\n-- real 62-byte BMS status payload, one field at a time\n");

  // The four header bytes are part of the payload: byte 1 = 0x62.
  CHECK(kBmsStatusPayload.size() == 62);
  EXPECT(kBmsStatusPayload, spec(8, 1, 0.5f, false, 0.5f, 100.5f), 52.5f, "SOC");
  EXPECT(kBmsStatusPayload, spec(16, 2, 0.1f, false, 200.0f, 480.0f), 362.2f, "HV_V");
  EXPECT(kBmsStatusPayload, spec(14, 2, 0.1f, true, -350.0f, 350.0f), 0.0f, "HV_A");
  EXPECT(kBmsStatusPayload, spec(18, 1, 1.0f, true, -40.0f, 80.0f), 13.0f, "HV_T_MAX");
  EXPECT(kBmsStatusPayload, spec(19, 1, 1.0f, true, -40.0f, 80.0f), 12.0f, "HV_T_MIN");
  EXPECT(kBmsStatusPayload, spec(20, 1, 1.0f, true, -40.0f, 80.0f), 13.0f, "HV_T_1");
  EXPECT(kBmsStatusPayload, spec(21, 1, 1.0f, true, -40.0f, 80.0f), 13.0f, "HV_T_2");
  EXPECT(kBmsStatusPayload, spec(22, 1, 1.0f, true, -40.0f, 80.0f), 13.0f, "HV_T_3");
  EXPECT(kBmsStatusPayload, spec(23, 1, 1.0f, true, -40.0f, 80.0f), 0.0f, "HV_T_4");
  EXPECT(kBmsStatusPayload, spec(26, 1, 1.0f, true, -40.0f, 80.0f), 52.0f, "HV_T inlet");
  EXPECT(kBmsStatusPayload, spec(27, 1, 0.02f, false, 2.5f, 4.5f), 3.76f, "HV_C_V_MAX");
  EXPECT(kBmsStatusPayload, spec(28, 1, 1.0f, false, 1.0f, 99.0f), 24.0f, "HV_C_V_MAX_NO");
  EXPECT(kBmsStatusPayload, spec(29, 1, 0.02f, false, 2.5f, 4.5f), 3.76f, "HV_C_V_MIN");
  EXPECT(kBmsStatusPayload, spec(30, 1, 1.0f, false, 1.0f, 99.0f), 86.0f, "HV_C_V_MIN_NO");
  EXPECT(kBmsStatusPayload, spec(33, 1, 0.1f, false, 1.0f, 16.0f), 12.4f, "LV_V");
  EXPECT(kBmsStatusPayload, spec(42, 4, 0.1f, false, 0.0f, 500000.0f), 7211.1f, "KWH_CHARGED");

  // The pack voltage has to agree with the cell voltages it is built from:
  // 362.2 V over 98 cells is 3.696 V average, and the extremes are 3.76 V.
  // A wrong offset would break that relationship, which is why the trace is
  // the anchor for every byte in niro-obd.yaml.
  float hv_v = 0.0f;
  float cell_max = 0.0f;
  CHECK(extract_value(kBmsStatusPayload, spec(16, 2, 0.1f, false, 200.0f, 480.0f), &hv_v) == Extract::OK);
  CHECK(extract_value(kBmsStatusPayload, spec(27, 1, 0.02f, false, 2.5f, 4.5f), &cell_max) == Extract::OK);
  CHECK(hv_v / 98.0f > 3.5f && hv_v / 98.0f < cell_max);
  CHECK(cell_max > 3.6f && cell_max < 4.2f);
}

void test_power() {
  printf("\n-- power = voltage x current from the same answer\n");
  Extraction power = spec(16, 2, 0.1f, false, -200.0f, 200.0f);
  power.has_second = true;
  power.second.start_byte = 14;
  power.second.byte_count = 2;
  power.second.scale = 0.0001f;
  power.second.is_signed = true;
  EXPECT(kBmsStatusPayload, power, 0.0f, "HV_W, parked (0 A)");

  // 400 V x 100 A = 40 kW discharge, 400 V x -100 A = -40 kW charge.
  std::vector<uint8_t> payload = kBmsStatusPayload;
  payload[15] = 0x0F;  // HV_V high byte, byte 16 -> 0x0FA0 = 4000 -> 400.0 V
  payload[16] = 0xA0;
  payload[13] = 0x03;  // HV_A, byte 14-15 -> 0x03E8 = 1000 -> 100.0 A
  payload[14] = 0xE8;
  EXPECT(payload, power, 40.0f, "HV_W discharge");
  payload[13] = 0xFC;  // 0xFC18 = -1000 -> -100.0 A
  payload[14] = 0x18;
  EXPECT(payload, power, -40.0f, "HV_W charge");
}

void test_signed_temperatures() {
  printf("\n-- signed fields\n");
  std::vector<uint8_t> payload = kBmsStatusPayload;
  payload[17] = 0xF6;  // byte 18: -10 C
  EXPECT(payload, spec(18, 1, 1.0f, true, -40.0f, 80.0f), -10.0f, "HV_T_MAX -10 C");
  // The same byte read unsigned would be 246 and must be rejected as out of
  // range instead of published as a real temperature.
  float value = 0.0f;
  CHECK(extract_value(payload, spec(18, 1, 1.0f, false, -40.0f, 80.0f), &value) == Extract::OUT_OF_RANGE);
  // A signed two-byte current of -1000 is -100.0 A, not 6543.6 A.
  payload[13] = 0xFC;
  payload[14] = 0x18;
  EXPECT(payload, spec(14, 2, 0.1f, true, -350.0f, 350.0f), -100.0f, "HV_A charge");
  CHECK(extract_value(payload, spec(14, 2, 0.1f, false, -350.0f, 350.0f), &value) == Extract::OUT_OF_RANGE);
}

void test_rejections() {
  printf("\n-- nothing is ever guessed\n");
  float value = 0.0f;
  // Byte range beyond the end of the answer.
  CHECK(extract_value(kBmsStatusPayload, spec(63, 1, 1.0f, false, -1000.0f, 1000.0f), &value) ==
        Extract::TOO_SHORT);
  CHECK(extract_value(kBmsStatusPayload, spec(61, 4, 1.0f, false, -1000.0f, 1000.0f), &value) ==
        Extract::TOO_SHORT);
  // Empty answer: the caller publishes unknown.
  const std::vector<uint8_t> empty;
  CHECK(extract_value(empty, spec(1, 1, 1.0f, false, -1000.0f, 1000.0f), &value) == Extract::TOO_SHORT);
  // start_byte 0 is invalid (bytes are 1-based).
  Extraction zero = spec(0, 1, 1.0f, false, -1000.0f, 1000.0f);
  CHECK(extract_value(kBmsStatusPayload, zero, &value) == Extract::TOO_SHORT);
  // A 0,0 % SOC read is a bad read, not a real 0.
  std::vector<uint8_t> payload = kBmsStatusPayload;
  payload[7] = 0x00;
  CHECK(extract_value(payload, spec(8, 1, 0.5f, false, 0.5f, 100.5f), &value) == Extract::OUT_OF_RANGE);
  // 0xFFFF as an unsigned 2-byte voltage is 6553.5 V, far outside 200-480.
  payload[15] = 0xFF;
  payload[16] = 0xFF;
  CHECK(extract_value(payload, spec(16, 2, 0.1f, false, 200.0f, 480.0f), &value) == Extract::OUT_OF_RANGE);
}

void test_battery_health_specs() {
  // No real 0x220105 answer exists in the documented trace, so these are the
  // offsets from the JejuSoul CSV (variable index + 3 = payload byte) applied to
  // a synthetic answer. The numbers are placeholders; what is tested is the
  // arithmetic, not the car.
  printf("\n-- battery health (22 01 05 07), synthetic answer\n");
  std::vector<uint8_t> payload(40, 0x00);
  payload[0] = 0x62;
  payload[1] = 0x01;
  payload[2] = 0x05;
  payload[28] = 0x03;  // byte 29-30: 0x03DE = 990 -> 99.0 %
  payload[29] = 0xDE;
  payload[34] = 0x69;  // byte 35: 105 -> 52.5 %
  payload[31] = 0x00;  // byte 32-33: 0x0023 = 35 -> 3.5 %
  payload[32] = 0x23;
  payload[30] = 0x37;  // byte 31: cell 55
  payload[33] = 0x0C;  // byte 34: cell 12
  EXPECT(payload, spec(29, 2, 0.1f, false, 0.0f, 100.0f), 99.0f, "SOH");
  EXPECT(payload, spec(35, 1, 0.5f, false, 0.5f, 100.5f), 52.5f, "SOC display");
  EXPECT(payload, spec(32, 2, 0.1f, false, 0.0f, 100.0f), 3.5f, "deterioration");
  EXPECT(payload, spec(31, 1, 1.0f, false, 1.0f, 99.0f), 55.0f, "deterioration cell max");
  EXPECT(payload, spec(34, 1, 1.0f, false, 1.0f, 99.0f), 12.0f, "deterioration cell min");
}

void test_odometer_spec() {
  printf("\n-- odometer (22 B0 02), synthetic answer\n");
  std::vector<uint8_t> payload = {0x62, 0xB0, 0x02, 0x00, 0xAF, 0xC8, 0x00, 0x00};
  // 0xAFC8 = 45000 km.
  EXPECT(payload, spec(5, 2, 1.0f, false, 0.0f, 1500000.0f), 45000.0f, "odometer");
  // A single-frame answer of only four bytes cannot hold byte 5: unknown.
  const std::vector<uint8_t> short_answer = {0x62, 0xB0, 0x02, 0x01};
  float value = 0.0f;
  CHECK(extract_value(short_answer, spec(5, 2, 1.0f, false, 0.0f, 1500000.0f), &value) == Extract::TOO_SHORT);
}

void test_field_reads() {
  printf("\n-- raw field reads\n");
  float value = 0.0f;
  Field one{};
  one.start_byte = 1;
  CHECK(read_field(kBmsStatusPayload, one, &value) && near(value, 0x62));
  Field two{};
  two.start_byte = 16;
  two.byte_count = 2;
  two.scale = 0.1f;
  two.offset = 1.0f;
  CHECK(read_field(kBmsStatusPayload, two, &value) && near(value, 363.2f));
  CHECK(!read_field(kBmsStatusPayload, Field{0, 1, 1.0f, 0.0f, false}, &value));
  Field too_wide{};
  too_wide.start_byte = 1;
  too_wide.byte_count = 5;
  CHECK(!read_field(kBmsStatusPayload, too_wide, &value));  // 1..4 bytes only
}

}  // namespace

int main() {
  printf("ISO-TP payload extraction tests\n");
  test_battery_status_fields();
  test_power();
  test_signed_temperatures();
  test_rejections();
  test_battery_health_specs();
  test_odometer_spec();
  test_field_reads();

  printf("\n%d checks, %d failures\n", g_checks, g_failures);
  if (g_failures == 0) {
    printf("RESULT: OK\n");
    return 0;
  }
  printf("RESULT: FAILED\n");
  return 1;
}
