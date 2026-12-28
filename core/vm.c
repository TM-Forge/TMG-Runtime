/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR native runtime — TSLB loader, verifier and bytecode VM.
 * Copyright (C) 2026 Time And Time Studio
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>
#include <time.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif
#include "vm.h"

#define TSLB_STR_REF_TAG_MASK 0xffff000000000000ULL
#define TSLB_STR_REF_TAG 0xfff1000000000000ULL

static double vm_profile_time_ms(void);

static uint32_t rd32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint16_t rd16(const uint8_t *p) {
  return (uint16_t)(p[0] | (p[1] << 8));
}

static void set_error(char *err, size_t errlen, const char *fmt, ...) {
  if (!err || errlen == 0) return;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(err, errlen, fmt, ap);
  va_end(ap);
}

void vm_error(Vm *vm, const char *fmt, ...) {
  if (vm->had_error) return;
  vm->had_error = true;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(vm->error_message, sizeof(vm->error_message), fmt, ap);
  va_end(ap);
  fprintf(stderr, "runtime error: %s\n", vm->error_message);
}

/* ------------------------------ verification ------------------------------ */

static int validate_instruction(const tslb_function *fn, uint32_t ins, uint32_t ip,
                                uint32_t const_count, uint32_t func_count,
                                char *err, size_t errlen, const char *fname) {
  uint8_t op = OP_OP(ins), a = OP_A(ins), b = OP_B(ins), c = OP_C(ins);
  uint16_t bx = OP_BX(ins);
  uint32_t slots = fn->num_slots;
  if (op >= OP_MAX) {
    set_error(err, errlen, "%s: unknown opcode %u at ip %u", fname, op, ip);
    return 0;
  }
  #define CHK_REG(r) do { if ((uint32_t)(r) >= slots) { \
    set_error(err, errlen, "%s: register %u out of range at ip %u", fname, (unsigned)(r), ip); return 0; } } while (0)
  #define CHK_CONST(i) do { if ((uint32_t)(i) >= const_count) { \
    set_error(err, errlen, "%s: constant %u out of range at ip %u", fname, (unsigned)(i), ip); return 0; } } while (0)
  #define CHK_JUMP(t) do { if ((uint32_t)(t) >= fn->code_count) { \
    set_error(err, errlen, "%s: jump target %u out of range at ip %u", fname, (unsigned)(t), ip); return 0; } } while (0)
  switch (op) {
    case OP_NOP: break;
    case OP_LOADK: CHK_REG(a); CHK_CONST(bx); break;
    case OP_LOAD_NULL: case OP_LOAD_TRUE: case OP_LOAD_FALSE:
    case OP_CLOSURE: CHK_REG(a); if (op == OP_CLOSURE && bx >= func_count) {
      set_error(err, errlen, "%s: function index %u out of range at ip %u", fname, bx, ip); return 0; } break;
    case OP_LOAD_PUBLIC: CHK_REG(a); CHK_CONST(bx); break;
    case OP_MOVE: case OP_NOT: CHK_REG(a); CHK_REG(b); break;
    case OP_GET_ENV: CHK_REG(a); break;
    case OP_SET_ENV: CHK_REG(a); break;
    case OP_JMP: CHK_JUMP(bx); break;
    case OP_JMP_FALSE: case OP_JMP_TRUE: CHK_REG(a); CHK_JUMP(bx); break;
    case OP_CALL:
      CHK_REG(a); CHK_REG(b);
      if ((uint32_t)b + c >= slots) {
        set_error(err, errlen, "%s: call arguments out of range at ip %u", fname, ip); return 0;
      }
      break;
    case OP_RETURN: CHK_REG(a); break;
    case OP_RETURN_NULL: break;
    case OP_BUILTIN: case OP_ENGINE:
      CHK_REG(a);
      if (c > 0 && (uint32_t)a + c - 1 >= slots) {
        set_error(err, errlen, "%s: call arguments out of range at ip %u", fname, ip); return 0;
      }
      break;
    case OP_ENGINE_GET: CHK_REG(a); break;
    case OP_ENGINE_SET: CHK_REG(b); break;
    case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV: case OP_MOD:
    case OP_EQ: case OP_NEQ: case OP_LT: case OP_LE: case OP_GT: case OP_GE:
    case OP_GET_PROP: case OP_SET_PROP:
      CHK_REG(a); CHK_REG(b); CHK_REG(c); break;
    case OP_NEW_ARRAY:
      CHK_REG(a);
      if (c > 0 && (uint32_t)b + c - 1 >= slots) {
        set_error(err, errlen, "%s: array literal registers out of range at ip %u", fname, ip); return 0;
      }
      break;
    case OP_NEW_OBJECT: CHK_REG(a); break;
    case OP_MAKE_ITER: CHK_REG(a); break;
    case OP_ITER_NEXT: CHK_REG(a); CHK_REG(b); CHK_REG(c); break;
    case OP_WAIT: CHK_REG(a); break;
    default: break;
  }
  #undef CHK_REG
  #undef CHK_CONST
  #undef CHK_JUMP
  return 1;
}

static int verify_raw(const uint8_t *data, size_t size, char *err, size_t errlen) {
  if (!data || size < TSLB_HEADER_SIZE) { set_error(err, errlen, "TSLB file is too small"); return 0; }
  if (memcmp(data, "TSLB", 4) != 0) { set_error(err, errlen, "invalid TSLB magic"); return 0; }
  uint16_t format_ver = rd16(data + 4);
  uint16_t api_ver = rd16(data + 6);
  uint32_t section_count = rd32(data + 8);
  uint32_t file_size = rd32(data + 12);
  if (format_ver != TSLB_FORMAT_VER) { set_error(err, errlen, "unsupported TSLB format version %u", format_ver); return 0; }
  if (api_ver != TSLB_API_VER) { set_error(err, errlen, "unsupported TSLB API version %u", api_ver); return 0; }
  if (file_size != size) { set_error(err, errlen, "TSLB file_size mismatch (%u != %zu)", file_size, size); return 0; }
  if (section_count > TSLB_MAX_SECTIONS) { set_error(err, errlen, "too many TSLB sections"); return 0; }
  if ((size_t)TSLB_HEADER_SIZE + (size_t)section_count * TSLB_SECTION_ENTRY_SIZE > size) {
    set_error(err, errlen, "TSLB section table out of bounds"); return 0;
  }
  tslb_section secs[TSLB_MAX_SECTIONS];
  for (uint32_t i = 0; i < section_count; i++) {
    const uint8_t *p = data + TSLB_HEADER_SIZE + i * TSLB_SECTION_ENTRY_SIZE;
    secs[i].id = rd32(p); secs[i].offset = rd32(p + 4);
    secs[i].size = rd32(p + 8); secs[i].count = rd32(p + 12);
    if ((uint64_t)secs[i].offset + secs[i].size > size) {
      set_error(err, errlen, "TSLB section %u out of bounds", i); return 0;
    }
  }
  #define FIND_SEC(sid) ({ tslb_section *found = NULL; for (uint32_t i = 0; i < section_count; i++) \
    if (secs[i].id == (sid)) { found = &secs[i]; break; } found; })
  tslb_section *str_sec = FIND_SEC(TSLB_SEC_STRINGS);
  tslb_section *const_sec = FIND_SEC(TSLB_SEC_CONSTANTS);
  tslb_section *fn_sec = FIND_SEC(TSLB_SEC_FUNCTIONS);
  tslb_section *mod_sec = FIND_SEC(TSLB_SEC_MODULES);
  tslb_section *asset_sec = FIND_SEC(TSLB_SEC_ASSET_REFS);
  tslb_section *line_sec = FIND_SEC(TSLB_SEC_LINES);
  if (!fn_sec || !mod_sec || !line_sec) { set_error(err, errlen, "TSLB missing required sections"); return 0; }
  uint32_t string_count = str_sec ? str_sec->count : 0;
  if (string_count > TSLB_MAX_STRINGS) { set_error(err, errlen, "too many strings"); return 0; }
  if (str_sec) {
    uint32_t p = 0;
    for (uint32_t i = 0; i < str_sec->count; i++) {
      if (p + 4 > str_sec->size) { set_error(err, errlen, "truncated string table"); return 0; }
      uint32_t len = rd32(data + str_sec->offset + p); p += 4;
      if ((uint64_t)p + len > str_sec->size) { set_error(err, errlen, "truncated string data"); return 0; }
      p += len;
    }
    if (p != str_sec->size) { set_error(err, errlen, "trailing bytes in string section"); return 0; }
  }
  uint32_t const_count = const_sec ? const_sec->count : 0;
  if (const_count > TSLB_MAX_CONSTANTS) { set_error(err, errlen, "too many constants"); return 0; }
  if (const_sec && const_sec->size != const_count * 8u) { set_error(err, errlen, "invalid constants section size"); return 0; }
  if (const_sec) {
    for (uint32_t i = 0; i < const_count; i++) {
      uint64_t raw;
      memcpy(&raw, data + const_sec->offset + i * 8, 8);
      if ((raw & TSLB_STR_REF_TAG_MASK) == TSLB_STR_REF_TAG) {
        uint32_t idx = (uint32_t)(raw & 0xffffffffULL);
        if (idx >= string_count) { set_error(err, errlen, "string constant %u out of range", idx); return 0; }
      } else if ((raw & TMR_QNAN) == TMR_QNAN) {
        if (raw != TMR_TAG_NULL && raw != TMR_TAG_FALSE && raw != TMR_TAG_TRUE) {
          set_error(err, errlen, "constant %u has an invalid NaN-box tag", i);
          return 0;
        }
      }
    }
  }
  if (fn_sec->count > TSLB_MAX_FUNCTIONS) { set_error(err, errlen, "too many functions"); return 0; }
  if ((uint64_t)fn_sec->size < (uint64_t)fn_sec->count * TSLB_FUNCTION_SIZE) {
    set_error(err, errlen, "truncated function table"); return 0;
  }
  uint32_t line_count = line_sec ? line_sec->count : 0;
  if (line_sec && line_sec->size < (uint64_t)line_count * 4u) { set_error(err, errlen, "truncated line table"); return 0; }
  uint32_t module_count = mod_sec->count;
  if ((uint64_t)mod_sec->size < (uint64_t)module_count * 16u) { set_error(err, errlen, "truncated module table"); return 0; }
  for (uint32_t i = 0; i < module_count; i++) {
    const uint8_t *p = data + mod_sec->offset + i * 16u;
    uint32_t name_str = rd32(p), init_func = rd32(p + 4), pub_start = rd32(p + 8), pub_count = rd32(p + 12);
    if (name_str >= string_count) { set_error(err, errlen, "module name string out of range"); return 0; }
    if (init_func >= fn_sec->count) { set_error(err, errlen, "module init function out of range"); return 0; }
    if ((uint64_t)pub_start + (uint64_t)pub_count * 4u > mod_sec->size) {
      set_error(err, errlen, "module public function list out of range"); return 0;
    }
    for (uint32_t j = 0; j < pub_count; j++) {
      uint32_t fi = rd32(data + mod_sec->offset + pub_start + j * 4u);
      if (fi >= fn_sec->count) { set_error(err, errlen, "module public function out of range"); return 0; }
    }
  }
  if (asset_sec) {
    if (asset_sec->size != asset_sec->count * TSLB_ASSET_SIZE) { set_error(err, errlen, "invalid asset section size"); return 0; }
    for (uint32_t i = 0; i < asset_sec->count; i++) {
      uint32_t path = rd32(data + asset_sec->offset + i * TSLB_ASSET_SIZE);
      if (path >= string_count) { set_error(err, errlen, "asset path string out of range"); return 0; }
    }
  }
  for (uint32_t i = 0; i < fn_sec->count; i++) {
    const uint8_t *p = data + fn_sec->offset + i * TSLB_FUNCTION_SIZE;
    tslb_function fn;
    fn.name_str = rd32(p); fn.module_idx = rd32(p + 4); fn.flags = rd32(p + 8);
    fn.arity = rd32(p + 12); fn.num_slots = rd32(p + 16); fn.code_offset = rd32(p + 20);
    fn.code_count = rd32(p + 24); fn.line_start = rd32(p + 28);
    if (fn.name_str >= string_count) { set_error(err, errlen, "function %u name string out of range", i); return 0; }
    if (fn.module_idx >= module_count) { set_error(err, errlen, "function %u module index out of range", i); return 0; }
    if (fn.num_slots > 255) { set_error(err, errlen, "function %u uses too many slots", i); return 0; }
    if (fn.arity > fn.num_slots) { set_error(err, errlen, "function %u arity exceeds slots", i); return 0; }
    if ((uint64_t)fn.code_offset + (uint64_t)fn.code_count * 4u > fn_sec->size) {
      set_error(err, errlen, "function %u code out of bounds", i); return 0;
    }
    if ((uint64_t)fn.line_start + fn.code_count > line_count) {
      set_error(err, errlen, "function %u lines out of bounds", i); return 0;
    }
    if (fn.code_count == 0) { set_error(err, errlen, "function %u has no code", i); return 0; }
    for (uint32_t ip = 0; ip < fn.code_count; ip++) {
      uint32_t ins = rd32(data + fn_sec->offset + fn.code_offset + ip * 4u);
      if (!validate_instruction(&fn, ins, ip, const_count, fn_sec->count, err, errlen, "tslb")) return 0;
      uint8_t op = OP_OP(ins);
      if (op == OP_LOADK || op == OP_LOAD_PUBLIC) {
        uint16_t bx = OP_BX(ins);
        uint64_t raw;
        memcpy(&raw, data + const_sec->offset + bx * 8u, 8);
        if (op == OP_LOAD_PUBLIC) {
          if ((raw & TSLB_STR_REF_TAG_MASK) != TSLB_STR_REF_TAG) {
            set_error(err, errlen, "LOAD_PUBLIC constant %u is not a string", bx); return 0;
          }
        }
      }
    }
  }
  for (uint32_t i = 0; i < module_count; i++) {
    const uint8_t *p = data + mod_sec->offset + i * 16u;
    uint32_t init_func = rd32(p + 4);
    const uint8_t *fp = data + fn_sec->offset + init_func * TSLB_FUNCTION_SIZE;
    uint32_t flags = rd32(fp + 8);
    if (!(flags & TSLB_FUNC_SCRIPT)) { set_error(err, errlen, "module %u init is not a script function", i); return 0; }
  }
  #undef FIND_SEC
  return 1;
}

int vm_verify_tslb(Vm *vm, const uint8_t *data, size_t size, char *err, size_t errlen) {
  (void)vm;
  return verify_raw(data, size, err, errlen);
}

/* ------------------------------- lifecycle ------------------------------- */

static uint64_t vm_splitmix64(uint64_t x) {
  x += 0x9e3779b97f4a7c15ULL;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
  return x ^ (x >> 31);
}

/* Seed each VM from OS entropy plus per-VM/per-process state so random() is
 * not a fixed sequence replayed every time an exported game opens. */
static uint64_t g_vm_seed_counter = 0;
static uint64_t vm_seed_rng(const Vm *vm) {
  uint64_t seed = 0;
#ifdef _WIN32
  LARGE_INTEGER qpc;
  QueryPerformanceCounter(&qpc);
  seed ^= (uint64_t)qpc.QuadPart;
  seed ^= (uint64_t)GetTickCount64() * 0x9e3779b97f4a7c15ULL;
  seed ^= ((uint64_t)GetCurrentProcessId() << 32) ^ (uint64_t)GetCurrentThreadId();
#else
  int fd = open("/dev/urandom", O_RDONLY);
  if (fd >= 0) {
    ssize_t got = read(fd, &seed, sizeof(seed));
    close(fd);
    if (got != (ssize_t)sizeof(seed)) seed = 0;
  }
  if (!seed) {
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) == 0) {
      seed = ((uint64_t)ts.tv_sec * 1000000007ULL) ^ (uint64_t)ts.tv_nsec;
    }
    seed ^= ((uint64_t)getpid() << 32);
  }
#endif
  seed ^= (uint64_t)(uintptr_t)vm;
  seed ^= __atomic_fetch_add(&g_vm_seed_counter, 0x9e3779b97f4a7c15ULL, __ATOMIC_RELAXED);
  seed = vm_splitmix64(seed);
  if (seed == 0) seed = 0x9e3779b97f4a7c15ULL;
  return seed;
}

Vm *vm_create(void) {
  Vm *vm = (Vm *)calloc(1, sizeof(Vm));
  if (!vm) abort();
  vm->next_gc = 1024 * 1024;
  vm->rng_state = vm_seed_rng(vm);
  vm->audio_volume = 1.0;
  vm->audio_sfx_volume = 1.0;
  vm->audio_bgm_volume = 1.0;
  vm->game_update = tmr_null();
  vm->game_draw = tmr_null();
  vm->fullscreen_callback = tmr_null();
  vm->target_fps = 60;
  vm->canvas_width = 1280;
  vm->canvas_height = 720;
  return vm;
}

static void free_state(TmrExecState *state) {
  if (!state) return;
  free(state->frames);
  free(state);
}

static void free_all_states(Vm *vm) {
  TmrExecState *s = vm->states;
  while (s) {
    TmrExecState *next = s->next;
    free_state(s);
    s = next;
  }
  vm->states = NULL;
}

void vm_destroy(Vm *vm) {
  if (!vm) return;
  tmr_threads_free(vm);
  free_all_states(vm);
  tmr_gc_free_all(vm);
  if (vm->strings) {
    for (uint32_t i = 0; i < vm->string_count; i++) free(vm->strings[i]);
    free(vm->strings);
  }
  free(vm->string_lens);
  free(vm->consts);
  if (vm->functions) {
    for (uint32_t i = 0; i < vm->function_count; i++) {
      free(vm->functions[i].code);
      free(vm->functions[i].lines);
    }
    free(vm->functions);
  }
  if (vm->modules) {
    for (uint32_t i = 0; i < vm->module_count; i++) free(vm->modules[i].public_funcs);
    free(vm->modules);
  }
  free(vm->publics);
  free(vm->assets);
  free(vm->lines);
  free(vm->raw_image);
  free(vm->roots);
  free(vm);
}

int vm_load_tslb(Vm *vm, const uint8_t *data, size_t size, char *err, size_t errlen) {
  if (!verify_raw(data, size, err, errlen)) return 0;
  vm->loading = true;
  vm->raw_image = (uint8_t *)malloc(size ? size : 1);
  if (!vm->raw_image) abort();
  memcpy(vm->raw_image, data, size);
  vm->raw_size = size;
  const uint8_t *buf = vm->raw_image;
  uint32_t section_count = rd32(buf + 8);
  tslb_section secs[TSLB_MAX_SECTIONS];
  for (uint32_t i = 0; i < section_count; i++) {
    const uint8_t *p = buf + TSLB_HEADER_SIZE + i * TSLB_SECTION_ENTRY_SIZE;
    secs[i].id = rd32(p); secs[i].offset = rd32(p + 4);
    secs[i].size = rd32(p + 8); secs[i].count = rd32(p + 12);
  }
  #define FIND_SEC(sid) ({ tslb_section *found = NULL; for (uint32_t i = 0; i < section_count; i++) \
    if (secs[i].id == (sid)) { found = &secs[i]; break; } found; })
  tslb_section *str_sec = FIND_SEC(TSLB_SEC_STRINGS);
  tslb_section *const_sec = FIND_SEC(TSLB_SEC_CONSTANTS);
  tslb_section *fn_sec = FIND_SEC(TSLB_SEC_FUNCTIONS);
  tslb_section *mod_sec = FIND_SEC(TSLB_SEC_MODULES);
  tslb_section *asset_sec = FIND_SEC(TSLB_SEC_ASSET_REFS);
  tslb_section *line_sec = FIND_SEC(TSLB_SEC_LINES);

  vm->string_count = str_sec ? str_sec->count : 0;
  vm->strings = (char **)calloc(vm->string_count ? vm->string_count : 1, sizeof(char *));
  vm->string_lens = (uint32_t *)calloc(vm->string_count ? vm->string_count : 1, sizeof(uint32_t));
  if (str_sec) {
    uint32_t p = 0;
    for (uint32_t i = 0; i < vm->string_count; i++) {
      uint32_t len = rd32(buf + str_sec->offset + p); p += 4;
      char *s = (char *)malloc(len + 1);
      if (!s) abort();
      memcpy(s, buf + str_sec->offset + p, len);
      s[len] = '\0';
      vm->strings[i] = s;
      vm->string_lens[i] = len;
      p += len;
    }
  }
  vm->const_count = const_sec ? const_sec->count : 0;
  vm->consts = (Value *)calloc(vm->const_count ? vm->const_count : 1, sizeof(Value));
  if (const_sec) {
    for (uint32_t i = 0; i < vm->const_count; i++) {
      uint64_t raw;
      memcpy(&raw, buf + const_sec->offset + i * 8u, 8);
      if ((raw & TSLB_STR_REF_TAG_MASK) == TSLB_STR_REF_TAG) {
        uint32_t idx = (uint32_t)(raw & 0xffffffffULL);
        ObjString *s = tmr_new_string(vm, vm->strings[idx], vm->string_lens[idx]);
        vm->consts[i] = tmr_obj_value(s);
      } else {
        vm->consts[i] = (Value)raw;
      }
    }
  }
  vm->line_count = line_sec ? line_sec->count : 0;
  vm->lines = (uint32_t *)calloc(vm->line_count ? vm->line_count : 1, sizeof(uint32_t));
  if (line_sec) {
    for (uint32_t i = 0; i < vm->line_count; i++) vm->lines[i] = rd32(buf + line_sec->offset + i * 4u);
  }
  vm->function_count = fn_sec ? fn_sec->count : 0;
  vm->functions = (TmrFunction *)calloc(vm->function_count ? vm->function_count : 1, sizeof(TmrFunction));
  for (uint32_t i = 0; i < vm->function_count; i++) {
    const uint8_t *p = buf + fn_sec->offset + i * TSLB_FUNCTION_SIZE;
    TmrFunction *fn = &vm->functions[i];
    fn->name_str = rd32(p); fn->module_idx = rd32(p + 4); fn->flags = rd32(p + 8);
    fn->arity = rd32(p + 12); fn->num_slots = rd32(p + 16);
    uint32_t code_offset = rd32(p + 20);
    fn->code_count = rd32(p + 24);
    fn->name = (fn->name_str < vm->string_count) ? vm->strings[fn->name_str] : "?";
    fn->code = (uint32_t *)calloc(fn->code_count ? fn->code_count : 1, sizeof(uint32_t));
    fn->lines = (uint32_t *)calloc(fn->code_count ? fn->code_count : 1, sizeof(uint32_t));
    for (uint32_t j = 0; j < fn->code_count; j++) {
      fn->code[j] = rd32(buf + fn_sec->offset + code_offset + j * 4u);
    }
    if (line_sec) {
      uint32_t line_start = rd32(p + 28);
      for (uint32_t j = 0; j < fn->code_count; j++) {
        uint32_t li = line_start + j;
        fn->lines[j] = li < vm->line_count ? vm->lines[li] : 1;
      }
    } else {
      for (uint32_t j = 0; j < fn->code_count; j++) fn->lines[j] = 1;
    }
  }
  vm->module_count = mod_sec ? mod_sec->count : 0;
  vm->modules = (TmrModule *)calloc(vm->module_count ? vm->module_count : 1, sizeof(TmrModule));
  uint32_t public_total = 0;
  for (uint32_t i = 0; i < vm->module_count; i++) {
    const uint8_t *p = buf + mod_sec->offset + i * 16u;
    uint32_t name_str = rd32(p), init_func = rd32(p + 4), pub_start = rd32(p + 8), pub_count = rd32(p + 12);
    TmrModule *m = &vm->modules[i];
    m->name = (name_str < vm->string_count) ? vm->strings[name_str] : "?";
    m->init_func = init_func;
    m->public_count = pub_count;
    m->public_funcs = pub_count ? (uint32_t *)calloc(pub_count, sizeof(uint32_t)) : NULL;
    for (uint32_t j = 0; j < pub_count; j++) {
      m->public_funcs[j] = rd32(buf + mod_sec->offset + pub_start + j * 4u);
    }
    m->env = tmr_new_env(vm, NULL, vm->functions[init_func].num_slots);
    public_total += pub_count;
  }
  vm->public_count = public_total;
  vm->publics = (TmrPublicFunction *)calloc(public_total ? public_total : 1, sizeof(TmrPublicFunction));
  uint32_t pi = 0;
  for (uint32_t i = 0; i < vm->module_count; i++) {
    TmrModule *m = &vm->modules[i];
    for (uint32_t j = 0; j < m->public_count; j++) {
      uint32_t fi = m->public_funcs[j];
      ObjFunction *closure = tmr_new_function(vm, fi, m->env);
      vm->publics[pi].name = vm->functions[fi].name;
      vm->publics[pi].func_idx = fi;
      vm->publics[pi].closure = closure;
      pi++;
    }
  }
  vm->asset_count = asset_sec ? asset_sec->count : 0;
  vm->assets = (TmrAssetRef *)calloc(vm->asset_count ? vm->asset_count : 1, sizeof(TmrAssetRef));
  for (uint32_t i = 0; i < vm->asset_count; i++) {
    const uint8_t *p = buf + asset_sec->offset + i * TSLB_ASSET_SIZE;
    uint32_t path_str = rd32(p);
    vm->assets[i].path = (path_str < vm->string_count) ? vm->strings[path_str] : "";
    vm->assets[i].type = rd32(p + 4);
    vm->assets[i].flags = rd32(p + 8);
  }
  #undef FIND_SEC
  vm->loading = false;
  return 1;
}

int vm_load_tslb_file(Vm *vm, const char *path, char *err, size_t errlen) {
  FILE *f = fopen(path, "rb");
  if (!f) { set_error(err, errlen, "cannot open TSLB file: %s", path); return 0; }
  if (fseek(f, 0, SEEK_END) != 0) { fclose(f); set_error(err, errlen, "cannot seek TSLB file"); return 0; }
  long sz = ftell(f);
  if (sz < 0) { fclose(f); set_error(err, errlen, "cannot size TSLB file"); return 0; }
  rewind(f);
  uint8_t *data = (uint8_t *)malloc((size_t)sz ? (size_t)sz : 1);
  if (!data) abort();
  size_t got = fread(data, 1, (size_t)sz, f);
  fclose(f);
  if (got != (size_t)sz) { free(data); set_error(err, errlen, "short read on TSLB file"); return 0; }
  int ok = vm_load_tslb(vm, data, got, err, errlen);
  free(data);
  return ok;
}

/* ------------------------------ execution -------------------------------- */

static TmrExecState *state_new(Vm *vm) {
  TmrExecState *s = (TmrExecState *)calloc(1, sizeof(TmrExecState));
  if (!s) abort();
  s->return_value = tmr_null();
  s->next = vm->states;
  vm->states = s;
  return s;
}

static void state_remove(Vm *vm, TmrExecState *state) {
  TmrExecState **pp = &vm->states;
  while (*pp) {
    if (*pp == state) { *pp = state->next; return; }
    pp = &(*pp)->next;
  }
}

static void state_free(Vm *vm, TmrExecState *state) {
  state_remove(vm, state);
  free_state(state);
}

static void state_push_frame(TmrExecState *state, uint32_t func_idx, Env *env, uint8_t ret_reg, uint8_t has_ret) {
  if (state->frame_count >= state->frame_cap) {
    int new_cap = state->frame_cap < 8 ? 8 : state->frame_cap * 2;
    state->frames = (TmrFrame *)realloc(state->frames, (size_t)new_cap * sizeof(TmrFrame));
    if (!state->frames) abort();
    state->frame_cap = new_cap;
  }
  TmrFrame *f = &state->frames[state->frame_count++];
  f->func_idx = func_idx;
  f->ip = 0;
  f->env = env;
  f->ret_reg = ret_reg;
  f->has_ret = has_ret;
}

static int find_public(Vm *vm, ObjString *name, uint32_t *out_idx) {
  for (uint32_t i = 0; i < vm->public_count; i++) {
    if (tmr_string_equal_cstr(name, vm->publics[i].name)) { *out_idx = i; return 1; }
  }
  return 0;
}

static Env *env_walk(Env *env, uint32_t depth) {
  for (uint32_t i = 0; i < depth && env; i++) env = env->parent;
  return env;
}

static uint32_t local_utf8_decode(const uint8_t *s, size_t len, size_t *advance) {
  uint8_t c = s[0];
  if (c < 0x80 || len == 0) { *advance = 1; return c; }
  if ((c >> 5) == 0x6 && len >= 2) {
    *advance = 2;
    return ((uint32_t)(c & 0x1f) << 6) | (uint32_t)(s[1] & 0x3f);
  }
  if ((c >> 4) == 0xe && len >= 3) {
    *advance = 3;
    return ((uint32_t)(c & 0x0f) << 12) | ((uint32_t)(s[1] & 0x3f) << 6) | (uint32_t)(s[2] & 0x3f);
  }
  if ((c >> 3) == 0x1e && len >= 4) {
    *advance = 4;
    return ((uint32_t)(c & 0x07) << 18) | ((uint32_t)(s[1] & 0x3f) << 12) |
           ((uint32_t)(s[2] & 0x3f) << 6) | (uint32_t)(s[3] & 0x3f);
  }
  *advance = 1;
  return c;
}

static const char *arg_cstr(Vm *vm, Value v, char *buf, size_t len) {
  return tmr_value_cstr(vm, v, buf, len);
}

static void engine_default_rect(Vm *vm, const Value *args, int argc) {
  if (vm->has_engine && vm->engine.rect) {
    char cbuf[64];
    const char *color = argc > 4 ? arg_cstr(vm, args[4], cbuf, sizeof(cbuf)) : "#000000";
    double x = argc > 0 ? tmr_to_number(vm, args[0]) : 0;
    double y = argc > 1 ? tmr_to_number(vm, args[1]) : 0;
    double w = argc > 2 ? tmr_to_number(vm, args[2]) : 0;
    double h = argc > 3 ? tmr_to_number(vm, args[3]) : 0;
    double rot = argc > 5 ? tmr_to_number(vm, args[5]) : 0;
    double scale = argc > 6 ? tmr_to_number(vm, args[6]) : 1;
    double alpha = argc > 7 ? tmr_to_number(vm, args[7]) : -1; /* -1 = use color alpha */
    vm->engine.rect(vm->engine.ctx, x, y, w, h, color, rot, scale, alpha);
  }
}

static Value engine_call(Vm *vm, uint32_t id, const Value *args, int argc) {
  char buf[1024], buf2[1024];
  switch (id) {
    case EI_RECT:
      engine_default_rect(vm, args, argc);
      return tmr_null();
    case EI_IMAGE: {
      if (vm->has_engine && vm->engine.image) {
        const char *path = argc > 0 ? arg_cstr(vm, args[0], buf, sizeof(buf)) : "";
        double x = argc > 1 ? tmr_to_number(vm, args[1]) : 0;
        double y = argc > 2 ? tmr_to_number(vm, args[2]) : 0;
        double rot = argc > 3 ? tmr_to_number(vm, args[3]) : 0;
        double scale = argc > 4 ? tmr_to_number(vm, args[4]) : 1;
        double alpha = argc > 5 ? tmr_to_number(vm, args[5]) : 1;
        double cx = argc > 6 ? tmr_to_number(vm, args[6]) : 0;
        double cy = argc > 7 ? tmr_to_number(vm, args[7]) : 0;
        double cex = argc > 8 ? tmr_to_number(vm, args[8]) : 0;
        double cey = argc > 9 ? tmr_to_number(vm, args[9]) : 0;
        vm->engine.image(vm->engine.ctx, path, x, y, rot, scale, alpha, cx, cy, cex, cey);
      }
      return tmr_null();
    }
    case EI_GET_CANVAS_SIZE: {
      double w = vm->canvas_width, h = vm->canvas_height;
      if (vm->has_engine && vm->engine.get_canvas_size) vm->engine.get_canvas_size(vm->engine.ctx, &w, &h);
      ObjObject *o = tmr_new_object(vm);
      vm_push_root(vm, tmr_obj_value(o));
      tmr_object_set_cstr(vm, o, "width", tmr_number(w));
      tmr_object_set_cstr(vm, o, "height", tmr_number(h));
      vm_pop_roots(vm, 1);
      return tmr_obj_value(o);
    }
    case EI_KEY: {
      const char *name = argc > 0 ? arg_cstr(vm, args[0], buf, sizeof(buf)) : "";
      bool pressed = (vm->has_engine && vm->engine.key) ? vm->engine.key(vm->engine.ctx, name) : false;
      return tmr_bool(pressed);
    }
    case EI_TEXT: {
      if (vm->has_engine && vm->engine.text) {
        const char *str = argc > 0 ? arg_cstr(vm, args[0], buf, sizeof(buf)) : "";
        double x = argc > 1 ? tmr_to_number(vm, args[1]) : 0;
        double y = argc > 2 ? tmr_to_number(vm, args[2]) : 0;
        double size = argc > 3 ? tmr_to_number(vm, args[3]) : 16;
        const char *color = argc > 4 ? arg_cstr(vm, args[4], buf2, sizeof(buf2)) : "#ffffff";
        vm->engine.text(vm->engine.ctx, str, x, y, size, color);
      }
      return tmr_null();
    }
    case EI_TEXT_WIDTH: {
      double w = 0;
      if (vm->has_engine && vm->engine.text_width) {
        const char *str = argc > 0 ? arg_cstr(vm, args[0], buf, sizeof(buf)) : "";
        double size = argc > 1 ? tmr_to_number(vm, args[1]) : 16;
        w = vm->engine.text_width(vm->engine.ctx, str, size);
      }
      return tmr_number(w);
    }
    case EI_SET_GAME: {
      if (argc > 0 && tmr_value_is_object(args[0])) {
        ObjObject *o = TMR_AS_OBJECT(args[0]);
        Value upd = tmr_object_get_cstr(vm, o, "update");
        Value drw = tmr_object_get_cstr(vm, o, "draw");
        if (tmr_value_is_function(upd)) vm->game_update = upd;
        if (tmr_value_is_function(drw)) vm->game_draw = drw;
        vm->game_set = true;
      }
      return tmr_null();
    }
    case EI_FPS: {
      double v = argc > 0 ? tmr_to_number(vm, args[0]) : 60;
      vm->target_fps = (int)v;
      if (vm->has_engine && vm->engine.fps) vm->engine.fps(vm->engine.ctx, v);
      return tmr_null();
    }
    case EI_REQUEST_FULLSCREEN:
      if (vm->has_engine && vm->engine.request_fullscreen) vm->engine.request_fullscreen(vm->engine.ctx);
      return tmr_null();
    case EI_EXIT_FULLSCREEN:
      if (vm->has_engine && vm->engine.exit_fullscreen) vm->engine.exit_fullscreen(vm->engine.ctx);
      return tmr_null();
    case EI_SET_FULLSCREEN_CALLBACK:
      if (argc > 0) vm->fullscreen_callback = args[0];
      return tmr_null();
    case EI_HAS_TAB_SWITCHED: {
      bool reset = false;
      if (argc > 0 && !tmr_truthy(args[0])) reset = true;
      bool result = vm->has_tab_switched;
      if (vm->has_engine && vm->engine.has_tab_switched) result = vm->engine.has_tab_switched(vm->engine.ctx, reset);
      else if (reset) vm->has_tab_switched = false;
      return tmr_bool(result);
    }
    case EI_PRELOAD: {
      if (argc > 0) {
        Value arg = args[0];
        if (vm->has_engine && vm->engine.preload_begin) vm->engine.preload_begin(vm->engine.ctx);
        if (vm->has_engine && vm->engine.preload) {
          if (tmr_value_is_string(arg)) {
            if (!vm->engine.preload(vm->engine.ctx, TMR_AS_STRING(arg)->chars)) vm->preload_failed++;
          } else if (tmr_value_is_array(arg)) {
            ObjArray *arr = TMR_AS_ARRAY(arg);
            for (uint32_t i = 0; i < arr->len; i++) {
              if (tmr_value_is_string(arr->items[i])) {
                if (!vm->engine.preload(vm->engine.ctx, TMR_AS_STRING(arr->items[i])->chars)) vm->preload_failed++;
              }
            }
          }
        }
      }
      return tmr_null();
    }
    case EI_CHECKPRELOAD: {
      bool reset = false;
      if (argc > 0 && !tmr_truthy(args[0])) reset = true;
      bool done = vm->preload_pending == 0;
      if (vm->has_engine && vm->engine.check_preload) {
        done = vm->engine.check_preload(vm->engine.ctx, reset);
      } else if (reset) {
        vm->preload_pending = 0;
        vm->preload_failed = 0;
      }
      return tmr_bool(done);
    }
    case EI_PRELOADFAILED:
      if (vm->has_engine && vm->engine.preload_failed) {
        return tmr_bool(vm->engine.preload_failed(vm->engine.ctx));
      }
      return tmr_bool(vm->preload_failed > 0);
    case EI_UNLOAD:
      if (vm->has_engine && vm->engine.unload && argc > 0) {
        vm->engine.unload(vm->engine.ctx, arg_cstr(vm, args[0], buf, sizeof(buf)));
      }
      return tmr_null();
    case EI_AUDIO_PLAY: {
      const char *path = argc > 0 ? arg_cstr(vm, args[0], buf, sizeof(buf)) : "";
      const char *type = argc > 1 ? arg_cstr(vm, args[1], buf2, sizeof(buf2)) : "sfx";
      bool loop = argc > 2 ? tmr_truthy(args[2]) : (strcmp(type, "bgm") == 0);
      if (vm->has_engine && vm->engine.audio_play) vm->engine.audio_play(vm->engine.ctx, path, type, loop);
      return tmr_null();
    }
    case EI_AUDIO_STOP: {
      const char *target = argc > 0 ? arg_cstr(vm, args[0], buf, sizeof(buf)) : "";
      if (vm->has_engine && vm->engine.audio_stop) vm->engine.audio_stop(vm->engine.ctx, target);
      return tmr_null();
    }
    case EI_AUDIO_PAUSE:
      vm->audio_paused = 1;
      if (vm->has_engine && vm->engine.audio_pause) vm->engine.audio_pause(vm->engine.ctx);
      return tmr_null();
    case EI_AUDIO_RESUME:
      vm->audio_paused = 0;
      if (vm->has_engine && vm->engine.audio_resume) vm->engine.audio_resume(vm->engine.ctx);
      return tmr_null();
    case EI_MOUSE_DOWN: {
      int button = argc > 0 ? (int)tmr_to_number(vm, args[0]) : 0;
      bool down = (vm->has_engine && vm->engine.mouse_down) ? vm->engine.mouse_down(vm->engine.ctx, button) : false;
      return tmr_bool(down);
    }
    case EI_TOUCH_DOWN: {
      int finger = argc > 0 ? (int)tmr_to_number(vm, args[0]) : 0;
      bool down = (vm->has_engine && vm->engine.touch_down) ? vm->engine.touch_down(vm->engine.ctx, finger) : false;
      return tmr_bool(down);
    }
    case EI_TOUCH_X: case EI_TOUCH_Y: {
      int finger = argc > 0 ? (int)tmr_to_number(vm, args[0]) : 0;
      bool valid = false;
      double v = 0;
      if (vm->has_engine && (id == EI_TOUCH_X ? vm->engine.touch_x : vm->engine.touch_y)) {
        v = id == EI_TOUCH_X ? vm->engine.touch_x(vm->engine.ctx, finger, &valid)
                             : vm->engine.touch_y(vm->engine.ctx, finger, &valid);
      }
      if (!valid) {
        vm_error(vm, "touch.%s(%d): finger is not touching", id == EI_TOUCH_X ? "x" : "y", finger);
        return tmr_null();
      }
      return tmr_number(v);
    }
    case EI_HITBOX: {
      if (argc < 6) return tmr_bool(false);
      for (int i = 0; i < 6; i++) {
        if (!TMR_IS_NUMBER(args[i]) || !isfinite(tmr_as_number(args[i]))) return tmr_bool(false);
      }
      double x = tmr_as_number(args[0]);
      double y = tmr_as_number(args[1]);
      double bx = tmr_as_number(args[2]);
      double by = tmr_as_number(args[3]);
      double bw = tmr_as_number(args[4]);
      double bh = tmr_as_number(args[5]);
      if (!(bw > 0) || !(bh > 0)) return tmr_bool(false);
      bool inside = x >= bx && x < bx + bw && y >= by && y < by + bh;
      return tmr_bool(inside);
    }
    case EI_CHECKHIT: {
      if (argc < 8) return tmr_bool(false);
      for (int i = 0; i < 8; i++) {
        if (!TMR_IS_NUMBER(args[i]) || !isfinite(tmr_as_number(args[i]))) return tmr_bool(false);
      }
      double ax = tmr_as_number(args[0]);
      double ay = tmr_as_number(args[1]);
      double aw = tmr_as_number(args[2]);
      double ah = tmr_as_number(args[3]);
      double bx = tmr_as_number(args[4]);
      double by = tmr_as_number(args[5]);
      double bw = tmr_as_number(args[6]);
      double bh = tmr_as_number(args[7]);
      if (!(aw > 0) || !(ah > 0) || !(bw > 0) || !(bh > 0)) return tmr_bool(false);
      bool overlap = ax < bx + bw && ax + aw > bx && ay < by + bh && ay + ah > by;
      return tmr_bool(overlap);
    }
    case EI_SETUP_INFO: {
      const char *key = argc > 0 ? arg_cstr(vm, args[0], buf, sizeof(buf)) : "";
      const char *value = (vm->has_engine && vm->engine.setup_info)
                              ? vm->engine.setup_info(vm->engine.ctx, key)
                              : "";
      return tmr_obj_value(tmr_new_string_value(vm, value ? value : ""));
    }
    case EI_SETUP_BROWSE_FOLDER: {
      const char *current = argc > 0 ? arg_cstr(vm, args[0], buf, sizeof(buf)) : "";
      const char *value = (vm->has_engine && vm->engine.setup_browse_folder)
                              ? vm->engine.setup_browse_folder(vm->engine.ctx, current)
                              : "";
      return tmr_obj_value(tmr_new_string_value(vm, value ? value : ""));
    }
    case EI_SETUP_INSTALL_START: {
      const char *dest = argc > 0 ? arg_cstr(vm, args[0], buf, sizeof(buf)) : "";
      int desktop = argc > 1 && tmr_truthy(args[1]);
      int menu = argc > 2 && tmr_truthy(args[2]);
      int ok = (vm->has_engine && vm->engine.setup_install_start)
                   ? vm->engine.setup_install_start(vm->engine.ctx, dest, desktop, menu)
                   : 0;
      return tmr_bool(ok != 0);
    }
    case EI_SETUP_INSTALL_STEP: {
      TmrSetupStep step;
      memset(&step, 0, sizeof(step));
      step.percent = 0;
      step.done = 1;
      step.ok = 0;
      if (vm->has_engine && vm->engine.setup_install_step) {
        vm->engine.setup_install_step(vm->engine.ctx, &step);
      } else {
        snprintf(step.message, sizeof(step.message), "Installer is not available.");
        snprintf(step.error, sizeof(step.error), "Installer is not available.");
      }
      ObjObject *o = tmr_new_object(vm);
      vm_push_root(vm, tmr_obj_value(o));
      tmr_object_set_cstr(vm, o, "percent", tmr_number(step.percent));
      tmr_object_set_cstr(vm, o, "message", tmr_obj_value(tmr_new_string_value(vm, step.message)));
      tmr_object_set_cstr(vm, o, "done", tmr_bool(step.done != 0));
      tmr_object_set_cstr(vm, o, "ok", tmr_bool(step.ok != 0));
      tmr_object_set_cstr(vm, o, "error", tmr_obj_value(tmr_new_string_value(vm, step.error)));
      vm_pop_roots(vm, 1);
      return tmr_obj_value(o);
    }
    case EI_SETUP_LAUNCH: {
      const char *dest = argc > 0 ? arg_cstr(vm, args[0], buf, sizeof(buf)) : "";
      if (vm->has_engine && vm->engine.setup_launch) vm->engine.setup_launch(vm->engine.ctx, dest);
      return tmr_null();
    }
    case EI_SETUP_OPEN_FOLDER: {
      const char *dest = argc > 0 ? arg_cstr(vm, args[0], buf, sizeof(buf)) : "";
      if (vm->has_engine && vm->engine.setup_open_folder) vm->engine.setup_open_folder(vm->engine.ctx, dest);
      return tmr_null();
    }
    case EI_SETUP_QUIT:
      if (vm->has_engine && vm->engine.setup_quit) vm->engine.setup_quit(vm->engine.ctx);
      return tmr_null();
    case EI_SETUP_WINDOW: {
      const char *action = argc > 0 ? arg_cstr(vm, args[0], buf, sizeof(buf)) : "";
      if (vm->has_engine && vm->engine.setup_window) vm->engine.setup_window(vm->engine.ctx, action);
      return tmr_null();
    }
    case EI_SETUP_TEXT_INPUT: {
      const char *value = (vm->has_engine && vm->engine.setup_text_input)
                              ? vm->engine.setup_text_input(vm->engine.ctx)
                              : "";
      return tmr_obj_value(tmr_new_string_value(vm, value ? value : ""));
    }
    case EI_SETUP_UNINSTALL: {
      const char *dest = argc > 0 ? arg_cstr(vm, args[0], buf, sizeof(buf)) : "";
      const char *value = (vm->has_engine && vm->engine.setup_uninstall)
                              ? vm->engine.setup_uninstall(vm->engine.ctx, dest)
                              : "Uninstall is not available.";
      return tmr_obj_value(tmr_new_string_value(vm, value ? value : ""));
    }
    default:
      return tmr_null();
  }
}

static Value engine_get_prop(Vm *vm, uint32_t prop) {
  switch (prop) {
    case EP_AUDIO_VOLUME: return tmr_number(vm->audio_volume);
    case EP_AUDIO_SFX_VOLUME: return tmr_number(vm->audio_sfx_volume);
    case EP_AUDIO_BGM_VOLUME: return tmr_number(vm->audio_bgm_volume);
    case EP_AUDIO_MUTED_SFX: return tmr_bool(vm->audio_muted_sfx);
    case EP_AUDIO_MUTED_BGM: return tmr_bool(vm->audio_muted_bgm);
    case EP_MOUSE_X: return tmr_number(vm->mouse_x);
    case EP_MOUSE_Y: return tmr_number(vm->mouse_y);
    default: return tmr_null();
  }
}

static void engine_set_prop(Vm *vm, uint32_t prop, Value v) {
  switch (prop) {
    case EP_AUDIO_VOLUME: vm->audio_volume = tmr_to_number(vm, v); break;
    case EP_AUDIO_SFX_VOLUME: vm->audio_sfx_volume = tmr_to_number(vm, v); break;
    case EP_AUDIO_BGM_VOLUME: vm->audio_bgm_volume = tmr_to_number(vm, v); break;
    case EP_AUDIO_MUTED_SFX: vm->audio_muted_sfx = tmr_truthy(v); break;
    case EP_AUDIO_MUTED_BGM: vm->audio_muted_bgm = tmr_truthy(v); break;
    default: break;
  }
}

static void vm_run_state(Vm *vm, TmrExecState *state) {
  while (state->frame_count > 0 && !vm->had_error) {
    if (!vm->gc_disabled && !vm->loading && vm->bytes_allocated > vm->next_gc) {
      tmr_gc_collect(vm);
    }
    TmrFrame *frame = &state->frames[state->frame_count - 1];
    TmrFunction *fn = &vm->functions[frame->func_idx];
    if (frame->ip >= fn->code_count) {
      Value result = tmr_null();
      uint8_t has_ret = frame->has_ret;
      uint8_t ret_reg = frame->ret_reg;
      state->frame_count--;
      if (state->frame_count == 0) { state->return_value = result; break; }
      if (has_ret) state->frames[state->frame_count - 1].env->slots[ret_reg] = result;
      continue;
    }
    uint32_t ip = frame->ip++;
    uint32_t ins = fn->code[ip];
    uint8_t op = OP_OP(ins), a = OP_A(ins), b = OP_B(ins), c = OP_C(ins);
    uint16_t bx = OP_BX(ins);
    Env *env = frame->env;
    switch (op) {
      case OP_NOP: break;
      case OP_LOADK: env->slots[a] = vm->consts[bx]; break;
      case OP_LOAD_NULL: env->slots[a] = tmr_null(); break;
      case OP_LOAD_TRUE: env->slots[a] = tmr_bool(true); break;
      case OP_LOAD_FALSE: env->slots[a] = tmr_bool(false); break;
      case OP_MOVE: env->slots[a] = env->slots[b]; break;
      case OP_GET_ENV: {
        Env *target = env_walk(env, b);
        if (!target || c >= target->count) { vm_error(vm, "invalid environment access at %s line %u", fn->name, fn->lines[ip]); break; }
        env->slots[a] = target->slots[c];
        break;
      }
      case OP_SET_ENV: {
        Env *target = env_walk(env, b);
        if (!target || c >= target->count) { vm_error(vm, "invalid environment write at %s line %u", fn->name, fn->lines[ip]); break; }
        target->slots[c] = env->slots[a];
        break;
      }
      case OP_LOAD_PUBLIC: {
        Value cv = vm->consts[bx];
        if (!tmr_value_is_string(cv)) { vm_error(vm, "LOAD_PUBLIC constant is not a string"); break; }
        uint32_t idx;
        if (!find_public(vm, TMR_AS_STRING(cv), &idx)) {
          vm_error(vm, "public function not found at %s line %u", fn->name, fn->lines[ip]);
          break;
        }
        env->slots[a] = tmr_obj_value(vm->publics[idx].closure);
        break;
      }
      case OP_CLOSURE:
        env->slots[a] = tmr_obj_value(tmr_new_function(vm, bx, env));
        break;
      case OP_JMP: frame->ip = bx; break;
      case OP_JMP_FALSE:
        if (!tmr_truthy(env->slots[a])) frame->ip = bx;
        break;
      case OP_JMP_TRUE:
        if (tmr_truthy(env->slots[a])) frame->ip = bx;
        break;
      case OP_CALL: {
        Value callee = env->slots[b];
        if (!tmr_value_is_function(callee)) {
          vm_error(vm, "TypeError: value is not a function at %s line %u", fn->name, fn->lines[ip]);
          env->slots[a] = tmr_null();
          break;
        }
        if (tmr_as_obj(callee)->type == OBJ_NATIVE) {
          ObjNative *native = (ObjNative *)tmr_as_obj(callee);
          Value res = native->fn(vm, native->ctx, (int)c, &env->slots[b + 1]);
          env->slots[a] = res;
          break;
        }
        ObjFunction *cfnobj = TMR_AS_FUNCTION(callee);
        if (cfnobj->func_idx >= vm->function_count) { vm_error(vm, "invalid function index"); break; }
        TmrFunction *cfn = &vm->functions[cfnobj->func_idx];
        Env *new_env = tmr_new_env(vm, cfnobj->env, cfn->num_slots);
        uint32_t copy = (uint32_t)c;
        if (copy > cfn->arity) copy = cfn->arity;
        if (copy > cfn->num_slots) copy = cfn->num_slots;
        for (uint32_t i = 0; i < copy; i++) new_env->slots[i] = env->slots[b + 1 + i];
        if (cfn->flags & TSLB_FUNC_COROUTINE) {
          TmrExecState *child = state_new(vm);
          child->is_coroutine = 1;
          state_push_frame(child, cfnobj->func_idx, new_env, 0, 0);
          vm_run_state(vm, child);
          if (vm->had_error) break;
          if (child->suspended) {
            env->slots[a] = tmr_null();
          } else {
            Value res = child->return_value;
            state_free(vm, child);
            env->slots[a] = res;
          }
        } else {
          state_push_frame(state, cfnobj->func_idx, new_env, a, 1);
        }
        break;
      }
      case OP_RETURN: {
        Value result = env->slots[a];
        uint8_t has_ret = frame->has_ret;
        uint8_t ret_reg = frame->ret_reg;
        state->frame_count--;
        if (state->frame_count == 0) { state->return_value = result; return; }
        if (has_ret) state->frames[state->frame_count - 1].env->slots[ret_reg] = result;
        break;
      }
      case OP_RETURN_NULL: {
        uint8_t has_ret = frame->has_ret;
        uint8_t ret_reg = frame->ret_reg;
        state->frame_count--;
        if (state->frame_count == 0) { state->return_value = tmr_null(); return; }
        if (has_ret) state->frames[state->frame_count - 1].env->slots[ret_reg] = tmr_null();
        break;
      }
      case OP_BUILTIN: {
        Value result = tmr_call_builtin(vm, b, &env->slots[a], c);
        env->slots[a] = result;
        break;
      }
      case OP_ENGINE: {
        Value result = engine_call(vm, b, &env->slots[a], c);
        env->slots[a] = result;
        break;
      }
      case OP_ENGINE_GET: {
        env->slots[a] = engine_get_prop(vm, bx);
        break;
      }
      case OP_ENGINE_SET: {
        engine_set_prop(vm, a, env->slots[b]);
        break;
      }
      case OP_ADD:
        env->slots[a] = tmr_binary_add(vm, env->slots[b], env->slots[c]);
        break;
      case OP_SUB:
        env->slots[a] = tmr_number(tmr_to_number(vm, env->slots[b]) - tmr_to_number(vm, env->slots[c]));
        break;
      case OP_MUL:
        env->slots[a] = tmr_number(tmr_to_number(vm, env->slots[b]) * tmr_to_number(vm, env->slots[c]));
        break;
      case OP_DIV:
        env->slots[a] = tmr_number(tmr_to_number(vm, env->slots[b]) / tmr_to_number(vm, env->slots[c]));
        break;
      case OP_MOD:
        env->slots[a] = tmr_number(fmod(tmr_to_number(vm, env->slots[b]), tmr_to_number(vm, env->slots[c])));
        break;
      case OP_EQ:
        env->slots[a] = tmr_bool(tmr_value_equals(vm, env->slots[b], env->slots[c], false));
        break;
      case OP_NEQ:
        env->slots[a] = tmr_bool(!tmr_value_equals(vm, env->slots[b], env->slots[c], false));
        break;
      case OP_LT: case OP_LE: case OP_GT: case OP_GE: {
        bool is_nan = false;
        int cmp = tmr_value_compare(vm, env->slots[b], env->slots[c], &is_nan);
        bool r = false;
        if (!is_nan) {
          if (op == OP_LT) r = cmp < 0;
          else if (op == OP_LE) r = cmp <= 0;
          else if (op == OP_GT) r = cmp > 0;
          else r = cmp >= 0;
        }
        env->slots[a] = tmr_bool(r);
        break;
      }
      case OP_NOT:
        env->slots[a] = tmr_bool(!tmr_truthy(env->slots[b]));
        break;
      case OP_GET_PROP:
        env->slots[a] = tmr_get_property(vm, env->slots[b], env->slots[c]);
        break;
      case OP_SET_PROP:
        tmr_set_property(vm, env->slots[a], env->slots[b], env->slots[c]);
        break;
      case OP_NEW_ARRAY: {
        ObjArray *arr = tmr_new_array(vm, c);
        for (uint32_t i = 0; i < c; i++) tmr_array_push(vm, arr, env->slots[b + i]);
        env->slots[a] = tmr_obj_value(arr);
        break;
      }
      case OP_NEW_OBJECT:
        env->slots[a] = tmr_obj_value(tmr_new_object(vm));
        break;
      case OP_MAKE_ITER: {
        Value source = env->slots[a];
        if (!tmr_value_is_array(source) && !tmr_value_is_string(source)) {
          vm_error(vm, "TypeError: value is not iterable at %s line %u", fn->name, fn->lines[ip]);
          break;
        }
        ObjIterator *it = tmr_new_iterator(vm, source);
        env->slots[a] = tmr_obj_value(it);
        break;
      }
      case OP_ITER_NEXT: {
        Value iterVal = env->slots[b];
        if (!TMR_IS_OBJ(iterVal) || tmr_as_obj(iterVal)->type != OBJ_ITERATOR) {
          vm_error(vm, "TypeError: invalid iterator");
          env->slots[c] = tmr_bool(false);
          break;
        }
        ObjIterator *it = (ObjIterator *)tmr_as_obj(iterVal);
        if (tmr_value_is_array(it->source)) {
          ObjArray *arr = TMR_AS_ARRAY(it->source);
          if (it->index < arr->len) {
            env->slots[a] = arr->items[it->index++];
            env->slots[c] = tmr_bool(true);
          } else {
            env->slots[c] = tmr_bool(false);
          }
        } else if (tmr_value_is_string(it->source)) {
          ObjString *s = TMR_AS_STRING(it->source);
          if (it->index < s->len) {
            size_t adv = 1;
            local_utf8_decode((const uint8_t *)s->chars + it->index, s->len - it->index, &adv);
            env->slots[a] = tmr_obj_value(tmr_new_string(vm, s->chars + it->index, adv));
            it->index += (uint32_t)adv;
            env->slots[c] = tmr_bool(true);
          } else {
            env->slots[c] = tmr_bool(false);
          }
        } else {
          env->slots[c] = tmr_bool(false);
        }
        break;
      }
      case OP_WAIT: {
        double ms = tmr_to_number(vm, env->slots[a]);
        if (!(ms == ms) || ms < 0) ms = 0;
        state->suspended = 1;
        state->wake_ms = vm->now_ms + ms;
        return;
      }
      default:
        vm_error(vm, "unimplemented opcode %u", op);
        break;
    }
  }
}

/* ------------------------------ public API ------------------------------- */

int vm_start(Vm *vm, char *err, size_t errlen) {
  if (vm->started) return 1;
  vm->started = true;
  vm->had_error = false;
  for (uint32_t i = 0; i < vm->module_count; i++) {
    TmrModule *m = &vm->modules[i];
    TmrExecState *state = state_new(vm);
    state->is_coroutine = 1;
    state_push_frame(state, m->init_func, m->env, 0, 0);
    vm_run_state(vm, state);
    if (vm->had_error) {
      set_error(err, errlen, "%s", vm->error_message);
      return 0;
    }
    if (!state->suspended) state_free(vm, state);
  }
  return 1;
}

int vm_step(Vm *vm, double now_ms, char *err, size_t errlen) {
  vm->now_ms = now_ms;
  tmr_threads_poll(vm);
  if (vm->had_error) { set_error(err, errlen, "%s", vm->error_message); return 0; }
  for (int rounds = 0; rounds < 1000; rounds++) {
    bool did = false;
    TmrExecState *s = vm->states;
    while (s) {
      TmrExecState *next = s->next;
      if (s->suspended && s->wake_ms <= now_ms + 1e-9 && !vm->had_error) {
        s->suspended = 0;
        did = true;
        vm_run_state(vm, s);
        if (vm->had_error) {
          set_error(err, errlen, "%s", vm->error_message);
          return 0;
        }
        if (!s->suspended) state_free(vm, s);
      }
      s = next;
    }
    if (!did) break;
  }
  return 1;
}

int vm_run_to_completion(Vm *vm, char *err, size_t errlen) {
  vm->now_ms = 0;
  if (!vm_start(vm, err, errlen)) return 0;
  for (int cycles = 0; cycles < 2000000; cycles++) {
    bool any = false;
    double next_wake = 0;
    for (TmrExecState *s = vm->states; s; s = s->next) {
      if (s->suspended) {
        if (!any || s->wake_ms < next_wake) next_wake = s->wake_ms;
        any = true;
      }
    }
    tmr_threads_poll(vm);
    if (vm->had_error) { set_error(err, errlen, "%s", vm->error_message); return 0; }
    if (!any && !tmr_threads_busy(vm)) return 1;
    if (any) {
      if (next_wake > vm->now_ms) vm->now_ms = next_wake;
    } else {
      struct timespec ts = {0, 1000000};
      nanosleep(&ts, NULL);
    }
    if (!vm_step(vm, vm->now_ms, err, errlen)) return 0;
  }
  set_error(err, errlen, "script did not finish (coroutine loop)");
  return 0;
}

int vm_call_value(Vm *vm, Value fnval, const Value *args, int argc, Value *result, char *err, size_t errlen) {
  if (result) *result = tmr_null();
  if (!tmr_value_is_function(fnval)) {
    set_error(err, errlen, "value is not a function");
    return 0;
  }
  ObjFunction *fnobj = TMR_AS_FUNCTION(fnval);
  if (fnobj->func_idx >= vm->function_count) { set_error(err, errlen, "invalid function index"); return 0; }
  TmrFunction *fn = &vm->functions[fnobj->func_idx];
  TmrExecState *state = state_new(vm);
  state->is_coroutine = 1;
  Env *env = tmr_new_env(vm, fnobj->env, fn->num_slots);
  uint32_t copy = argc < 0 ? 0 : (uint32_t)argc;
  if (copy > fn->arity) copy = fn->arity;
  if (copy > fn->num_slots) copy = fn->num_slots;
  for (uint32_t i = 0; i < copy; i++) env->slots[i] = args[i];
  state_push_frame(state, fnobj->func_idx, env, 0, 0);
  if (vm->profile_hook) vm->profile_hook(vm->profile_ctx, fnobj->func_idx, fn->name, 1, 0);
  double t0 = vm_profile_time_ms();
  vm_run_state(vm, state);
  if (vm->profile_hook) vm->profile_hook(vm->profile_ctx, fnobj->func_idx, fn->name, 0, vm_profile_time_ms() - t0);
  if (vm->had_error) { set_error(err, errlen, "%s", vm->error_message); return 0; }
  if (state->suspended) {
    if (result) *result = tmr_null();
    return 1;
  }
  Value res = state->return_value;
  state_free(vm, state);
  if (result) *result = res;
  return 1;
}

static double vm_profile_time_ms(void) {
#ifdef _WIN32
  static LARGE_INTEGER freq;
  if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  return (double)now.QuadPart * 1000.0 / (double)freq.QuadPart;
#else
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
#endif
}

void vm_set_profile_hook(Vm *vm, void (*hook)(void *, uint32_t, const char *, int, double), void *ctx) {
  vm->profile_hook = hook;
  vm->profile_ctx = ctx;
}

int vm_call_index(Vm *vm, uint32_t func_idx, const Value *args, int argc, Value *result, char *err, size_t errlen) {
  if (result) *result = tmr_null();
  if (func_idx >= vm->function_count) { set_error(err, errlen, "invalid function index"); return 0; }
  TmrFunction *fn = &vm->functions[func_idx];
  TmrExecState *state = state_new(vm);
  state->is_coroutine = 1;
  Env *parent = (fn->module_idx < vm->module_count) ? vm->modules[fn->module_idx].env : NULL;
  Env *env = tmr_new_env(vm, parent, fn->num_slots);
  uint32_t copy = argc < 0 ? 0 : (uint32_t)argc;
  if (copy > fn->arity) copy = fn->arity;
  if (copy > fn->num_slots) copy = fn->num_slots;
  for (uint32_t i = 0; i < copy; i++) env->slots[i] = args[i];
  state_push_frame(state, func_idx, env, 0, 0);
  if (vm->profile_hook) vm->profile_hook(vm->profile_ctx, func_idx, fn->name, 1, 0);
  double t0 = vm_profile_time_ms();
  vm_run_state(vm, state);
  if (vm->profile_hook) vm->profile_hook(vm->profile_ctx, func_idx, fn->name, 0, vm_profile_time_ms() - t0);
  if (vm->had_error) { set_error(err, errlen, "%s", vm->error_message); return 0; }
  if (state->suspended) { if (result) *result = tmr_null(); return 1; }
  Value res = state->return_value;
  state_free(vm, state);
  if (result) *result = res;
  return 1;
}
