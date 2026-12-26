#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="/tmp/kanodhcpv6-native-tests"
mkdir -p "$OUT_DIR"

echo "==> Compiling native C++20 DHCPv6 test suite..."
clang++ -std=c++20 -O2 -Wall -Wextra -Werror -Wno-unused-result \
    -I"$ROOT_DIR/app/src/main/cpp" \
    "$ROOT_DIR/app/src/main/cpp/dhcpv6_protocol.cpp" \
    "$ROOT_DIR/app/src/main/cpp/ra_inspector.cpp" \
    "$ROOT_DIR/app/src/main/cpp/dhcpv6_state_machine.cpp" \
    "$ROOT_DIR/app/src/main/cpp/netlink_manager.cpp" \
    "$ROOT_DIR/app/src/main/cpp/system_guard.cpp" \
    "$ROOT_DIR/app/src/main/cpp/ipc_json.cpp" \
    "$ROOT_DIR/app/src/main/cpp/daemon_loop.cpp" \
    "$ROOT_DIR/app/src/test/cpp/test_dhcpv6_engine.cpp" \
    -o "$OUT_DIR/test_dhcpv6_engine"

echo "==> Compiling standalone native daemon binary (host smoke build)..."
clang++ -std=c++20 -O2 -Wall -Wextra -Werror -Wno-unused-result \
    -I"$ROOT_DIR/app/src/main/cpp" \
    "$ROOT_DIR/app/src/main/cpp/dhcpv6_protocol.cpp" \
    "$ROOT_DIR/app/src/main/cpp/ra_inspector.cpp" \
    "$ROOT_DIR/app/src/main/cpp/dhcpv6_state_machine.cpp" \
    "$ROOT_DIR/app/src/main/cpp/netlink_manager.cpp" \
    "$ROOT_DIR/app/src/main/cpp/system_guard.cpp" \
    "$ROOT_DIR/app/src/main/cpp/ipc_json.cpp" \
    "$ROOT_DIR/app/src/main/cpp/daemon_loop.cpp" \
    "$ROOT_DIR/app/src/main/cpp/main.cpp" \
    -o "$OUT_DIR/libdhcpv6d.so"

"$OUT_DIR/libdhcpv6d.so" --version
"$OUT_DIR/test_dhcpv6_engine"
