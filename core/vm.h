/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR native runtime — virtual machine, loader and coroutine scheduler.
 * Copyright (C) 2026 Time And Time Studio
 */
#ifndef TMR_VM_H
#define TMR_VM_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "value.h"
#include "tslb.h"

typedef struct Vm Vm;
typedef struct TmrThreadPool TmrThreadPool;

typedef struct {
  uint32_t func_idx;
  uint32_t ip;
  Env *env;
  uint8_t ret_reg;
  uint8_t has_ret;
} TmrFrame;

struct TmrExecState {
  TmrFrame *frames;
  int frame_count;
  int frame_cap;
  int suspended;
  int is_coroutine;
  double wake_ms;
  Value return_value;
  struct TmrExecState *next;
};

typedef struct {
  uint32_t name_str;
  uint32_t module_idx;
  uint32_t flags;
  uint32_t arity;
  uint32_t num_slots;
  uint32_t *code;
  uint32_t code_count;
  uint32_t *lines;
  const char *name;
} TmrFunction;

typedef struct {
  const char *name;
  uint32_t init_func;
  uint32_t *public_funcs;
  uint32_t public_count;
  Env *env;
} TmrModule;

typedef struct {
  const char *name;
  uint32_t func_idx;
  ObjFunction *closure;
} TmrPublicFunction;

typedef struct {
  const char *path;
  uint32_t type;
  uint32_t flags;
} TmrAssetRef;

typedef struct TmrSetupStep {
  int percent;
  char message[256];
  int done;
  int ok;
  char error[512];
} TmrSetupStep;

typedef struct TmrEngineOps {
  void *ctx;
  void (*rect)(void *ctx, double x, double y, double w, double h, const char *color,
               double rotation, double scale, double alpha);
  void (*image)(void *ctx, const char *path, double x, double y, double rotation,
                double scale, double alpha, double crop_x, double crop_y,
                double crop_end_x, double crop_end_y);
  void (*get_canvas_size)(void *ctx, double *w, double *h);
  bool (*key)(void *ctx, const char *name);
  void (*text)(void *ctx, const char *str, double x, double y, double size, const char *color);
  double (*text_width)(void *ctx, const char *str, double size);
  void (*fps)(void *ctx, double value);
  void (*request_fullscreen)(void *ctx);
  void (*exit_fullscreen)(void *ctx);
  bool (*has_tab_switched)(void *ctx, bool reset);
  void (*audio_play)(void *ctx, const char *path, const char *type, bool loop);
  void (*audio_stop)(void *ctx, const char *target);
  void (*audio_pause)(void *ctx);
  void (*audio_resume)(void *ctx);
  bool (*mouse_down)(void *ctx, int button);
  bool (*touch_down)(void *ctx, int id);
  double (*touch_x)(void *ctx, int id, bool *valid);
  double (*touch_y)(void *ctx, int id, bool *valid);
  bool (*preload)(void *ctx, const char *path);
  void (*preload_begin)(void *ctx);
  bool (*check_preload)(void *ctx, bool reset);
  bool (*preload_failed)(void *ctx);
  void (*unload)(void *ctx, const char *path);
  /* Installer/setup mode callbacks (NULL for normal games). */
  const char *(*setup_info)(void *ctx, const char *key);
  const char *(*setup_browse_folder)(void *ctx, const char *current);
  int (*setup_install_start)(void *ctx, const char *dest, int desktop, int menu);
  void (*setup_install_step)(void *ctx, TmrSetupStep *out);
  void (*setup_launch)(void *ctx, const char *dest);
  void (*setup_open_folder)(void *ctx, const char *dest);
  void (*setup_quit)(void *ctx);
  void (*setup_window)(void *ctx, const char *action);
  const char *(*setup_text_input)(void *ctx);
  const char *(*setup_uninstall)(void *ctx, const char *dest);
} TmrEngineOps;

struct Vm {
  /* Loaded TSLB image */
  uint8_t *raw_image;
  size_t raw_size;
  char **strings;
  uint32_t string_count;
  uint32_t *string_lens;
  Value *consts;
  uint32_t const_count;
  TmrFunction *functions;
  uint32_t function_count;
  TmrModule *modules;
  uint32_t module_count;
  TmrPublicFunction *publics;
  uint32_t public_count;
  TmrAssetRef *assets;
  uint32_t asset_count;
  uint32_t *lines;
  uint32_t line_count;

  /* Garbage collector */
  Obj *objects;
  size_t bytes_allocated;
  size_t next_gc;
  bool gc_disabled;
  bool loading;
  Value *roots;
  size_t root_count;
  size_t root_cap;

  /* Execution states */
  TmrExecState *states;
  uint32_t instruction_budget;
  bool had_error;
  char error_message[512];
  bool started;

  /* Runtime state */
  double now_ms;
  uint64_t rng_state;
  TmrEngineOps engine;
  bool has_engine;
  double audio_volume;
  double audio_sfx_volume;
  double audio_bgm_volume;
  bool audio_muted_sfx;
  bool audio_muted_bgm;
  double mouse_x;
  double mouse_y;
  Value game_update;
  Value game_draw;
  Value fullscreen_callback;
  bool game_set;
  bool has_tab_switched;
  int target_fps;
  double canvas_width;
  double canvas_height;
  int audio_paused;
  int preload_pending;
  int preload_failed;
  TmrThreadPool *threads;
  /* Profiler hook */
  void (*profile_hook)(void *ctx, uint32_t func_idx, const char *name, int enter, double time_ms);
  void *profile_ctx;
};

/* vm.c */
Vm *vm_create(void);
void vm_destroy(Vm *vm);
int vm_load_tslb(Vm *vm, const uint8_t *data, size_t size, char *err, size_t errlen);
int vm_load_tslb_file(Vm *vm, const char *path, char *err, size_t errlen);
int vm_verify_tslb(Vm *vm, const uint8_t *data, size_t size, char *err, size_t errlen);
int vm_start(Vm *vm, char *err, size_t errlen);
int vm_run_to_completion(Vm *vm, char *err, size_t errlen);
int vm_step(Vm *vm, double now_ms, char *err, size_t errlen);
int vm_call_value(Vm *vm, Value fn, const Value *args, int argc, Value *result, char *err, size_t errlen);
int vm_call_index(Vm *vm, uint32_t func_idx, const Value *args, int argc, Value *result, char *err, size_t errlen);
void vm_set_profile_hook(Vm *vm, void (*hook)(void *, uint32_t, const char *, int, double), void *ctx);
void vm_error(Vm *vm, const char *fmt, ...);
void vm_push_root(Vm *vm, Value v);
void vm_pop_roots(Vm *vm, size_t count);

static inline int vm_has_error(Vm *vm) { return vm->had_error; }

/* gc.c */
void *tmr_alloc(Vm *vm, size_t size);
void *tmr_realloc(Vm *vm, void *ptr, size_t old_size, size_t new_size);
ObjString *tmr_new_string(Vm *vm, const char *chars, size_t len);
ObjString *tmr_new_string_value(Vm *vm, const char *chars);
ObjArray *tmr_new_array(Vm *vm, uint32_t initial_cap);
ObjObject *tmr_new_object(Vm *vm);
Env *tmr_new_env(Vm *vm, Env *parent, uint32_t count);
ObjFunction *tmr_new_function(Vm *vm, uint32_t func_idx, Env *env);
ObjIterator *tmr_new_iterator(Vm *vm, Value source);
ObjNative *tmr_new_native(Vm *vm, Value (*fn)(Vm *, void *, int, const Value *), void *ctx);
void tmr_array_push(Vm *vm, ObjArray *arr, Value value);
void tmr_gc_collect(Vm *vm);
void tmr_gc_mark_value(Vm *vm, Value value);
void tmr_gc_mark_obj(Vm *vm, Obj *obj);
void tmr_gc_mark_roots(Vm *vm);
void tmr_gc_free_all(Vm *vm);

/* stdlib.c */
Value tmr_value_to_string_value(Vm *vm, Value value);
const char *tmr_value_cstr(Vm *vm, Value value, char *buf, size_t buflen);
bool tmr_value_equals(Vm *vm, Value a, Value b, bool strict_eq);
int tmr_value_compare(Vm *vm, Value a, Value b, bool *is_nan);
Value tmr_binary_add(Vm *vm, Value a, Value b);
Value tmr_binary_sub(Value a, Value b);
Value tmr_binary_mul(Value a, Value b);
Value tmr_binary_div(Value a, Value b);
Value tmr_binary_mod(Value a, Value b);
double tmr_to_number(Vm *vm, Value value);
Value tmr_get_property(Vm *vm, Value obj, Value key);
void tmr_set_property(Vm *vm, Value obj, Value key, Value value);
void tmr_print_value(Vm *vm, Value value);
Value tmr_call_builtin(Vm *vm, uint32_t id, const Value *args, int argc);
void tmr_object_set_cstr(Vm *vm, ObjObject *obj, const char *key, Value value);
Value tmr_object_get_cstr(Vm *vm, ObjObject *obj, const char *key);
bool tmr_string_equal_cstr(ObjString *s, const char *cstr);
int tmr_string_utf16_index_to_byte(ObjString *s, uint32_t index, bool *found);
size_t tmr_utf8_encode(uint32_t cp, char *out);

/* threads.c */
void tmr_threads_mark(Vm *vm);
void tmr_threads_poll(Vm *vm);
int tmr_threads_busy(Vm *vm);
void tmr_threads_free(Vm *vm);
Value tmr_thread_create(Vm *vm, uint32_t id, Value handler);
Value tmr_thread_send(Vm *vm, Value target, Value data, Value on_reply);
Value tmr_thread_list(Vm *vm);
Value tmr_thread_stop(Vm *vm, Value target);
char *tmr_value_to_json(Vm *vm, Value value);
Value tmr_json_to_value(Vm *vm, const char *json);

#endif
