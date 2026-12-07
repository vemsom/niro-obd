#!/bin/sh
# Builds and runs the ISO-TP host tests. The transport core is plain C++17, so
# the same source that runs on the ESP32-C3 is compiled here with strict
# warnings and driven by a simulated ECU.
set -eu

cd "$(dirname "$0")/../.."
mkdir -p build/host
CXX="${CXX:-g++}"
OUT=build/host/isotp_tests

"$CXX" -std=c++17 -Wall -Wextra -Werror -O2 -o "$OUT" \
  tests/host/isotp_tests.cpp components/isotp/isotp_protocol.cpp
"$OUT"
