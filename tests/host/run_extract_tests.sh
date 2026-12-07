#!/bin/sh
# Builds and runs the payload extraction host tests. The extraction core is
# plain C++17 with no ESPHome includes, so the same source that runs on the
# ESP32-C3 is compiled here and fed the real 62-byte e-Niro BMS answer.
set -eu

cd "$(dirname "$0")/../.."
mkdir -p build/host
CXX="${CXX:-g++}"
OUT=build/host/extract_tests

"$CXX" -std=c++17 -Wall -Wextra -Werror -O2 -o "$OUT" \
  tests/host/extract_tests.cpp components/isotp/isotp_extract.cpp
"$OUT"

# Same tests again under the sanitizers: the extraction reads bytes out of a
# vector, so an off-by-one must fail here rather than in the car.
if [ "${SKIP_SANITIZERS:-0}" != "1" ]; then
  echo
  echo "-- under -fsanitize=address,undefined"
  "$CXX" -std=c++17 -Wall -Wextra -Werror -O1 -g \
    -fsanitize=address,undefined -fno-omit-frame-pointer \
    -o build/host/extract_tests_san tests/host/extract_tests.cpp components/isotp/isotp_extract.cpp
  build/host/extract_tests_san
fi
