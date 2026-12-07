#!/usr/bin/env bash
# M57: builds and runs linux/tests/osc_front_test.cc: the portable OSC front (matron/src/platform/windows/osc_front) with liblo as the other program and vgrid_proto.c as the device
set -eu
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
D="$(mktemp -d)"; trap 'rm -rf "$D"' EXIT
cc -std=gnu11 -c "$REPO/matron/src/platform/macos/vgrid_proto.c" -o "$D/vp.o"
g++ -std=gnu++14 -Wall -Wextra -pthread -I"$REPO/matron/src/platform/macos" "$REPO/linux/tests/osc_front_test.cc" "$REPO/matron/src/platform/windows/osc_front/osc_front.cc" "$D/vp.o" $(pkg-config --cflags --libs liblo) -o "$D/t"
"$D/t"
