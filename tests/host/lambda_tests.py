#!/usr/bin/env python3
"""Kör YAML-lambdorna i niro-obd.yaml på värddatorn.

Lambdakoden *extraheras ur YAML-filen* i stället för att kopieras hit, så det
som testas är exakt den text som ESPHome kompilerar in. Syftet är att fånga
formaterings- och räknarlogik på bänken (där det går att felsöka) i stället för
i bilen: frame-format, DLC 0, taktbegränsning, millis()-wrap, buffertlängder,
trigger-maskens semantik och frames/s-deltat.

Kräver bara g++ och python3 — ingen ESP32, inget ESPHome.

    python3 tests/host/lambda_tests.py
"""
import pathlib
import re
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parents[2]
YAML = REPO / "niro-obd.yaml"


def _block_after(lines, start, marker_desc):
    out, indent = [], None
    for line in lines[start + 1:]:
        if indent is None:
            m = re.match(r"^(\s*)(?:- )?lambda: \|-$", line)
            if m:
                indent = len(m.group(1)) + 2
            continue
        if not line.strip():
            out.append("")
            continue
        if (len(line) - len(line.lstrip())) < indent:
            break
        out.append(line[indent:])
    if not out:
        sys.exit(f"hittade ingen lambda för {marker_desc}")
    return "\n".join(out)


def lambda_after(marker: str) -> str:
    """Första lambdan efter raden som innehåller `marker`."""
    lines = YAML.read_text().splitlines()
    start = next((i for i, l in enumerate(lines) if marker in l), None)
    if start is None:
        sys.exit(f"hittade inte {marker!r} i {YAML.name}")
    return _block_after(lines, start, marker)


def on_frame_lambda() -> str:
    """Lambdan under canbus.on_frame[0].then."""
    lines = YAML.read_text().splitlines()
    start = next((i for i, l in enumerate(lines) if "on_frame:" in l), None)
    if start is None:
        sys.exit("hittade inget on_frame i YAML")
    return _block_after(lines, start, "on_frame")


FRAME_HARNESS = r"""
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

static uint32_t millis_value = 0;
static uint32_t millis() { return millis_value; }

struct Globals {
  uint32_t can_frames_total = 0;
  uint32_t can_frames_prev_total = 0;
  uint32_t can_log_next_ms = 0;
  std::string can_last_frame_text = "ingen frame mottagen";
} globals;

static std::vector<std::string> log_output;

#define id(name) globals.name
#define ESP_LOGI(tag, ...)                                        \
  do {                                                            \
    char _buf[160];                                               \
    snprintf(_buf, sizeof(_buf), __VA_ARGS__);                    \
    log_output.push_back(std::string("[I][") + tag + "] " + _buf); \
  } while (0)

static void on_frame(const std::vector<uint8_t> &x, uint32_t can_id) {
%LAMBDA%
}

static void feed(const std::vector<uint8_t> &data, uint32_t can_id, uint32_t t_ms) {
  millis_value = t_ms;
  on_frame(data, can_id);
}

int main() {
  int failures = 0;

  // 1. Åtta databajter: id, DLC, hex och tidsstämpel.
  feed({0xF1, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3C}, 0x1A0, 0);
  printf("1) %s\n", log_output.back().c_str());
  if (log_output.back() != "[I][can] 0x1A0 dlc=8 [F1 00 00 00 00 00 00 3C] t=0 ms")
    failures++;

  // 2. DLC 0 får inte ge skräp i hakparentesen (efter taktfönstret).
  feed({}, 0x7FF, 260);
  printf("2) %s\n", log_output.back().c_str());
  if (log_output.back() != "[I][can] 0x7FF dlc=0 [] t=260 ms")
    failures++;

  // 3. 500 frames/s i en sekund: allt räknas, högst 4 loggrader.
  size_t before = log_output.size();
  uint32_t total_before = globals.can_frames_total;
  for (uint32_t t = 1000; t < 2000; t += 2)
    feed({0x01, 0x02, 0x03}, 0x123, t);
  size_t logged = log_output.size() - before;
  uint32_t counted = globals.can_frames_total - total_before;
  printf("3) 500 frames in 1 s -> %zu loggrader, %u räknade\n", logged, counted);
  if (counted != 500 || logged != 4)
    failures++;

  // 4. millis()-wrap får varken låsa takten eller släppa igenom för tidigt.
  globals.can_log_next_ms = 0;
  feed({0xAA}, 0x100, 0xFFFFFF00u);
  size_t at_wrap = log_output.size();
  feed({0xAA}, 0x100, 0xFFFFFF10u);
  bool held = log_output.size() == at_wrap;
  feed({0xAA}, 0x100, 300u);
  bool resumed = log_output.size() > at_wrap;
  printf("4) wrap: håller=%s, återupptar=%s\n", held ? "ja" : "NEJ", resumed ? "ja" : "NEJ");
  if (!held || !resumed)
    failures++;

  // 5. Längsta tänkbara rad måste rymmas i 80-teckensbufferten.
  globals.can_log_next_ms = 0;
  feed({0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, 0x7FF, 0xFFFFFFFFu);
  printf("5) längd %zu: %s\n", log_output.back().size(), log_output.back().c_str());
  if (log_output.back().size() > 80)
    failures++;

  // 6. Trigger-filtret, samma jämförelse som canbus.cpp:103:
  //      can_id == (mottaget_id & can_id_mask)
  uint32_t ids[] = {0x000, 0x123, 0x1A0, 0x7E4, 0x7EC, 0x7FF};
  int matched = 0;
  for (uint32_t msg : ids)
    if (0x000 == (msg & 0x000)) matched++;
  printf("6) mask 0x000 matchar %d av 6 ID:n\n", matched);
  if (matched != 6)
    failures++;

  printf("\n%s (%d fel)\n", failures ? "MISSLYCKAT" : "FRAME-LAMBDA OK", failures);
  return failures ? 1 : 0;
}
"""

FPS_HARNESS = r"""
#include <cstdint>
#include <cstdio>

struct Globals {
  uint32_t can_frames_total = 0;
  uint32_t can_frames_prev_total = 0;
} globals;

#define id(name) globals.name

static float frames_per_sec() {
%LAMBDA%
}

int main() {
  int failures = 0;
  printf("tom buss:      %.0f\n", frames_per_sec());
  if (frames_per_sec() != 0) failures++;

  globals.can_frames_total += 500;
  float busy = frames_per_sec();
  printf("500 frames/s:  %.0f\n", busy);
  if (busy != 500) failures++;

  float idle = frames_per_sec();
  printf("nästa sekund:  %.0f\n", idle);
  if (idle != 0) failures++;

  globals.can_frames_total = 3;
  globals.can_frames_prev_total = 0xFFFFFFFEu;
  float wrapped = frames_per_sec();
  printf("efter wrap:    %.0f\n", wrapped);
  if (wrapped != 5) failures++;

  printf("\n%s (%d fel)\n", failures ? "MISSLYCKAT" : "FPS-LAMBDA OK", failures);
  return failures ? 1 : 0;
}
"""


def run(name: str, harness: str, body: str) -> int:
    with tempfile.TemporaryDirectory() as tmp:
        src = pathlib.Path(tmp) / f"{name}.cpp"
        exe = pathlib.Path(tmp) / name
        src.write_text(harness.replace("%LAMBDA%", body))
        subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-O1",
                        "-o", exe, src], check=True)
        print(f"== {name} ({len(body.splitlines())} rader lambda) ==")
        return subprocess.run([str(exe)]).returncode


def main() -> int:
    if not YAML.exists():
        sys.exit(f"saknar {YAML}")
    rc = run("frame", FRAME_HARNESS, on_frame_lambda())
    print()
    rc |= run("fps", FPS_HARNESS, lambda_after("id: can_frames_per_sec"))
    return rc


if __name__ == "__main__":
    sys.exit(main())
