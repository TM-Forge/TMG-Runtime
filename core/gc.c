/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR native runtime — object allocation and mark-sweep garbage collector.
 * Copyright (C) 2026 Time And Time Studio
 */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "vm.h"

void *tmr_alloc(Vm *vm, size_t size) {
  void *p = calloc(1, size ? size : 1);
  if (!p) {
    fprintf(stderr, "tmr: out of memory allocating %zu bytes\n", size);
    abort();
  }
  vm->bytes_allocated += size;
  return p;
}

void *tmr_realloc(Vm *vm, void *ptr, size_t old_size, size_t new_size) {
  void *p = realloc(ptr, new_size ? new_size : 1);
  if (!p) {
    fprintf(stderr, "tmr: out of memory reallocating %zu bytes\n", new_size);
    abort();
  }
  if (new_size > old_size) vm->bytes_allocated += new_size - old_size;
  else if (old_size > new_size) vm->bytes_allocated -= old_size - new_size;
  return p;
}

static void link_object(Vm *vm, Obj *obj, ObjType type, size_t size) {
  obj->type = type;
  obj->marked = 0;
  obj->next = vm->objects;
  obj->alloc_size = size;
  vm->objects = obj;
}

static uint32_t tmr_hash_string(const char *chars, size_t len) {
  uint32_t hash = 2166136261u;
  for (size_t i = 0; i < len; i++) {
    hash ^= (uint8_t)chars[i];
    hash *= 16777619u;
  }
  return hash;
}

static uint32_t utf16_length(const char *chars, size_t len) {
  uint32_t count = 0;
  const uint8_t *p = (const uint8_t *)chars;
  size_t i = 0;
  while (i < len) {
    uint8_t c = p[i];
    if (c < 0x80) { i += 1; count += 1; }
    else if ((c >> 5) == 0x6 && i + 1 < len) { i += 2; count += 1; }
    else if ((c >> 4) == 0xe && i + 2 < len) { i += 3; count += 1; }
    else if ((c >> 3) == 0x1e && i + 3 < len) { i += 4; count += 2; }
    else { i += 1; count += 1; }
  }
  return count;
}

ObjString *tmr_new_string(Vm *vm, const char *chars, size_t len) {
  ObjString *s = (ObjString *)tmr_alloc(vm, sizeof(ObjString));
  s->chars = (char *)tmr_alloc(vm, len + 1);
  if (len) memcpy(s->chars, chars, len);
  s->chars[len] = '\0';
  s->len = (uint32_t)len;
  s->hash = tmr_hash_string(chars, len);
  s->utf16_len = utf16_length(chars, len);
  link_object(vm, &s->obj, OBJ_STRING, sizeof(ObjString));
  return s;
}

ObjString *tmr_new_string_value(Vm *vm, const char *chars) {
  return tmr_new_string(vm, chars, strlen(chars));
}

ObjArray *tmr_new_array(Vm *vm, uint32_t initial_cap) {
  ObjArray *arr = (ObjArray *)tmr_alloc(vm, sizeof(ObjArray));
  arr->items = NULL;
  arr->len = 0;
  arr->cap = 0;
  if (initial_cap > 0) {
    arr->items = (Value *)tmr_alloc(vm, initial_cap * sizeof(Value));
    arr->cap = initial_cap;
  }
  link_object(vm, &arr->obj, OBJ_ARRAY, sizeof(ObjArray));
  return arr;
}

void tmr_array_push(Vm *vm, ObjArray *arr, Value value) {
  if (arr->len >= arr->cap) {
    uint32_t new_cap = arr->cap < 4 ? 4 : arr->cap * 2;
    arr->items = (Value *)tmr_realloc(vm, arr->items, arr->cap * sizeof(Value), new_cap * sizeof(Value));
    arr->cap = new_cap;
  }
  arr->items[arr->len++] = value;
}

ObjObject *tmr_new_object(Vm *vm) {
  ObjObject *obj = (ObjObject *)tmr_alloc(vm, sizeof(ObjObject));
  obj->entries = NULL;
  obj->len = 0;
  obj->cap = 0;
  link_object(vm, &obj->obj, OBJ_OBJECT, sizeof(ObjObject));
  return obj;
}

Env *tmr_new_env(Vm *vm, Env *parent, uint32_t count) {
  Env *env = (Env *)tmr_alloc(vm, sizeof(Env));
  env->parent = parent;
  env->count = count;
  env->slots = count ? (Value *)tmr_alloc(vm, count * sizeof(Value)) : NULL;
  for (uint32_t i = 0; i < count; i++) env->slots[i] = tmr_null();
  link_object(vm, &env->obj, OBJ_ENV, sizeof(Env));
  return env;
}

ObjFunction *tmr_new_function(Vm *vm, uint32_t func_idx, Env *env) {
  ObjFunction *fn = (ObjFunction *)tmr_alloc(vm, sizeof(ObjFunction));
  fn->func_idx = func_idx;
  fn->env = env;
  fn->name = NULL;
  fn->name_len = 0;
  if (func_idx < vm->function_count) fn->name = vm->functions[func_idx].name;
  link_object(vm, &fn->obj, OBJ_FUNCTION, sizeof(ObjFunction));
  return fn;
}

ObjIterator *tmr_new_iterator(Vm *vm, Value source) {
  ObjIterator *it = (ObjIterator *)tmr_alloc(vm, sizeof(ObjIterator));
  it->source = source;
  it->index = 0;
  link_object(vm, &it->obj, OBJ_ITERATOR, sizeof(ObjIterator));
  return it;
}

ObjNative *tmr_new_native(Vm *vm, Value (*fn)(Vm *, void *, int, const Value *), void *ctx) {
  ObjNative *n = (ObjNative *)tmr_alloc(vm, sizeof(ObjNative));
  n->fn = fn;
  n->ctx = ctx;
  link_object(vm, &n->obj, OBJ_NATIVE, sizeof(ObjNative));
  return n;
}

static void mark_obj_internal(Vm *vm, Obj *obj) {
  if (!obj || obj->marked) return;
  obj->marked = 1;
  switch (obj->type) {
    case OBJ_STRING:
      break;
    case OBJ_ARRAY: {
      ObjArray *arr = (ObjArray *)obj;
      for (uint32_t i = 0; i < arr->len; i++) tmr_gc_mark_value(vm, arr->items[i]);
      break;
    }
    case OBJ_OBJECT: {
      ObjObject *o = (ObjObject *)obj;
      for (uint32_t i = 0; i < o->len; i++) {
        if (o->entries[i].key) tmr_gc_mark_obj(vm, &o->entries[i].key->obj);
        tmr_gc_mark_value(vm, o->entries[i].value);
      }
      break;
    }
    case OBJ_FUNCTION: {
      ObjFunction *fn = (ObjFunction *)obj;
      if (fn->env) tmr_gc_mark_obj(vm, &fn->env->obj);
      break;
    }
    case OBJ_ENV: {
      Env *env = (Env *)obj;
      if (env->parent) tmr_gc_mark_obj(vm, &env->parent->obj);
      for (uint32_t i = 0; i < env->count; i++) tmr_gc_mark_value(vm, env->slots[i]);
      break;
    }
    case OBJ_ITERATOR: {
      ObjIterator *it = (ObjIterator *)obj;
      tmr_gc_mark_value(vm, it->source);
      break;
    }
    case OBJ_COROUTINE:
    case OBJ_NATIVE:
      break;
  }
}

void tmr_gc_mark_obj(Vm *vm, Obj *obj) {
  mark_obj_internal(vm, obj);
}

void tmr_gc_mark_value(Vm *vm, Value value) {
  if (TMR_IS_OBJ(value)) mark_obj_internal(vm, tmr_as_obj(value));
}

void tmr_gc_mark_roots(Vm *vm) {
  for (uint32_t i = 0; i < vm->const_count; i++) tmr_gc_mark_value(vm, vm->consts[i]);
  for (uint32_t i = 0; i < vm->module_count; i++) {
    if (vm->modules[i].env) tmr_gc_mark_obj(vm, &vm->modules[i].env->obj);
  }
  for (uint32_t i = 0; i < vm->public_count; i++) {
    if (vm->publics[i].closure) tmr_gc_mark_obj(vm, &vm->publics[i].closure->obj);
  }
  for (size_t i = 0; i < vm->root_count; i++) tmr_gc_mark_value(vm, vm->roots[i]);
  tmr_gc_mark_value(vm, vm->game_update);
  tmr_gc_mark_value(vm, vm->game_draw);
  tmr_gc_mark_value(vm, vm->fullscreen_callback);
  tmr_threads_mark(vm);
  for (TmrExecState *s = vm->states; s; s = s->next) {
    for (int i = 0; i < s->frame_count; i++) {
      if (s->frames[i].env) tmr_gc_mark_obj(vm, &s->frames[i].env->obj);
    }
    tmr_gc_mark_value(vm, s->return_value);
  }
}

static void free_object(Vm *vm, Obj *obj) {
  switch (obj->type) {
    case OBJ_STRING: {
      ObjString *s = (ObjString *)obj;
      if (s->chars) {
        vm->bytes_allocated -= s->len + 1 > vm->bytes_allocated ? vm->bytes_allocated : s->len + 1;
        free(s->chars);
      }
      break;
    }
    case OBJ_ARRAY: {
      ObjArray *a = (ObjArray *)obj;
      if (a->items) {
        size_t bytes = a->cap * sizeof(Value);
        vm->bytes_allocated -= bytes > vm->bytes_allocated ? vm->bytes_allocated : bytes;
        free(a->items);
      }
      break;
    }
    case OBJ_OBJECT: {
      ObjObject *o = (ObjObject *)obj;
      if (o->entries) {
        size_t bytes = o->cap * sizeof(ObjEntry);
        vm->bytes_allocated -= bytes > vm->bytes_allocated ? vm->bytes_allocated : bytes;
        free(o->entries);
      }
      break;
    }
    case OBJ_ENV: {
      Env *e = (Env *)obj;
      if (e->slots) {
        size_t bytes = e->count * sizeof(Value);
        vm->bytes_allocated -= bytes > vm->bytes_allocated ? vm->bytes_allocated : bytes;
        free(e->slots);
      }
      break;
    }
    default:
      break;
  }
  size_t sz = obj->alloc_size;
  vm->bytes_allocated -= sz > vm->bytes_allocated ? vm->bytes_allocated : sz;
  free(obj);
}

void tmr_gc_collect(Vm *vm) {
  if (vm->gc_disabled || vm->loading) return;
  tmr_gc_mark_roots(vm);
  Obj **link = &vm->objects;
  while (*link) {
    Obj *obj = *link;
    if (!obj->marked) {
      *link = obj->next;
      free_object(vm, obj);
    } else {
      obj->marked = 0;
      link = &obj->next;
    }
  }
  size_t floor = 1024 * 1024;
  vm->next_gc = vm->bytes_allocated * 2;
  if (vm->next_gc < floor) vm->next_gc = floor;
}

void vm_push_root(Vm *vm, Value v) {
  if (vm->root_count >= vm->root_cap) {
    size_t new_cap = vm->root_cap < 16 ? 16 : vm->root_cap * 2;
    vm->roots = (Value *)realloc(vm->roots, new_cap * sizeof(Value));
    if (!vm->roots) abort();
    vm->root_cap = new_cap;
  }
  vm->roots[vm->root_count++] = v;
}

void vm_pop_roots(Vm *vm, size_t count) {
  if (count > vm->root_count) count = vm->root_count;
  vm->root_count -= count;
}

void tmr_gc_free_all(Vm *vm) {
  Obj *obj = vm->objects;
  while (obj) {
    Obj *next = obj->next;
    free_object(vm, obj);
    obj = next;
  }
  vm->objects = NULL;
  vm->bytes_allocated = 0;
}
