#!/usr/bin/env python3
"""Checks the ISO-TP sensors in niro-obd.yaml against the documented sources.

Two things are checked, and both are about the YAML rather than the C++:

1. Every `platform: isotp` sensor has the metadata the milestone requires:
   Swedish name, unit, device_class, state_class, accuracy_decimals and a
   polling interval from the schedule (10 s for the battery status, 60 s for
   battery health and the odometer).

2. Every byte offset decodes the real 62-byte e-Niro BMS answer to a value that
   makes physical sense. The decode is a separate implementation from the C++
   one in components/isotp/isotp_extract.cpp, and the expected values come from
   the trace itself: 362.2 V pack voltage, 0.0 A, 3.76 V extreme cells, 12.4 V
   auxiliary battery, 52.5 % state of charge. If a byte offset in the YAML is
   wrong, this fails - a byte offset that is merely plausible is not enough.

For `22 01 05 07` and `22 B0 02` there is no real capture yet. Those offsets are
compared with the position their expression has in the JejuSoul Torque CSV
(variable index + 3 = payload byte), so the YAML cannot drift away from the
source without this script noticing.

Run: python3 tests/host/spec_tests.py   (needs PyYAML, which ESPHome installs)
"""

from __future__ import annotations

import sys
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[2]
YAML_PATH = ROOT / "niro-obd.yaml"

# The real capture of `22 01 01 09` from a Kona/Niro EV, identical to
# kBmsStatusPayload in tests/host/isotp_tests.cpp and extract_tests.cpp.
BMS_STATUS = bytes(
    [
        0x62, 0x01, 0x01, 0xEF, 0xFB, 0xE7, 0xED, 0x69, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0E,
        0x26, 0x0D, 0x0C, 0x0D, 0x0D, 0x0D, 0x00, 0x00, 0x00, 0x34, 0xBC, 0x18, 0xBC, 0x56, 0x00, 0x00,
        0x7C, 0x00, 0x02, 0xDE, 0x80, 0x00, 0x02, 0xC9, 0x55, 0x00, 0x01, 0x19, 0xAF, 0x00, 0x01, 0x07,
        0xC3, 0x00, 0xEC, 0x65, 0x6F, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x0B, 0xB8,
    ]
)

# Expected value of every sensor read from BMS_STATUS, from the trace itself.
EXPECTED = {
    "soc": 52.5,
    "hv_v": 362.2,
    "hv_a": 0.0,
    "hv_w": 0.0,
    "hv_c_v_max": 3.76,
    "hv_c_v_min": 3.76,
    "hv_c_v_max_no": 24,
    "hv_c_v_min_no": 86,
    "hv_t_max": 13,
    "hv_t_min": 12,
    "hv_t_1": 13,
    "hv_t_2": 13,
    "hv_t_3": 13,
    "hv_t_4": 0,
    "hv_t_inlet": 52,
    "lv_v": 12.4,
    "kwh_charged": 7211.1,
}

# Poll schedule per data identifier.
SCHEDULE = {
    "22010109": 10,
    "22010507": 60,
    "22B002": 60,
}

# Sensors read from `22 01 05 07`: payload byte = Torque variable index + 3.
# Letters from 003_Kona&Niro_EV_BMS.csv in JejuSoul/OBD-PIDs-for-HKMC-EVs:
#   SOH                        ((z<<8)+aa)/10        -> z  = 26 -> byte 29, 2 bytes
#   SOC Display                af/2                  -> af = 32 -> byte 35
#   Minimum Deterioration      ((ac<<8)+ad)/10        -> ac = 29 -> byte 32, 2 bytes
#   Max Deterioration Cell No. ab                    -> ab = 28 -> byte 31
#   Min Deterioration Cell No. ae                    -> ae = 31 -> byte 34
HEALTH_OFFSETS = {
    "soh": (26 + 3, 2),
    "soc_d": (32 + 3, 1),
    "cell_deterioration_min": (29 + 3, 2),
    "cell_deterioration_max_no": (28 + 3, 1),
    "cell_deterioration_min_no": (31 + 3, 1),
}

# `22 B0 02`: no documented decoder agrees on this one, so the YAML follows the
# card/WiCAN [B5:B6] and the offset is flagged as unverified in docs/CANBUS.md.
ODOMETER_OFFSET = (5, 2)

REQUIRED_SENSORS = set(EXPECTED) | set(HEALTH_OFFSETS) | {"odometer"}


class Checker:
    def __init__(self) -> None:
        self.checks = 0
        self.failures = 0

    def check(self, condition: bool, what: str) -> None:
        self.checks += 1
        if not condition:
            self.failures += 1
            print(f"  FAIL: {what}")

    def equal(self, actual, expected, what: str) -> None:
        self.check(actual == expected, f"{what}: got {actual!r}, expected {expected!r}")


def load_config(path: Path) -> dict:
    """Reads the YAML, ignoring the !secret tags (their values do not matter)."""

    class IgnoreSecrets(yaml.SafeLoader):
        pass

    IgnoreSecrets.add_multi_constructor("!", lambda loader, suffix, node: "<secret>")
    with path.open(encoding="utf-8") as handle:
        return yaml.load(handle, Loader=IgnoreSecrets)  # noqa: S506 - trusted local file


def request_hex(sensor: dict) -> str:
    raw = sensor["request"]
    if isinstance(raw, str):
        return "".join(part.zfill(2) for part in raw.replace(",", " ").split()).upper()
    return "".join(f"{byte:02X}" for byte in raw)


def seconds(value) -> float | None:
    """`10s`, `1min`, `500ms` -> seconds. ESPHome's schema turns intervals into
    numbers, plain YAML leaves them as strings."""
    if isinstance(value, (int, float)):
        return float(value)
    if not isinstance(value, str):
        return None
    text = value.strip().lower()
    for suffix, factor in (("ms", 0.001), ("s", 1.0), ("min", 60.0), ("h", 3600.0)):
        if text.endswith(suffix):
            try:
                return float(text[: -len(suffix)]) * factor
            except ValueError:
                return None
    return None


def decode(payload: bytes, sensor: dict) -> float | None:
    """Independent re-implementation of the extraction in isotp_extract.cpp."""
    start = sensor["byte"]
    count = sensor.get("bytes", 1)
    scale = sensor.get("scale", 1.0)
    offset = sensor.get("offset", 0.0)
    signed = sensor.get("signed", False)

    if start < 1 or len(payload) < start - 1 + count:
        return None
    chunk = payload[start - 1 : start - 1 + count]
    value = int.from_bytes(chunk, "big", signed=signed) * scale + offset
    if "times" in sensor:
        other = dict(sensor["times"])
        other.setdefault("byte", start)
        other_start = other["byte"]
        other_count = other.get("bytes", 1)
        if len(payload) < other_start - 1 + other_count:
            return None
        other_value = int.from_bytes(
            payload[other_start - 1 : other_start - 1 + other_count],
            "big",
            signed=other.get("signed", False),
        ) * other.get("scale", 1.0) + other.get("offset", 0.0)
        value *= other_value

    minimum = sensor.get("min_value")
    maximum = sensor.get("max_value")
    if minimum is not None and value < minimum:
        return None
    if maximum is not None and value > maximum:
        return None
    return value


def main() -> int:
    config = load_config(YAML_PATH)
    sensors = [s for s in config.get("sensor", []) if s.get("platform") == "isotp"]
    by_id = {s.get("id"): s for s in sensors}
    c = Checker()

    print(f"ISO-TP sensors in {YAML_PATH.name}: {len(sensors)}")
    c.equal(set(by_id), REQUIRED_SENSORS, "sensor ids")

    groups: dict[str, list[dict]] = {}
    for sensor in sensors:
        sid = sensor.get("id", "?")
        request = request_hex(sensor)
        # The one rule that keeps the device read-only.
        c.equal(request[:2], "22", f"{sid}: request is a UDS 0x22 read")
        c.check(len(request) // 2 <= 7, f"{sid}: request fits in one ISO-TP single frame")

        # Metadata the milestone requires.
        name = sensor.get("name")
        c.check(isinstance(name, str) and name.strip() != "", f"{sid}: has a name")
        c.check(
            name is not None and name == name.strip() and not name.isupper(),
            f"{sid}: name is written as a normal name",
        )
        c.check(sensor.get("state_class") in {"measurement", "total_increasing"},
                f"{sid}: has a state_class for long-term statistics")
        c.check(sensor.get("accuracy_decimals") is not None, f"{sid}: has accuracy_decimals")
        if "device_class" in sensor:
            unit = sensor.get("unit_of_measurement")
            c.check(isinstance(unit, str) and unit != "",
                    f"{sid}: device_class {sensor['device_class']} comes with a unit")
        interval = seconds(sensor.get("update_interval"))
        c.equal(interval, float(SCHEDULE[request]), f"{sid}: poll interval")

        groups.setdefault(request, []).append(sensor)

    # One exchange per data identifier per cycle: everything in a group has to
    # share the same interval, and the first sensor of the cycle to run asks the
    # ECU while the rest read the same answer from the component's cache.
    for request, group in groups.items():
        c.check(len({s.get("update_interval") for s in group}) == 1,
                f"{request}: all sensors in the group share one update interval")
        c.check(len({(s.get("tx_id"), s.get("rx_id")) for s in group}) == 1,
                f"{request}: all sensors in the group share one CAN id pair")
        counters = [s for s in group if s.get("state_class") == "total_increasing"]
        c.check(all("soc" not in s.get("id", "") for s in counters),
                f"{request}: only counters are total_increasing")

    # Decoding the real trace.
    print("\n-- values from the real 62-byte BMS answer")
    for sid, expected in EXPECTED.items():
        sensor = by_id[sid]
        value = decode(BMS_STATUS, sensor)
        c.check(value is not None, f"{sid}: decodes to a value inside min_value/max_value")
        if value is not None:
            c.check(abs(value - expected) < 0.05, f"{sid}: {value} == {expected}")

    # Offsets that have no capture yet, checked against the documented source.
    print("\n-- offsets against the JejuSoul CSV")
    for sid, (byte, count) in HEALTH_OFFSETS.items():
        sensor = by_id[sid]
        c.equal((sensor["byte"], sensor.get("bytes", 1)), (byte, count), f"{sid}: byte and size")
        c.equal(request_hex(sensor), "22010507", f"{sid}: request")
    sensor = by_id["odometer"]
    c.equal((sensor["byte"], sensor.get("bytes", 1)), ODOMETER_OFFSET, "odometer: byte and size")
    c.equal(request_hex(sensor), "22B002", "odometer: request")
    c.equal((sensor["tx_id"], sensor["rx_id"]), (0x7C6, 0x7CE), "odometer: CAN id pair")

    # Plausibility of the trace itself, so a wrong trace cannot pass silently.
    print("\n-- the trace agrees with itself")
    pack = decode(BMS_STATUS, by_id["hv_v"])
    cell_high = decode(BMS_STATUS, by_id["hv_c_v_max"])
    cell_low = decode(BMS_STATUS, by_id["hv_c_v_min"])
    lv = decode(BMS_STATUS, by_id["lv_v"])
    c.check(None not in (pack, cell_high, cell_low, lv), "the trace decodes to numbers")
    if None not in (pack, cell_high, cell_low, lv):
        assert pack is not None and cell_high is not None and cell_low is not None and lv is not None
        c.check(pack / 98 > 3.5 and pack / 98 < cell_high,
                "pack voltage / 98 cells is below the highest cell")
        c.check(cell_low <= cell_high, "lowest cell voltage <= highest")
        c.check(cell_high < 4.25, "highest cell voltage is a real cell voltage")
        c.check(11.0 <= lv <= 14.6, "12 V battery in its real range")

    print(f"\n{c.checks} checks, {c.failures} failures")
    if c.failures:
        print("RESULT: FAILED")
        return 1
    print("RESULT: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
