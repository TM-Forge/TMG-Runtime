#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# TMR native runtime build script (no cmake/make/gradle).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CC="${CC:-cc}"
OUT="${OUT:-$ROOT/build}"
mkdir -p "$OUT"

CORE_SOURCES=(
  "$ROOT/core/vm.c" "$ROOT/core/gc.c" "$ROOT/core/stdlib.c"
  "$ROOT/core/lz.c" "$ROOT/core/adpcm.c" "$ROOT/core/pack.c"
  "$ROOT/core/text.c" "$ROOT/core/runtime.c" "$ROOT/core/mixer.c" "$ROOT/core/threads.c"
)

COMMON_CFLAGS="-std=c11 -D_GNU_SOURCE -O2 -Wall -Wextra -Wno-unused-function -I$ROOT/core -I$ROOT/gfx -I$ROOT/third_party -I$ROOT/platform ${TMR_EXTRA_CFLAGS:-}"
COMMON_LIBS="-lm -ldl -lpthread ${TMR_EXTRA_LIBS:-}"

build_vm_tools() {
  $CC $COMMON_CFLAGS "$ROOT/core/vm.c" "$ROOT/core/gc.c" "$ROOT/core/stdlib.c" "$ROOT/core/threads.c" \
    "$ROOT/tests/vm_runner.c" -lm -lpthread -o "$OUT/tmr-vm"
}

build_fuzz_tools() {
  $CC $COMMON_CFLAGS -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
    "$ROOT/core/vm.c" "$ROOT/core/gc.c" "$ROOT/core/stdlib.c" "$ROOT/core/threads.c" \
    "$ROOT/tests/fuzz_verifier.c" -lm -lpthread -o "$OUT/tmr-fuzz-verifier" 2>/dev/null || \
  $CC $COMMON_CFLAGS "$ROOT/core/vm.c" "$ROOT/core/gc.c" "$ROOT/core/stdlib.c" "$ROOT/core/threads.c" \
    "$ROOT/tests/fuzz_verifier.c" -lm -lpthread -o "$OUT/tmr-fuzz-verifier"
}

build_linux() {
  local extra_cflags="" extra_libs=""
  if command -v pkg-config >/dev/null 2>&1; then
    extra_cflags="$(pkg-config --cflags wayland-client xkbcommon 2>/dev/null || true)"
    extra_libs="$(pkg-config --libs wayland-client xkbcommon 2>/dev/null || true)"
  fi
  if [[ -z "$extra_libs" ]]; then
    extra_cflags="${TMR_EXTRA_CFLAGS:-}"
    extra_libs="-lwayland-client -lxkbcommon -L${TMR_EXTRA_LIBDIR:-}"
  fi
  $CC $COMMON_CFLAGS $extra_cflags "${CORE_SOURCES[@]}" \
    "$ROOT/gfx/vk.c" "$ROOT/platform/wayland.c" "$ROOT/platform/xdg-shell-protocol.c" \
    "$ROOT/platform/xdg-toplevel-icon-protocol.c" \
    "$ROOT/platform/linux_main.c" \
    $extra_libs $COMMON_LIBS -o "$OUT/tmr-linux"
  [[ -n "${TMR_KEEP_SYMBOLS:-}" ]] || strip "$OUT/tmr-linux" 2>/dev/null || true
}

build_windows_setup() {
  local winsdk_cflags=""
  if [[ -n "${TMR_WINDOWS_INCLUDE:-}" ]]; then winsdk_cflags="-I$TMR_WINDOWS_INCLUDE"; fi
  $CC -std=c11 -D_GNU_SOURCE -O2 -Wall -Wextra -Wl,--subsystem,windows $winsdk_cflags \
    "$ROOT/platform/windows_setup.c" \
    -luser32 -lgdi32 -lole32 -loleaut32 -luuid -lshell32 -ladvapi32 \
    -o "$OUT/tmr-windows-setup.exe"
  strip "$OUT/tmr-windows-setup.exe" 2>/dev/null || true
}

build_windows() {
  local winsdk_cflags=""
  if [[ -n "${TMR_WINDOWS_INCLUDE:-}" ]]; then winsdk_cflags="-I$TMR_WINDOWS_INCLUDE"; fi
  $CC $COMMON_CFLAGS $winsdk_cflags -Wl,--subsystem,windows "${CORE_SOURCES[@]}" \
    "$ROOT/gfx/vk.c" "$ROOT/platform/win32.c" "$ROOT/platform/win32_main.c" \
    -luser32 -lgdi32 -lole32 -loleaut32 -luuid -lshell32 -ladvapi32 -lm -o "$OUT/tmr-windows.exe"
  strip "$OUT/tmr-windows.exe" 2>/dev/null || true
  build_windows_setup
}

build_headless() {
  $CC $COMMON_CFLAGS "${CORE_SOURCES[@]}" "$ROOT/platform/headless_main.c" \
    -lm -ldl -lpthread -o "$OUT/tmr-headless"
}

case "${1:-all}" in
  vm) build_vm_tools ;;
  fuzz) build_fuzz_tools ;;
  linux) build_linux ;;
  windows) build_windows ;;
  windows-setup) build_windows_setup ;;
  headless) build_headless ;;
  all)
    build_vm_tools
    build_fuzz_tools
    build_linux
    ;;
  *)
    echo "usage: $0 [vm|fuzz|linux|windows|headless|all]" >&2
    exit 2
    ;;
esac
