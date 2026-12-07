#!/bin/sh
# Builds and runs the ISO-TP answer cache host tests. The cache is plain C++17
# with no ESPHome includes, so the same source that runs on the ESP32-C3 is
# compiled here and driven through simulated poll cycles.
set -eu

cd "$(dirname "$0")/../.."
mkdir -p build/host
CXX="${CXX:-g++}"
OUT=build/host/cache_tests

"$CXX" -std=c++17 -Wall -Wextra -Werror -O2 -o "$OUT" \
  tests/host/cache_tests.cpp components/isotp/isotp_cache.cpp
"$OUT"

if [ "${SKIP_SANITIZERS:-0}" != "1" ]; then
  echo
  echo "-- under -fsanitize=address,undefined"
  "$CXX" -std=c++17 -Wall -Wextra -Werror -O1 -g \
    -fsanitize=address,undefined -fno-omit-frame-pointer \
    -o build/host/cache_tests_san tests/host/cache_tests.cpp components/isotp/isotp_cache.cpp
  build/host/cache_tests_san
fi
