/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR WebAssembly runtime (TEMF): runs TSLB bytecode on the TMR VM and
 * forwards drawing / audio / preload to the browser host through imports.
 * All game logic, TSL values, collections and text layout run inside wasm.
 */
#include <stdint.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <math.h>
#include "vm.h"
#include "text.h"

#define WEB_IMPORT(name) __attribute__((import_module("env"), import_name(#name)))
#define WEB_EXPORT(name) __attribute__((export_name(#name)))
#define WEB_KEEP __attribute__((used))

WEB_IMPORT(js_rect) extern void js_rect(double x, double y, double w, double h,
                                        double r, double g, double b, double a,
                                        double rotation, double scale);
WEB_IMPORT(js_image) extern void js_image(const char *path, double x, double y,
                                          double rotation, double scale, double alpha,
                                          double crop_x, double crop_y,
                                          double crop_end_x, double crop_end_y);
WEB_IMPORT(js_glyph) extern void js_glyph(double x, double y, double w, double h,
                                          double u0, double v0, double u1, double v1,
                                          double r, double g, double b, double a);
WEB_IMPORT(js_fps) extern void js_fps(double value);
WEB_IMPORT(js_fullscreen) extern void js_fullscreen(int on);
WEB_IMPORT(js_unload) extern int js_unload(const char *path);
WEB_IMPORT(js_preload_begin) extern void js_preload_begin(void);
WEB_IMPORT(js_preload) extern int js_preload(const char *path);
WEB_IMPORT(js_preload_done) extern int js_preload_done(int reset);
WEB_IMPORT(js_preload_failed) extern int js_preload_failed(void);
WEB_IMPORT(js_audio_play) extern void js_audio_play(const char *path, const char *type, int loop);
WEB_IMPORT(js_audio_stop) extern void js_audio_stop(const char *target);
WEB_IMPORT(js_audio_pause) extern void js_audio_pause(void);
WEB_IMPORT(js_audio_resume) extern void js_audio_resume(void);
WEB_IMPORT(js_log) extern void js_log(int level, const char *text);

#define WEB_MAX_KEYS 256
#define WEB_KEY_LEN 64

typedef struct {
  Vm *vm;
  TmrFont *font;
  uint8_t *font_data;
  int canvas_w;
  int canvas_h;
  int target_fps;
  int tab_switched;
  char keys[WEB_MAX_KEYS][WEB_KEY_LEN];
  int key_count;
  bool mouse_down[3];
  double mouse_x;
  double mouse_y;
  bool touch_active[4];
  double touch_x[4];
  double touch_y[4];
  char error[512];
} WebRuntime;

static WebRuntime g_rt;

static void web_set_error(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_rt.error, sizeof(g_rt.error), fmt, ap);
  va_end(ap);
}

static void web_copy_vm_error(void) {
  if (g_rt.vm && g_rt.vm->had_error) {
    snprintf(g_rt.error, sizeof(g_rt.error), "%s", g_rt.vm->error_message);
  }
}

/* ------------------------------ key names ------------------------------- */

static const struct { const char *upper; const char *target; } KEY_ALIASES[] = {
  {"SPACE", " "}, {"ENTER", "enter"}, {"ESC", "escape"}, {"CTRL", "control"},
  {"SHIFT", "shift"}, {"ALT", "alt"}, {"META", "meta"}, {"FN", "fn"},
  {"CAPSLOCK", "capslock"}, {"NUMLOCK", "numlock"}, {"SCROLLLOCK", "scrolllock"},
  {"TAB", "tab"}, {"UP", "arrowup"}, {"DOWN", "arrowdown"}, {"LEFT", "arrowleft"},
  {"RIGHT", "arrowright"}, {"HOME", "home"}, {"END", "end"}, {"PAGEUP", "pageup"},
  {"PAGEDOWN", "pagedown"}, {"BACKSPACE", "backspace"}, {"DELETE", "delete"},
  {"INSERT", "insert"}, {"CLEAR", "clear"}, {"PAUSE", "pause"}, {"PRINTSCREEN", "printscreen"},
  {"NUMPAD0", "numpad0"}, {"NUMPAD1", "numpad1"}, {"NUMPAD2", "numpad2"},
  {"NUMPAD3", "numpad3"}, {"NUMPAD4", "numpad4"}, {"NUMPAD5", "numpad5"},
  {"NUMPAD6", "numpad6"}, {"NUMPAD7", "numpad7"}, {"NUMPAD8", "numpad8"},
  {"NUMPAD9", "numpad9"}, {"NUMPADADD", "numpadadd"}, {"NUMPADSUB", "numpadsubtract"},
  {"NUPMUL", "numpadmultiply"}, {"NUMPADMUL", "numpadmultiply"},
  {"NUMPADDIV", "numpaddivide"}, {"NUMPADDEC", "numpaddecimal"},
  {"NUMPADENTER", "numpadenter"}, {"NUMPADEQUAL", "numpadequal"},
  {"NUMPADCOMMA", "numpadcomma"}, {"NUMPADPARENLEFT", "numpadparenleft"},
  {"NUMPADPARENRIGHT", "numpadparenright"},
  {NULL, NULL}
};

static void normalize_key(const char *in, char *out, size_t outlen) {
  if (!in) { out[0] = '\0'; return; }
  if (in[0] == '\0' || (in[0] == ' ' && in[1] == '\0')) { snprintf(out, outlen, " "); return; }
  while (*in && isspace((unsigned char)*in)) in++;
  size_t len = strlen(in);
  while (len > 0 && isspace((unsigned char)in[len - 1])) len--;
  if (len == 1 && isalnum((unsigned char)in[0])) {
    snprintf(out, outlen, "%c", tolower((unsigned char)in[0]));
    return;
  }
  char upper[128];
  if (len >= sizeof(upper)) len = sizeof(upper) - 1;
  for (size_t i = 0; i < len; i++) upper[i] = (char)toupper((unsigned char)in[i]);
  upper[len] = '\0';
  for (int i = 0; KEY_ALIASES[i].upper; i++) {
    if (strcmp(upper, KEY_ALIASES[i].upper) == 0) {
      snprintf(out, outlen, "%s", KEY_ALIASES[i].target);
      return;
    }
  }
  snprintf(out, outlen, "%s", in);
  for (char *p = out; *p; p++) *p = (char)tolower((unsigned char)*p);
}

static bool key_pressed(const char *name) {
  if (!name) return false;
  char target[WEB_KEY_LEN];
  normalize_key(name, target, sizeof(target));
  for (int i = 0; i < g_rt.key_count; i++) {
    if (strcmp(g_rt.keys[i], target) == 0) return true;
  }
  return false;
}

static void release_input(void) {
  g_rt.key_count = 0;
  for (int i = 0; i < 3; i++) g_rt.mouse_down[i] = false;
  for (int i = 0; i < 4; i++) {
    g_rt.touch_active[i] = false;
    g_rt.touch_x[i] = 0;
    g_rt.touch_y[i] = 0;
  }
}

/* ---------------------------- engine callbacks --------------------------- */

static void emit_rect(double x, double y, double w, double h,
                      double r, double g, double b, double a,
                      double rotation, double scale) {
  js_rect(x, y, w, h, r, g, b, a, rotation, scale);
}

static void cb_rect(void *ctx, double x, double y, double w, double h, const char *color,
                    double rotation, double scale, double alpha) {
  (void)ctx;
  double rgba[4] = {1, 1, 1, 1};
  if (!tmr_parse_hex_color(color, rgba)) {
    vm_error(g_rt.vm, "_parseColor: invalid color format \"%s\" (expected \"#rrggbb\" or \"#rrggbbaa\")", color ? color : "");
    return;
  }
  double a = alpha < 0 ? rgba[3] : alpha;
  emit_rect(x, y, w, h, rgba[0], rgba[1], rgba[2], a, rotation, scale);
}

static void cb_image(void *ctx, const char *path, double x, double y, double rotation,
                     double scale, double alpha, double crop_x, double crop_y,
                     double crop_end_x, double crop_end_y) {
  (void)ctx;
  js_image(path ? path : "", x, y, rotation, scale, alpha, crop_x, crop_y, crop_end_x, crop_end_y);
}

static void cb_get_canvas_size(void *ctx, double *w, double *h) {
  (void)ctx;
  *w = g_rt.canvas_w;
  *h = g_rt.canvas_h;
}

static bool cb_key(void *ctx, const char *name) {
  (void)ctx;
  return key_pressed(name);
}

static void text_glyph_cb(void *ctx, double x, double y, double w, double h,
                          double u0, double v0, double u1, double v1,
                          double r, double g, double b, double a) {
  (void)ctx;
  js_glyph(x, y, w, h, u0, v0, u1, v1, r, g, b, a);
}

static void text_box_cb(void *ctx, double x, double y, double w, double h,
                        double r, double g, double b, double a) {
  (void)ctx;
  emit_rect(x, y, w, h, r, g, b, a, 0, 1);
}

static void cb_text(void *ctx, const char *str, double x, double y, double size, const char *color) {
  (void)ctx;
  if (!g_rt.font) return;
  double rgba[4] = {1, 1, 1, 1};
  if (!tmr_parse_hex_color(color ? color : "#ffffff", rgba)) {
    vm_error(g_rt.vm, "_parseColor: invalid color format \"%s\" (expected \"#rrggbb\" or \"#rrggbbaa\")", color ? color : "");
    return;
  }
  TmrTextSink sink;
  sink.glyph = text_glyph_cb;
  sink.box = text_box_cb;
  tmr_font_draw(g_rt.font, str, x, y, size, rgba[0], rgba[1], rgba[2], rgba[3], &sink, NULL);
}

static double cb_text_width(void *ctx, const char *str, double size) {
  (void)ctx;
  if (!g_rt.font) return 0;
  return tmr_font_text_width(g_rt.font, str, size);
}

static void cb_fps(void *ctx, double value) {
  (void)ctx;
  g_rt.target_fps = (int)value;
  js_fps(value);
}

static void cb_request_fullscreen(void *ctx) {
  (void)ctx;
  js_fullscreen(1);
}

static void cb_exit_fullscreen(void *ctx) {
  (void)ctx;
  js_fullscreen(0);
}

static bool cb_has_tab_switched(void *ctx, bool reset) {
  (void)ctx;
  bool value = g_rt.tab_switched != 0;
  if (reset) g_rt.tab_switched = 0;
  return value;
}

static void cb_preload_begin(void *ctx) {
  (void)ctx;
  js_preload_begin();
}

static bool cb_preload(void *ctx, const char *path) {
  (void)ctx;
  return js_preload(path ? path : "") != 0;
}

static bool cb_check_preload(void *ctx, bool reset) {
  (void)ctx;
  return js_preload_done(reset ? 1 : 0) != 0;
}

static bool cb_preload_failed(void *ctx) {
  (void)ctx;
  return js_preload_failed() != 0;
}

static void cb_unload(void *ctx, const char *path) {
  (void)ctx;
  if (!path) return;
  int ok = js_unload(path);
  if (!ok) vm_error(g_rt.vm, "unload(): resource not found \"%s\"", path);
}

static void cb_audio_play(void *ctx, const char *path, const char *type, bool loop) {
  (void)ctx;
  js_audio_play(path ? path : "", type ? type : "sfx", loop ? 1 : 0);
}

static void cb_audio_stop(void *ctx, const char *target) {
  (void)ctx;
  js_audio_stop(target ? target : "");
}

static void cb_audio_pause(void *ctx) {
  (void)ctx;
  js_audio_pause();
}

static void cb_audio_resume(void *ctx) {
  (void)ctx;
  js_audio_resume();
}

static bool cb_mouse_down(void *ctx, int button) {
  (void)ctx;
  if (button < 0 || button > 2) return false;
  return g_rt.mouse_down[button];
}

static bool cb_touch_down(void *ctx, int id) {
  (void)ctx;
  if (id < 0 || id > 3) return false;
  return g_rt.touch_active[id];
}

static double cb_touch_x(void *ctx, int id, bool *valid) {
  (void)ctx;
  if (id < 0 || id > 3 || !g_rt.touch_active[id]) { *valid = false; return 0; }
  *valid = true;
  return g_rt.touch_x[id];
}

static double cb_touch_y(void *ctx, int id, bool *valid) {
  (void)ctx;
  if (id < 0 || id > 3 || !g_rt.touch_active[id]) { *valid = false; return 0; }
  *valid = true;
  return g_rt.touch_y[id];
}

/* ------------------------------ thread stubs ----------------------------- */

void tmr_threads_mark(Vm *vm) { (void)vm; }
void tmr_threads_poll(Vm *vm) { (void)vm; }
int tmr_threads_busy(Vm *vm) { (void)vm; return 0; }
void tmr_threads_free(Vm *vm) { (void)vm; }
Value tmr_thread_create(Vm *vm, uint32_t id, Value handler) {
  (void)id; (void)handler;
  vm_error(vm, "createThread is not supported in the web runtime");
  return tmr_null();
}
Value tmr_thread_send(Vm *vm, Value target, Value data, Value on_reply) {
  (void)target; (void)data; (void)on_reply;
  vm_error(vm, "send() is not supported in the web runtime");
  return tmr_null();
}
Value tmr_thread_list(Vm *vm) {
  return tmr_obj_value(tmr_new_array(vm, 0));
}
Value tmr_thread_stop(Vm *vm, Value target) {
  (void)target;
  vm_error(vm, "stopThread() is not supported in the web runtime");
  return tmr_bool(false);
}

/* ------------------------------- public API ------------------------------ */

static void web_destroy_runtime(void) {
  if (g_rt.vm) { vm_destroy(g_rt.vm); g_rt.vm = NULL; }
  if (g_rt.font) { tmr_font_free(g_rt.font); g_rt.font = NULL; }
  if (g_rt.font_data) { free(g_rt.font_data); g_rt.font_data = NULL; }
  memset(&g_rt, 0, sizeof(g_rt));
}

WEB_EXPORT(tmr_web_alloc)
WEB_KEEP uint8_t *tmr_web_alloc(size_t n) {
  return (uint8_t *)malloc(n ? n : 1);
}

WEB_EXPORT(tmr_web_free)
WEB_KEEP void tmr_web_free(void *p) {
  free(p);
}

WEB_EXPORT(tmr_web_error)
WEB_KEEP const char *tmr_web_error(void) {
  return g_rt.error;
}

WEB_EXPORT(tmr_web_init)
WEB_KEEP int tmr_web_init(const uint8_t *tslb, size_t tslb_len,
                          const uint8_t *font, size_t font_len,
                          int canvas_w, int canvas_h) {
  web_destroy_runtime();
  g_rt.canvas_w = canvas_w > 0 ? canvas_w : 640;
  g_rt.canvas_h = canvas_h > 0 ? canvas_h : 360;
  g_rt.target_fps = 60;

  if (font && font_len > 0) {
    g_rt.font_data = (uint8_t *)malloc(font_len);
    if (!g_rt.font_data) { web_set_error("out of memory loading font"); return 0; }
    memcpy(g_rt.font_data, font, font_len);
    char ferr[256] = {0};
    g_rt.font = tmr_font_load(g_rt.font_data, font_len, ferr, sizeof(ferr));
    if (!g_rt.font) {
      js_log(2, ferr[0] ? ferr : "invalid baked font table");
      free(g_rt.font_data);
      g_rt.font_data = NULL;
    }
  }

  g_rt.vm = vm_create();
  if (!g_rt.vm) { web_set_error("cannot create VM"); return 0; }
  Vm *vm = g_rt.vm;
  vm->canvas_width = g_rt.canvas_w;
  vm->canvas_height = g_rt.canvas_h;
  vm->mouse_x = 0;
  vm->mouse_y = 0;

  TmrEngineOps *ops = &vm->engine;
  memset(ops, 0, sizeof(*ops));
  ops->ctx = &g_rt;
  ops->rect = cb_rect;
  ops->image = cb_image;
  ops->get_canvas_size = cb_get_canvas_size;
  ops->key = cb_key;
  ops->text = cb_text;
  ops->text_width = cb_text_width;
  ops->fps = cb_fps;
  ops->request_fullscreen = cb_request_fullscreen;
  ops->exit_fullscreen = cb_exit_fullscreen;
  ops->has_tab_switched = cb_has_tab_switched;
  ops->preload_begin = cb_preload_begin;
  ops->preload = cb_preload;
  ops->check_preload = cb_check_preload;
  ops->preload_failed = cb_preload_failed;
  ops->unload = cb_unload;
  ops->audio_play = cb_audio_play;
  ops->audio_stop = cb_audio_stop;
  ops->audio_pause = cb_audio_pause;
  ops->audio_resume = cb_audio_resume;
  ops->mouse_down = cb_mouse_down;
  ops->touch_down = cb_touch_down;
  ops->touch_x = cb_touch_x;
  ops->touch_y = cb_touch_y;
  vm->has_engine = true;

  char err[512] = {0};
  if (!vm_load_tslb(vm, tslb, tslb_len, err, sizeof(err))) {
    web_set_error("%s", err);
    web_destroy_runtime();
    return 0;
  }
  if (!vm_start(vm, err, sizeof(err))) {
    web_set_error("%s", err);
    web_destroy_runtime();
    return 0;
  }
  return 1;
}

WEB_EXPORT(tmr_web_destroy)
WEB_KEEP void tmr_web_destroy(void) {
  web_destroy_runtime();
}

WEB_EXPORT(tmr_web_set_canvas)
WEB_KEEP void tmr_web_set_canvas(int w, int h) {
  g_rt.canvas_w = w > 0 ? w : 0;
  g_rt.canvas_h = h > 0 ? h : 0;
  if (g_rt.vm) {
    g_rt.vm->canvas_width = g_rt.canvas_w;
    g_rt.vm->canvas_height = g_rt.canvas_h;
  }
}

WEB_EXPORT(tmr_web_target_fps)
WEB_KEEP int tmr_web_target_fps(void) {
  if (!g_rt.vm) return 60;
  int fps = g_rt.vm->target_fps > 0 ? g_rt.vm->target_fps : 60;
  if (fps > 240) fps = 240;
  return fps;
}

WEB_EXPORT(tmr_web_vm_step)
WEB_KEEP int tmr_web_vm_step(double now_ms) {
  if (!g_rt.vm) return 1;
  char err[512] = {0};
  g_rt.vm->now_ms = now_ms;
  if (!vm_step(g_rt.vm, now_ms, err, sizeof(err))) {
    web_copy_vm_error();
    if (!g_rt.error[0]) web_set_error("%s", err);
    return 0;
  }
  return 1;
}

WEB_EXPORT(tmr_web_update)
WEB_KEEP int tmr_web_update(double dt) {
  if (!g_rt.vm) { web_set_error("runtime is not initialized"); return 0; }
  Vm *vm = g_rt.vm;
  if (!vm->game_set) return 1;
  char err[512] = {0};
  if (tmr_value_is_function(vm->game_update)) {
    Value arg = tmr_number(dt);
    Value result = tmr_null();
    if (!vm_call_value(vm, vm->game_update, &arg, 1, &result, err, sizeof(err))) {
      web_copy_vm_error();
      if (!g_rt.error[0]) web_set_error("%s", err);
      return 0;
    }
  }
  return 1;
}

WEB_EXPORT(tmr_web_draw)
WEB_KEEP int tmr_web_draw(void) {
  if (!g_rt.vm) { web_set_error("runtime is not initialized"); return 0; }
  Vm *vm = g_rt.vm;
  if (!vm->game_set) return 1;
  char err[512] = {0};
  if (tmr_value_is_function(vm->game_draw)) {
    Value result = tmr_null();
    if (!vm_call_value(vm, vm->game_draw, NULL, 0, &result, err, sizeof(err))) {
      web_copy_vm_error();
      if (!g_rt.error[0]) web_set_error("%s", err);
      return 0;
    }
  }
  return 1;
}

WEB_EXPORT(tmr_web_tick)
WEB_KEEP int tmr_web_tick(double dt) {
  if (!tmr_web_update(dt)) return 0;
  return tmr_web_draw();
}

WEB_EXPORT(tmr_web_key_event)
WEB_KEEP void tmr_web_key_event(const char *name, int down) {
  if (!name || !*name) return;
  char normalized[WEB_KEY_LEN];
  normalize_key(name, normalized, sizeof(normalized));
  if (!down) {
    for (int i = 0; i < g_rt.key_count; i++) {
      if (strcmp(g_rt.keys[i], normalized) == 0) {
        strcpy(g_rt.keys[i], g_rt.keys[--g_rt.key_count]);
        return;
      }
    }
    return;
  }
  if (key_pressed(normalized)) return;
  if (g_rt.key_count >= WEB_MAX_KEYS) return;
  snprintf(g_rt.keys[g_rt.key_count++], WEB_KEY_LEN, "%s", normalized);
}

WEB_EXPORT(tmr_web_pointer_move)
WEB_KEEP void tmr_web_pointer_move(double x, double y) {
  g_rt.mouse_x = x;
  g_rt.mouse_y = y;
  if (g_rt.vm) {
    g_rt.vm->mouse_x = x;
    g_rt.vm->mouse_y = y;
  }
}

WEB_EXPORT(tmr_web_mouse_button)
WEB_KEEP void tmr_web_mouse_button(int button, int down) {
  if (button >= 0 && button < 3) g_rt.mouse_down[button] = down != 0;
}

WEB_EXPORT(tmr_web_touch)
WEB_KEEP void tmr_web_touch(int slot, int down, double x, double y) {
  if (slot < 0 || slot >= 4) return;
  if (down) {
    g_rt.touch_active[slot] = true;
    g_rt.touch_x[slot] = x;
    g_rt.touch_y[slot] = y;
  } else {
    g_rt.touch_active[slot] = false;
    g_rt.touch_x[slot] = 0;
    g_rt.touch_y[slot] = 0;
  }
}

WEB_EXPORT(tmr_web_release_input)
WEB_KEEP void tmr_web_release_input(void) {
  release_input();
}

WEB_EXPORT(tmr_web_focus_lost)
WEB_KEEP void tmr_web_focus_lost(void) {
  g_rt.tab_switched = 1;
  release_input();
}

WEB_EXPORT(tmr_web_focus_gain)
WEB_KEEP void tmr_web_focus_gain(void) {
  release_input();
}

WEB_EXPORT(tmr_web_fullscreen_changed)
WEB_KEEP void tmr_web_fullscreen_changed(void) {
  if (!g_rt.vm || !tmr_value_is_function(g_rt.vm->fullscreen_callback)) return;
  char err[256] = {0};
  Value result = tmr_null();
  vm_call_value(g_rt.vm, g_rt.vm->fullscreen_callback, NULL, 0, &result, err, sizeof(err));
  if (g_rt.vm->had_error) web_copy_vm_error();
}

WEB_EXPORT(tmr_web_audio_state)
WEB_KEEP const double *tmr_web_audio_state(void) {
  static double state[5];
  Vm *vm = g_rt.vm;
  state[0] = vm ? vm->audio_volume : 1.0;
  state[1] = vm ? vm->audio_sfx_volume : 1.0;
  state[2] = vm ? vm->audio_bgm_volume : 1.0;
  state[3] = vm ? (vm->audio_muted_sfx ? 1.0 : 0.0) : 0.0;
  state[4] = vm ? (vm->audio_muted_bgm ? 1.0 : 0.0) : 0.0;
  return state;
}
