#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# TMR native runtime build script (no cmake/make/gradle).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CC="${CC:-cc}"
OUT="${OUT:-$ROOT/build}"
mkdir -p "$OUT"

build_vm_tools() {
  ${CC:-cc} -std=c11 -O2 -Wall -Wextra -Wno-unused-function -I"$ROOT/core" \
    "$ROOT/core/vm.c" "$ROOT/core/gc.c" "$ROOT/core/stdlib.c" "$ROOT/tests/vm_runner.c" \
    -lm -o "$OUT/tmr-vm"
}

build_fuzz_tools() {
  "$CC" -std=c11 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -I"$ROOT/core" \
    "$ROOT/core/vm.c" "$ROOT/core/gc.c" "$ROOT/core/stdlib.c" "$ROOT/tests/fuzz_verifier.c" \
    -lm -o "$OUT/tmr-fuzz-verifier" 2>/dev/null || \
  "$CC" -std=c11 -O2 -Wall -Wextra -Wno-unused-function -I"$ROOT/core" \
    "$ROOT/core/vm.c" "$ROOT/core/gc.c" "$ROOT/core/stdlib.c" "$ROOT/tests/fuzz_verifier.c" \
    -lm -o "$OUT/tmr-fuzz-verifier"
}

case "${1:-all}" in
  vm)
    build_vm_tools
    ;;
  fuzz)
    build_fuzz_tools
    ;;
  all|*)
    build_vm_tools
    build_fuzz_tools
    ;;
esac
