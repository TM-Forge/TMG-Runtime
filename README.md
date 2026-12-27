# TMG-Runtime (TMR)

Native runtime for games exported from [TMG-Linux](https://github.com/TM-Forge/TMG-Linux).
Licensed under **GPL-3.0-or-later**.

TMR executes TSL bytecode (`TSLB`, format 1) with a compact NaN-boxed register VM
and renders with Vulkan 1.0. Games are exported as a single file by appending a
`TMPK` asset pack and a 24-byte footer (`TMRPK1\0\0`, offset, size) to a
platform template. Release binaries are built on GitHub Actions only.

Release assets (tag `vX.Y.Z`):

| Asset | Purpose |
|---|---|
| `tmr-linux` | Linux executable — Wayland + Vulkan only (no X11/XWayland) |
| `tmr-linux-setup` | Linux installer runtime for games and TMS/TML/TMG bundles; renders the TME/TSL setup UI on TMR with a TMA-style custom top bar |
| `tmr-windows.exe` | Windows executable — Win32 + Vulkan |
| `tmr-windows-setup.exe` | Windows installer runtime (TMA-style custom top bar, TME/TSL installer UI rendered by TMR; embeds the setup UI pack) |
| `tmr-android-template.apk` | Android template with `arm64-v8a` and `x86_64` `libtmr.so`; contains no default launcher icons (export injects the project's icon) |
| `*.sha256`, `tmr-manifest.json` | Checksums and format/API version pins |

`TMG-Linux/RUNTIME_VERSION` pins the release fetched by `scripts/fetch_tmr.sh`.

## Layout

```text
core/      vm.c gc.c stdlib.c threads.c pack.c lz.c adpcm.c text.c runtime.c mixer.c
gfx/       vk.c shaders.h (compiled SPIR-V) + shaders/*.glsl
platform/  wayland.c win32.c linux_setup*.c win32_setup*.c linux_main.c win32_main.c android_main.c
setup/     setup.tsl (TME/TSL installer UI), build_pack.cjs, setup.tmpk
third_party/vulkan/  vendored Khronos Vulkan headers (Apache-2.0 OR MIT)
tests/     vm_runner.c fuzz_verifier.c fixtures/
```

## Build

No cmake/make/gradle; `build.sh` calls the compiler directly.

```bash
./build.sh vm        # headless VM runner build/tmr-vm
./build.sh fuzz      # verifier/loader fuzzer build/tmr-fuzz-verifier
./build.sh linux     # build/tmr-linux + build/tmr-linux-setup (Wayland/xkbcommon/ALSA headers)
./build.sh windows   # build/tmr-windows.exe + build/tmr-windows-setup.exe (zig cc)

# Regenerate the embedded TME/TSL setup UI pack with TMG's TSL compiler:
TMG_SRC=/path/to/TMG-Linux node setup/build_pack.cjs
```

CI (`release.yml`) builds all release assets on `workflow_dispatch` or `v*` tags.
It also runs the verifier fuzzer, TMG JS↔VM conformance tests, and a headless
Weston/Vulkan smoke test.

## TSLB bytecode (format 1, API 1)

Little-endian header (`TSLB`, u16 format, u16 api, u32 section count, u32 file
size) followed by 6 sections: `STRINGS`, `CONSTANTS` (8-byte NaN-boxed values),
`FUNCTIONS` (32-byte records + 32-bit register instructions), `MODULES`,
`ASSET_REFS`, `LINES`. Invalid indices, registers, constants and jump targets
are rejected by the verifier before any execution.

Instructions use `op:8 A:8 B:8 C:8` or `op:8 A:8 Bx:16`; see `core/tslb.h`.
Values are NaN-boxed 64-bit: numbers are raw doubles, null/bool use tagged
NaNs, heap objects are tagged pointers. GC is precise mark-sweep, triggered at
instruction boundaries. Closures capture lexical environments; functions with
`wait`/`task` run as resumable coroutines scheduled by `vm_step`.

Language validation lives in TMG (`TSL/src/strict.js` and `TSL/SPEC.md`);
TMR only loads trusted verified bytecode produced by TMG's compiler.

## TMPK asset pack

Header `TMPK` (u16 version, u32 entry count, u32 total size) + 48-byte entries
(path offset/len, data offset/size, type, width, height, aux, original size,
FNV-1a hash, flags) + path strings + aligned data. Types: PNG (decoded RGBA8,
LZ compressed), WAV (PCM16 decoded from IMA ADPCM), FONT (baked Kanit table),
TSLB, CFG. PNG decode (all color types/depths/interlace) and WAV/ADPCM encoding
are done in JS during export; runtime only decompresses and uploads.

## Linux runtime

`tmr-linux [--pack game.tmpk] [--frames N] [--profile]`

Linux requires a Wayland session (`libwayland-client.so.0`,
`libxkbcommon.so.0`), Vulkan loader/driver (`libvulkan.so.1`), and ALSA
(`libasound.so.2`, loaded dynamically). Without Wayland it prints an error and
exits — X11/XWayland is not supported. Input is keyboard (full Key Map via
xkbcommon + physical key fallback for non-ASCII layouts), mouse and 4-finger
touch; focus loss releases all input, sets `hasTabSwitched`, and pauses audio.
Rendering is instanced quads in one pipeline, UNORM swapchain, FIFO present,
alpha blending matching the web runtime, linear sampling only for
`_font/kanit.png`.

Text drawing uses the baked Kanit PNG atlas (same HarfBuzz layout table as the
web runtime). Unsupported characters draw an outline box and warn once.
`textWidth` matches the web runtime values.

## Windows runtime

Win32 window + Vulkan (`vulkan-1.dll`), input via Win32 messages and keyboard
layout APIs with scan-code fallback, WASAPI/silent fallback audio. Single-file
export appends the pack and footer to `tmr-windows.exe`.

## Android runtime

Template APK uses `android.app.NativeActivity` (`android:hasCode="false"`) with
`assets/game.tmpk` and `lib/<abi>/libtmr.so`. `tmr-android-template.apk`
contains `arm64-v8a` and `x86_64` libraries linked with
`-Wl,-z,max-page-size=16384`. The template has no default launcher icon
artwork: its resource table references `@mipmap/ic_launcher`, but the mipmap
PNG entries are intentionally absent. TMG's JS export requires a project icon
(root `icon.png` or `native.icon`), injects all density mipmaps
(`mdpi`/`hdpi`/`xhdpi`/`xxhdpi`/`xxxhdpi`), and errors out if no icon is
configured. Export also patches the binary AXML manifest (package, versionCode,
versionName, label, orientation), aligns `.so` entries to 16 KB, and signs the
APK with APK Signature Scheme v2 using `node:crypto`.
Signing keys live in `~/.tmg-studio/keys/` (override with
`TMR_ANDROID_KEY_DIR`); back them up before distributing.

## Thread API

`createThread(id, handler)` starts an isolated worker VM on a pthread (ids
1..maxThreads-1; hardware count clamped 2..9), `send(target, data, onReply)`
copies data as JSON into the worker heap and invokes `handler(data, reply)`,
and replies are copied back to the main VM before calling `onReply`.
`listThreads()` reports all thread slots; `stopThread(id)` joins the worker.
Strict validation guarantees handlers do not capture outer variables.
Threads and callbacks are polled from `vm_step` (and by `tmr-vm` until idle).

## Profiler hook

`vm_set_profile_hook(vm, callback, ctx)` receives function enter/exit events
with elapsed milliseconds. `tmr-linux --profile` and `tmr-windows.exe --profile`
print per-call timings for `update`/`draw` and callbacks on stderr.

## Testing

- `tests/fuzz_verifier.c` mutates valid TSLB files and checks the verifier and
  loader never crash (run with ASan/UBSan in CI).
- `tests/fixtures/smoke.tmpk` is used for the headless Weston + lavapipe smoke
  test in CI.
- TMG's `tests/tsl-conformance.cjs` compares Node-generated JS output with
  `tmr-vm` across programs, coroutines, GC stress and fuzzed expressions.
