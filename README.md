# niro-obd

A read-only OBD2 reader for a Kia e-Niro DE (model code SHP26G). An ESP32-C3
listens to the car's diagnostic CAN bus through a 3.3 V CAN transceiver, runs
ESPHome, and publishes the traction battery's numbers to Home Assistant: state of
charge, pack voltage, current and power, cell voltages, temperatures, battery
health, the 12 V battery and the odometer.

You buy the parts, wire them into an angled OBD2 plug, flash the firmware once
over USB-C and update it over the network from then on. The dongle is a
passenger on the bus, never a driver: it reads and it answers the transport
protocol, nothing else. See [Read-only by design](#read-only-by-design) for what
that means in bytes.

The project is a work in progress. Milestones 1-4 (ESPHome base, passive CAN
listening, the ISO-TP layer and every battery signal) are in this repository; the
dashboard and the deep sleep behaviour follow. Honest status for every step is in
[Status](#status).

## What it reports

| Sensor | Unit | How it is derived | Implemented |
|--------|------|-------------------|-------------|
| State of charge (SOC) | % | `B10/2` (payload byte 8, see note) | yes, milestone 3 |
| Pack voltage | V | `[B19:B20]/10` (payload byte 16-17) | yes, milestone 4 |
| Pack current | A | signed 16-bit at payload byte 14-15, `/10` | yes, milestone 4 |
| Pack power | kW | voltage times current, from the same answer | yes, milestone 4 |
| Cell voltage max / min | V | `B31/50` / `B34/50` (payload byte 27 / 29) | yes, milestone 4 |
| Cell number max / min | index | payload byte 28 / 30 | yes, milestone 4 |
| Cell temperature max / min | °C | payload byte 18 / 19 | yes, milestone 4 |
| Module temperatures 1-4 | °C | payload byte 20-23 | yes, milestone 4 |
| Inlet temperature | °C | payload byte 26 | yes, milestone 4 |
| 12 V battery | V | `B38*0.1` (payload byte 33) | yes, milestone 4 |
| Energy charged | counter, 0.1 steps | `([B49:B50]*65536+[B51:B52])/10` (payload byte 42-45) | yes, milestone 4 |
| State of health (SOH) | % | `[B34:B35]/10` (payload byte 29-30) | yes, milestone 4 |
| Display SOC | % | payload byte 35 | yes, milestone 4 |
| Weakest / strongest cell number | index | payload byte 31 / 34 | yes, milestone 4 |
| Odometer | counter | `[B5:B6]` (payload byte 5-6) | yes, milestone 4, offset unverified |

**Note on byte offsets.** The `B` numbers above are the ones used by the WiCAN
profile and by the JejuSoul CSV, and they are not offsets into the reassembled
UDS payload: WiCAN counts the ISO-TP PCI byte of every CAN frame (its
expression parser indexes the concatenated frames), the CSV skips the three-byte
`62 01 01` response header. The firmware works on the reassembled payload and
therefore addresses SOC as payload byte 8 (`scale: 0.5` in `niro-obd.yaml`);
`0x69` = 105 gives 52.5 %, which matches a real e-Niro trace.

The CSV letters are the reliable index: variable `a` is payload byte 4, so
`byte = letter index + 3` (`e` -> 8, `ad` -> 33, `am` -> 42). WiCAN's numbers
are not consistent with that mapping - the difference to the payload byte is -2
for SOC, -3 for voltage/current/temperature, -4 for the maximum cell voltage
and -5 for cell numbers and the 12 V battery - which is why every offset in the
firmware comes from the CSV and was then checked against a real capture.
[docs/CANBUS.md](docs/CANBUS.md#signalerna-i-payloaden) has the full
WiCAN / CSV / payload table, and `tests/host/spec_tests.py` fails if the YAML
drifts from it.

The offsets above refer to the byte positions of the UDS response; the full request
definitions, with the exact formulas and their source, are in
[Requesting the data](#requesting-the-data). This is what the car exposes; which
of the fields the firmware already publishes is a separate question, answered
under [Status](#status).

## How it fits together

```
 car OBD2 socket        dongle                                home network
 ───────────────        ─────────────────────────────────     ─────────────
 pin 6  CAN-H ─┐
 pin 14 CAN-L ─┴─► SN65HVD230 ──► ESP32-C3 (TWAI) ── Wi-Fi ──► ESPHome API
 pin 16 +12 V ──► fuse ─► TVS ─► buck 12→5 V ─► 5V pin            │
 pin 4/5 GND ────────────────────────────────┘                    ▼
                                                          Home Assistant
```

- **ESP32-C3** with the esp-idf framework, because the CAN controller (TWAI)
  needs it. The board definition is `esp32-c3-devkitm-1`: the C3 SuperMini has
  the same 4 MB flash layout and no board definition of its own.
- **SN65HVD230** is the physical layer. It runs from 3.3 V and accepts 3.3 V
  logic, so it connects to the C3 without level shifting.
- **ESPHome** holds everything: Wi-Fi, the encrypted API to Home Assistant, OTA
  updates, and (from milestone 3) an external component that implements ISO-TP.
  Sensor entities are declared in YAML and turn into Home Assistant entities
  automatically.
- **The car**: the battery management system answers UDS requests on `0x7E4`.
  Replies are longer than a CAN frame, which is the whole technical difficulty of
  this project - see [Why ISO-TP is required](#why-iso-tp-is-required).

## Parts

| Part | Notes |
|------|-------|
| ESP32-C3 SuperMini | Any C3 board with 4 MB flash works; the pin choices assume this one |
| SN65HVD230 CAN transceiver module | 3.3 V supply **and** 3.3 V logic. A 5 V-only transceiver needs level shifting on RX/TX |
| Angled OBD2 plug or extension cable | You solder to pins 4, 5, 6, 14, 16. An angled extension keeps the dongle out of the knee |
| 12 V to 5 V buck converter | At least 1 A, low quiescent current matters more than peak current |
| Fuse, 500 mA slow | On the permanently live +12 V pin |
| SMBJ24A TVS diode | Unidirectional, 24 V standoff |
| 10 kOhm resistor | Sets the transceiver to high-speed mode |

Wiring, pinout, current budget and sleep behaviour: [docs/HARDWARE.md](docs/HARDWARE.md).
Passive CAN listening, log format, Home Assistant entities and bench
verification: [docs/CANBUS.md](docs/CANBUS.md).

`can-sender.example.yaml` is a bench tool, not part of the dongle build: a
second ESP32 that sends test frames at 500 kbit/s in `NO_ACK` mode so the
listener can be verified without the car. Copy it to `can-sender.yaml`, fill in
the secrets and flash it on the bench node.

## Build and flash

```sh
cp secrets.yaml.example secrets.yaml   # fill in Wi-Fi, generate the API key and OTA password
esphome config niro-obd.yaml           # validates the YAML
esphome run niro-obd.yaml              # first flash over USB-C
```

`secrets.yaml` is git-ignored and must never be committed. It holds your Wi-Fi
credentials, the API encryption key and the OTA password; the repository only
contains `!secret` references and an example file.

The first flash has to go over USB because the device is not on the network yet.
After that, `esphome run` finds the device over the network and updates it over
the air. If the dongle cannot reach your Wi-Fi it falls back to its own access
point, so it can still be reached and re-flashed inside the car.

The C3's USB-C connector is wired straight to the chip's USB-JTAG pins; there is
no separate USB serial chip. That is why the logger in `niro-obd.yaml` runs on
`USB_SERIAL_JTAG` - with the default UART setting you get no log output at all.

## Requesting the data

### Addressing

| Item | Value |
|------|-------|
| Bus | Classic CAN, 500 kbit/s, 11-bit identifiers, ISO 15765-4, OBD2 pins 6 and 14 |
| Protocol | UDS (ISO 14229) over ISO-TP (ISO 15765-2) |
| Request ID, battery management system | `0x7E4` |
| Response ID, battery management system | `0x7EC` (request ID + 8) |
| Request ID, odometer | `0x7C6` |
| Response ID, odometer | `0x7CE` (request ID + 8) |
| Header setting for the BMS (ELM327 style) | `ATSH7E4` |
| Header setting for the odometer request | `ATSH7C6`, plus `ATFCSH7C6` for the flow-control frames |
| Timeout setting in the source profile | `ATST96` (96 units, 4 ms per unit in ELM327 terms) |

The identifiers come from the reference profile quoted in [Sources](#sources); on
an 11-bit UDS pair the responder is the request identifier plus 8.

### The three requests

Byte notation follows the source profile: `B10` is one byte, `[B19:B20]` is a
16-bit big-endian value (high byte first), and the offsets are given unchanged so
that they can be checked against the profile directly.

**Request 1 - battery status.** The profile stores the request as the hex string
`2201019`, i.e. it starts with the UDS service `0x22` (ReadDataByIdentifier).

| Field | Expression | Unit |
|-------|------------|------|
| `HV_A` | `(65536-([B17:B18]))/10` | A |
| `HV_V` | `[B19:B20]/10` | V |
| `HV_W` | `([B19:B20]/10)*((65536-([B17:B18]))/10)` | W |
| `HV_T_MAX` | `B21` | no scaling in the profile |
| `HV_T_MIN` | `B22` | no scaling in the profile |
| `HV_T_1` | `B23` | no scaling in the profile |
| `HV_T_2` | `B25` | no scaling in the profile |
| `HV_T_3` | `B26` | no scaling in the profile |
| `HV_T_4` | `B27` | no scaling in the profile |
| `HV_T_5` | `B28` | no scaling in the profile |
| `HV_C_V_MAX` | `B31/50` | V |
| `HV_C_V_MIN` | `B34/50` | V |
| `LV_V` | `B38*0.1` | V |
| `KWH_CHARGED` | `([B49:B50]*65536+[B51:B52])/10` | counter, 0.1 steps |
| `SOC` | `B10/2` | % |

The profile also defines `REGEN_MAX` (`[B11:B12]/100`), `POWER_MAX`
(`[B13:B14]/100`), `HV_T_I` (`B30`), `HV_C_V_MAX_NO` (`B33`) and `HV_C_V_MIN_NO`
(`B35`). They are not used here yet.

**Request 2 - battery health.** Profile string `2201057`.

| Field | Expression | Unit |
|-------|------------|------|
| `SOH` | `[B34:B35]/10` | % |
| `SOC_D` | `B41/2` | % |
| `HV_C_D_MIN` | `[B37:B38]/10` | V |
| `HV_C_D_MIN_NO` | `B39` | cell number |
| `HV_C_D_MAX_NO` | `B36` | cell number |

`HV_C_D_MIN` is named as a voltage in the WiCAN profile, but the CSV calls the
same field *Minimum Deterioration* and gives it a 0-100 % range. The firmware
publishes it as `Sämsta cellens degradering` in %, together with the number of
the weakest cell, because a deterioration percentage next to the cell number
explains a sudden loss of range better than the pack voltage alone. If the car
turns out to report volts there (3.6-4.2), only the unit and the scale in
`niro-obd.yaml` change.

`SOC_D` (`af/2` in the CSV, payload byte 35) is the display SOC and should sit
within a few percentage points of the BMS SOC; that is the check that settles
whether the offset is right. The WiCAN profile points at the neighbouring byte.

**Request 3 - odometer.** Profile string `22B002`, sent with the header set to
`0x7C6`.

| Field | Expression | Unit |
|-------|------------|------|
| `ODOMETER` | `[B5:B6]` | no scaling in the profile |

## Why ISO-TP is required

A classic CAN frame carries at most 8 data bytes. UDS therefore starts every
message with a protocol control byte, which leaves 7 bytes for payload in a
"single frame". The answer to the first request is several dozen bytes long, so
it cannot arrive in one frame. The transport layer (ISO-TP, ISO 15765-2) splits
it:

1. The tester sends the request as one single frame (PCI `0x0n`, `n` = payload
   length).
2. The ECU answers with a **first frame**: `0x1` followed by the total length and
   the first 6 payload bytes.
3. The tester answers with a **flow control** frame: clear to send, block size,
   minimum separation time.
4. The ECU sends **consecutive frames**, each starting with `0x2` and a 4-bit
   sequence number that wraps from `0xF` to `0x0`.
5. The tester concatenates the frames and only then applies the byte offsets
   above - an offset counted per CAN frame would point at the wrong byte.

This is why the firmware needs an external ESPHome component rather than a
`canbus` trigger: the ESPHome CAN bus support gives you frames, and ISO-TP needs
a small state machine on top of them, with per-request buffers, timeouts and
sequence checking. The flow control frame is also why the transceiver's
transmit pin is wired from milestone 3 on: without it the ECU never sends the
consecutive frames.

## Read-only by design

Everything below is a hard rule, not a preference.

- Only two things are ever transmitted: UDS `0x22` (ReadDataByIdentifier)
  requests, and ISO-TP flow control frames. Both are constructed inside
  `components/isotp`, and the transport refuses any request whose first byte is
  not `0x22` before a single frame reaches the bus
  (`isotp_tp::Link::start`, tested in `tests/host/isotp_tests.cpp`). The Python
  schema refuses the same thing at config time.
- **Requests are single frames only.** The component cannot emit an ISO-TP first
  frame or consecutive frames towards the car, because it refuses requests
  longer than seven bytes.
- **Forbidden services:** `0x2E` (WriteDataByIdentifier), `0x31` (RoutineControl),
  `0x10` (DiagnosticSessionControl), and anything else that writes a value,
  starts a routine or changes session or state. None of them exist in the code.
- **The CAN controller runs in `NORMAL` mode from milestone 3**, because ISO-TP
  flow control cannot be sent from a listen-only controller. The read-only
  guarantee therefore comes from the code above, not from the controller mode.
- The transmit pin is wired in milestone 3. Before that the transceiver's `D`
  (transmit data) pin was left physically unconnected, which made every
  transmit attempt impossible rather than merely unlikely.
- The transceiver's `Rs` pin is set for high-speed mode, but it is not a
  listen-only pin: on this part, real read-only protection comes from the code
  and from the unconnected transmit line in milestones 1-2.

## Power and electrical safety

- **Fuse** 500 mA slow on pin 16. It protects the cable and the dongle, not the
  car, and keeps a fault in the dongle from pulling the permanently live socket
  down.
- **TVS diode** (SMBJ24A, unidirectional) between +12 V and ground, before the
  buck, cathode towards +12 V. It absorbs load dumps and inductive spikes.
- **Buck** 12 V to 5 V, at least 1 A, low quiescent current. Feed the board's
  `5V` pin; **never** put 5 V on the `3V3` pin, which back-feeds the on-board
  regulator.
- **Deep sleep** when the bus goes quiet (5 minutes proposed) and wake on CAN
  activity through `GPIO4`, which is one of the few pins that can wake a C3.
  Target: under 1 mA asleep. 1 mA costs about 0.7 Ah per month.
- One **star ground** point; all logic runs at 3.3 V.
- **No 120 Ohm terminator in the dongle** unless you measure about 120 Ohm
  between pins 6 and 14 with the ignition off. A healthy bus measures about
  60 Ohm, because the car already terminates both ends.

The full wiring diagram, the current budget per state and the sleep sequence are
in [docs/HARDWARE.md](docs/HARDWARE.md).

## Status

Statuses refer to code in this repository and to the hardware it has actually
run on. Nothing has been verified in a car yet.

| # | Milestone | Status |
|---|-----------|--------|
| 1 | ESPHome on the ESP32-C3: Wi-Fi, encrypted API, OTA, no CAN at all | **Delivered in code.** `esphome config` validates and the firmware compiles (ESPHome 2026.11, esp-idf 5.5, flash 45.5 %, RAM 31.5 %). Boot, Wi-Fi join, discovery in Home Assistant and OTA are **not** verified on hardware yet - no board has been on the bench. |
| 2 | Passive listening at 500 kbit/s, frame logging, frames-per-second sensor | **Delivered in code.** TWAI runs in `LISTENONLY` at 500 kbit/s with a wildcard `on_frame` trigger, rate-limited logging and health sensors (frames/s, total, TX/RX error counters, bus-off, last frame). `esphome config` validates and the firmware compiles (flash 46.5 %, RAM 31.7 %). No frame has been received from a car yet: there is no board and no car on the bench, see [docs/CANBUS.md](docs/CANBUS.md) for the bench procedure. |
| 3 | ISO-TP component and SOC from the first request | **Delivered in code.** `components/isotp` implements the receive side of ISO 15765-2 (single frame, first frame, consecutive frames with a rolling sequence number, flow control with configurable block size and STmin, separate first/consecutive frame timeouts, padding 0x00/0xAA) and publishes `Batteri SOC` every 10 s from `22 01 01 09`. The transport is plain C++ and is exercised on the host by `tests/host/run_isotp_tests.sh` against a simulated ECU, including the real 62-byte e-Niro response. `esphome config` validates and the firmware compiles (flash 47.0 %, RAM 31.8 %). **Not verified in a car:** no request has been answered by a real BMS yet, so the ±2 percentage-point agreement with the car's own display is still open. |
| 4 | Remaining signals: 12 V battery, temperatures, cell voltages, SOH, odometer | **Delivered in code.** `components/isotp` now publishes 23 entities from three requests: `22 01 01 09` (17 fields, every 10 s), `22 01 05 07` (SOH, display SOC, deterioration, cell numbers, every 60 s) and `22 B0 02` on `0x7C6` -> `0x7CE` (odometer, every 60 s). Every numeric sensor carries `state_class`, a `device_class`, a unit and Swedish names; the two counters (energy charged, odometer) use `total_increasing` so statistics work. The sensors of a group share one exchange per cycle through a cache, so 17 fields cost one request every 10 s instead of 17. Byte offsets come from the JejuSoul CSV (`letter index + 3`) and every `22 01 01 09` field is checked against the real 62-byte trace (362.2 V, 3.76 V cells, 12.4 V, 52.5 %); host tests: `run_isotp_tests.sh`, `run_extract_tests.sh`, `run_cache_tests.sh`, `spec_tests.py`. `esphome config` validates and the firmware compiles (flash 47.4 %, RAM 32.7 %). **Not verified in a car:** the battery-health offsets and the odometer offset have no capture behind them, see [docs/CANBUS.md](docs/CANBUS.md). |
| 5 | Home Assistant entities with `state_class` so long-term statistics are kept, plus a dashboard view | **Partly done in milestone 4:** the entities, `state_class` and statistics support are in place. The dashboard view is **planned**. |

A milestone is only marked delivered when the code is in this repository and
builds; it is only marked verified when it has run against the car.

## Sources

- `vehicle_profiles/kia/niro-ev.json` in
  [meatpiHQ/wican-fw](https://github.com/meatpiHQ/wican-fw) - origin of every
  request, byte offset and formula above, and of the header and timeout
  settings.
- ISO 15765-2 (ISO-TP transport), ISO 14229 (UDS services) and ISO 15765-4
  (500 kbit/s diagnostic CAN).
- The byte offsets come from a third-party profile and are **not yet confirmed
  against this car**. Treat the first reading of each request as a test: check
  that the values are plausible before wiring them into a dashboard.

The formulas are specific to this model. Other Kias and Hyundais share the same
request identifiers in many cases, but the offsets must not be assumed to carry
over.

## License

MIT, see [LICENSE](LICENSE).
