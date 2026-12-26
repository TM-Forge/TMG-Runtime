/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR native runtime — NaN-boxed values and GC object definitions.
 * Copyright (C) 2026 Time And Time Studio
 */
#ifndef TMR_VALUE_H
#define TMR_VALUE_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>

#define TMR_QNAN 0x7ffc000000000000ULL
#define TMR_TAG_NULL (TMR_QNAN | 1ULL)
#define TMR_TAG_FALSE (TMR_QNAN | 2ULL)
#define TMR_TAG_TRUE (TMR_QNAN | 3ULL)
#define TMR_PTR_MASK 0x0000ffffffffffffULL

typedef uint64_t Value;

#define TMR_IS_NUMBER(v) (((v) & TMR_QNAN) != TMR_QNAN)
#define TMR_IS_NULL(v) ((v) == TMR_TAG_NULL)
#define TMR_IS_BOOL(v) ((v) == TMR_TAG_FALSE || (v) == TMR_TAG_TRUE)
#define TMR_IS_OBJ(v) (((v) & TMR_QNAN) == TMR_QNAN && \
                       (v) != TMR_TAG_NULL && (v) != TMR_TAG_FALSE && \
                       (v) != TMR_TAG_TRUE && ((v) & TMR_PTR_MASK) >= 0x1000ULL)

typedef struct Obj Obj;

typedef struct {
  double value;
} TmrNumberBox;

static inline double tmr_as_number(Value v) {
  double d;
  memcpy(&d, &v, sizeof(d));
  return d;
}
static inline Value tmr_number(double d) {
  Value v;
  /* Canonicalise NaN so it never collides with the NaN-box tags. */
  if (d != d) {
    uint64_t bits = 0x7ff8000000000000ULL;
    return bits;
  }
  memcpy(&v, &d, sizeof(v));
  return v;
}
static inline Value tmr_null(void) { return TMR_TAG_NULL; }
static inline Value tmr_bool(bool b) { return b ? TMR_TAG_TRUE : TMR_TAG_FALSE; }
bool tmr_truthy(Value v);

typedef enum {
  OBJ_STRING = 1,
  OBJ_ARRAY = 2,
  OBJ_OBJECT = 3,
  OBJ_FUNCTION = 4,
  OBJ_ENV = 5,
  OBJ_ITERATOR = 6,
  OBJ_COROUTINE = 7,
  OBJ_NATIVE = 8
} ObjType;

struct Obj {
  ObjType type;
  uint8_t marked;
  struct Obj *next;
  size_t alloc_size;
};

typedef struct {
  Obj obj;
  uint32_t len;       /* UTF-8 byte length */
  uint32_t hash;
  uint32_t utf16_len;
  char *chars;
} ObjString;

typedef struct {
  Obj obj;
  Value *items;
  uint32_t len;
  uint32_t cap;
} ObjArray;

typedef struct {
  ObjString *key;
  Value value;
} ObjEntry;

typedef struct {
  Obj obj;
  ObjEntry *entries;  /* insertion order */
  uint32_t len;
  uint32_t cap;
} ObjObject;

typedef struct Env {
  Obj obj;
  struct Env *parent;
  uint32_t count;
  Value *slots;
} Env;

typedef struct {
  Obj obj;
  uint32_t func_idx;
  Env *env;
  uint32_t name_len;
  const char *name; /* borrowed from loaded image */
} ObjFunction;

typedef struct {
  Obj obj;
  Value source;
  uint32_t index; /* element index for arrays, byte index for strings */
} ObjIterator;

typedef uint32_t (*TmrFrameRunner)(void *opaque, int *finished);

typedef struct TmrExecState TmrExecState;

typedef struct {
  Obj obj;
  TmrExecState *state;
} ObjCoroutine;

typedef struct Vm Vm;

typedef struct {
  Obj obj;
  Value (*fn)(Vm *vm, void *ctx, int argc, const Value *args);
  void *ctx;
} ObjNative;

static inline Obj *tmr_as_obj(Value v) {
  return (Obj *)(uintptr_t)(v & TMR_PTR_MASK);
}
static inline Value tmr_obj_value(void *p) {
  return TMR_QNAN | (uint64_t)(uintptr_t)p;
}
#define TMR_AS_STRING(v) ((ObjString *)tmr_as_obj(v))
#define TMR_AS_ARRAY(v) ((ObjArray *)tmr_as_obj(v))
#define TMR_AS_OBJECT(v) ((ObjObject *)tmr_as_obj(v))
#define TMR_AS_FUNCTION(v) ((ObjFunction *)tmr_as_obj(v))
#define TMR_AS_ENV(v) ((Env *)tmr_as_obj(v))
#define TMR_AS_ITERATOR(v) ((ObjIterator *)tmr_as_obj(v))

bool tmr_value_is_string(Value v);
bool tmr_value_is_array(Value v);
bool tmr_value_is_object(Value v);
bool tmr_value_is_function(Value v);

#endif
