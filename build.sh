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

ensure_setup_pack() {
  if [[ -n "${TMG_SRC:-}" && -f "$TMG_SRC/server/native/tslb.js" ]] && command -v node >/dev/null 2>&1; then
    TMG_SRC="$TMG_SRC" node "$ROOT/setup/build_pack.cjs"
  fi
  [[ -s "$ROOT/setup/setup.tmpk" ]] || {
    echo "error: setup/setup.tmpk is missing; run: TMG_SRC=/path/to/TMG-Linux node setup/build_pack.cjs" >&2
    exit 1
  }
}

embed_setup_pack() {
  local base=$1 pack=$2 out=$3
  cp -f "$base" "$out"
  python3 - "$out" "$pack" <<'PY'
import struct, sys
exe_path, pack_path = sys.argv[1], sys.argv[2]
exe = bytearray(open(exe_path, 'rb').read())
pack = open(pack_path, 'rb').read()
pad = (-len(exe)) & 7
exe.extend(b'\0' * pad)
offset = len(exe)
exe.extend(pack)
exe.extend(b'TMRPK1\x00\x00' + struct.pack('<QQ', offset, len(pack)))
open(exe_path, 'wb').write(exe)
PY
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
  local wayland_sources=(
    "$ROOT/gfx/vk.c" "$ROOT/platform/wayland.c" "$ROOT/platform/xdg-shell-protocol.c"
    "$ROOT/platform/xdg-toplevel-icon-protocol.c" "$ROOT/platform/xdg-decoration-protocol.c"
  )
  $CC $COMMON_CFLAGS $extra_cflags "${CORE_SOURCES[@]}" "${wayland_sources[@]}" \
    "$ROOT/platform/linux_main.c" \
    $extra_libs $COMMON_LIBS -o "$OUT/tmr-linux"
  [[ -n "${TMR_KEEP_SYMBOLS:-}" ]] || strip "$OUT/tmr-linux" 2>/dev/null || true
  ensure_setup_pack
  $CC $COMMON_CFLAGS $extra_cflags "${CORE_SOURCES[@]}" "$ROOT/core/setup.c" "${wayland_sources[@]}" \
    "$ROOT/platform/linux_setup.c" "$ROOT/platform/linux_setup_main.c" \
    $extra_libs $COMMON_LIBS -o "$OUT/tmr-linux-setup-base"
  [[ -n "${TMR_KEEP_SYMBOLS:-}" ]] || strip "$OUT/tmr-linux-setup-base" 2>/dev/null || true
  embed_setup_pack "$OUT/tmr-linux-setup-base" "$ROOT/setup/setup.tmpk" "$OUT/tmr-linux-setup"
  rm -f "$OUT/tmr-linux-setup-base"
  chmod +x "$OUT/tmr-linux-setup"
}

build_windows() {
  local winsdk_cflags=""
  if [[ -n "${TMR_WINDOWS_INCLUDE:-}" ]]; then winsdk_cflags="-I$TMR_WINDOWS_INCLUDE"; fi
  local win_libs="-luser32 -lgdi32 -lole32 -loleaut32 -luuid -lshell32 -ladvapi32"
  $CC $COMMON_CFLAGS $winsdk_cflags -Wl,--subsystem,windows "${CORE_SOURCES[@]}" \
    "$ROOT/gfx/vk.c" "$ROOT/platform/win32.c" "$ROOT/platform/win32_main.c" \
    $win_libs -lm -o "$OUT/tmr-windows.exe"
  strip "$OUT/tmr-windows.exe" 2>/dev/null || true
  ensure_setup_pack
  $CC $COMMON_CFLAGS $winsdk_cflags -Wl,--subsystem,windows "${CORE_SOURCES[@]}" "$ROOT/core/setup.c" \
    "$ROOT/gfx/vk.c" "$ROOT/platform/win32.c" "$ROOT/platform/win32_setup.c" "$ROOT/platform/win32_setup_main.c" \
    $win_libs -lm -o "$OUT/tmr-win-setup-base.exe"
  strip "$OUT/tmr-win-setup-base.exe" 2>/dev/null || true
  embed_setup_pack "$OUT/tmr-win-setup-base.exe" "$ROOT/setup/setup.tmpk" "$OUT/tmr-windows-setup.exe"
  rm -f "$OUT/tmr-win-setup-base.exe"
}

build_headless() {
  $CC $COMMON_CFLAGS "${CORE_SOURCES[@]}" "$ROOT/platform/headless_main.c" \
    -lm -ldl -lpthread -o "$OUT/tmr-headless"
}

build_web() {
  local wasm_cc="${WASM_CC:-}"
  if [[ -z "$wasm_cc" ]]; then
    if [[ -n "${ZIG:-}" && -x "${ZIG}" ]]; then wasm_cc="${ZIG} cc";
    elif command -v zig >/dev/null 2>&1; then wasm_cc="zig cc";
    else echo "error: set ZIG=/path/to/zig or WASM_CC to build the web runtime" >&2; exit 1; fi
  fi
  local web_flags="-std=c11 -D_GNU_SOURCE -Os -I$ROOT/core -I$ROOT/gfx -I$ROOT/platform ${TMR_WEB_CFLAGS:-}"
  $wasm_cc -target wasm32-wasi-musl -mexec-model=reactor $web_flags \
    "$ROOT/core/vm.c" "$ROOT/core/gc.c" "$ROOT/core/stdlib.c" "$ROOT/core/text.c" \
    "$ROOT/platform/web.c" \
    -Wl,--export-memory -Wl,-z,stack-size=1048576 -o "$OUT/temf.wasm"
  ls -lh "$OUT/temf.wasm"
}

case "${1:-all}" in
  vm) build_vm_tools ;;
  fuzz) build_fuzz_tools ;;
  linux) build_linux ;;
  windows) build_windows ;;
  headless) build_headless ;;
  web) build_web ;;
  all)
    build_vm_tools
    build_fuzz_tools
    build_linux
    ;;
  *)
    echo "usage: $0 [vm|fuzz|linux|windows|headless|web|all]" >&2
    exit 2
    ;;
esac
