/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR native runtime — TSL values, conversions, operators and built-ins.
 * Copyright (C) 2026 Time And Time Studio
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>
#include <errno.h>
#include <time.h>
#include "vm.h"

size_t tmr_utf8_encode(uint32_t cp, char *out) {
  if (cp < 0x80) { out[0] = (char)cp; return 1; }
  if (cp < 0x800) {
    out[0] = (char)(0xc0 | (cp >> 6));
    out[1] = (char)(0x80 | (cp & 0x3f));
    return 2;
  }
  if (cp < 0x10000) {
    out[0] = (char)(0xe0 | (cp >> 12));
    out[1] = (char)(0x80 | ((cp >> 6) & 0x3f));
    out[2] = (char)(0x80 | (cp & 0x3f));
    return 3;
  }
  out[0] = (char)(0xf0 | (cp >> 18));
  out[1] = (char)(0x80 | ((cp >> 12) & 0x3f));
  out[2] = (char)(0x80 | ((cp >> 6) & 0x3f));
  out[3] = (char)(0x80 | (cp & 0x3f));
  return 4;
}

static uint32_t utf8_decode(const uint8_t *s, size_t len, size_t *advance) {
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

/* Convert UTF-16 code unit index to UTF-8 byte offset. */
int tmr_string_utf16_index_to_byte(ObjString *s, uint32_t index, bool *found) {
  const uint8_t *p = (const uint8_t *)s->chars;
  size_t i = 0;
  uint32_t unit = 0;
  while (i < s->len) {
    if (unit == index) { *found = true; return (int)i; }
    size_t adv = 1;
    utf8_decode(p + i, s->len - i, &adv);
    unit += (adv == 4) ? 2 : 1;
    i += adv;
  }
  *found = false;
  return -1;
}

static int string_find_key(ObjString *s, const char *key) {
  size_t klen = strlen(key);
  if (klen > s->len) return -1;
  for (size_t i = 0; i + klen <= s->len; i++) {
    if (memcmp(s->chars + i, key, klen) == 0) return (int)i;
  }
  return -1;
}

bool tmr_string_equal_cstr(ObjString *s, const char *cstr) {
  size_t len = strlen(cstr);
  return s->len == len && memcmp(s->chars, cstr, len) == 0;
}

bool tmr_truthy(Value v) {
  if (TMR_IS_NULL(v)) return false;
  if (v == TMR_TAG_FALSE) return false;
  if (v == TMR_TAG_TRUE) return true;
  if (TMR_IS_NUMBER(v)) {
    double d = tmr_as_number(v);
    return d != 0.0 && d == d;
  }
  if (tmr_value_is_string(v)) return TMR_AS_STRING(v)->len > 0;
  return true;
}

bool tmr_value_is_string(Value v) { return TMR_IS_OBJ(v) && tmr_as_obj(v)->type == OBJ_STRING; }
bool tmr_value_is_array(Value v) { return TMR_IS_OBJ(v) && tmr_as_obj(v)->type == OBJ_ARRAY; }
bool tmr_value_is_object(Value v) { return TMR_IS_OBJ(v) && tmr_as_obj(v)->type == OBJ_OBJECT; }
bool tmr_value_is_function(Value v) { return TMR_IS_OBJ(v) && tmr_as_obj(v)->type == OBJ_FUNCTION; }

/* Shortest round-trip decimal formatting similar to JavaScript Number#toString. */
static void js_number_to_string(double d, char *out, size_t outlen) {
  if (d != d) { snprintf(out, outlen, "NaN"); return; }
  if (isinf(d)) { snprintf(out, outlen, d < 0 ? "-Infinity" : "Infinity"); return; }
  if (d == 0) { snprintf(out, outlen, signbit(d) ? "-0" : "0"); return; }
  char best[64] = {0};
  for (int prec = 1; prec <= 17; prec++) {
    char buf[64];
    snprintf(buf, sizeof(buf), "%.*g", prec, d);
    char *end = NULL;
    double parsed = strtod(buf, &end);
    if (end && *end == '\0' && parsed == d) {
      snprintf(best, sizeof(best), "%s", buf);
      break;
    }
  }
  if (!best[0]) snprintf(best, sizeof(best), "%.17g", d);
  /* Normalise exponent and JavaScript's fixed/scientific thresholds. */
  char *e = strchr(best, 'e');
  if (e) {
    int exp = atoi(e + 1);
    int neg = best[0] == '-';
    char digits[64];
    size_t di = 0;
    for (char *p = best + neg; p < e; p++) {
      if (*p >= '0' && *p <= '9') digits[di++] = *p;
    }
    digits[di] = '\0';
    double absd = fabs(d);
    if (absd >= 1e-6 && absd < 1e21) {
      /* Convert to fixed decimal. */
      int point = exp + 1; /* digits before decimal point */
      char fixed[128];
      size_t o = 0;
      if (neg) fixed[o++] = '-';
      if (point <= 0) {
        fixed[o++] = '0'; fixed[o++] = '.';
        for (int i = 0; i < -point; i++) fixed[o++] = '0';
        for (size_t i = 0; i < di; i++) fixed[o++] = digits[i];
      } else if ((size_t)point >= di) {
        for (size_t i = 0; i < di; i++) fixed[o++] = digits[i];
        for (size_t i = di; i < (size_t)point; i++) fixed[o++] = '0';
      } else {
        for (int i = 0; i < point; i++) fixed[o++] = digits[i];
        fixed[o++] = '.';
        for (size_t i = point; i < di; i++) fixed[o++] = digits[i];
      }
      fixed[o] = '\0';
      snprintf(out, outlen, "%s", fixed);
      return;
    }
    /* Trim leading zeros in exponent like JS (1e-7, 1e+21). */
    char mant[64];
    size_t ml = (size_t)(e - best);
    if (ml >= sizeof(mant)) ml = sizeof(mant) - 1;
    memcpy(mant, best, ml); mant[ml] = '\0';
    snprintf(out, outlen, "%se%+d", mant, exp);
    return;
  }
  snprintf(out, outlen, "%s", best);
}

double tmr_to_number(Vm *vm, Value value) {
  if (TMR_IS_NUMBER(value)) return tmr_as_number(value);
  if (value == TMR_TAG_TRUE) return 1.0;
  if (value == TMR_TAG_FALSE) return 0.0;
  if (TMR_IS_NULL(value)) return 0.0;
  if (tmr_value_is_string(value)) {
    ObjString *s = TMR_AS_STRING(value);
    const char *p = s->chars;
    while (*p && isspace((unsigned char)*p)) p++;
    if (*p == '\0') return 0.0;
    if (strcmp(p, "Infinity") == 0 || strcmp(p, "+Infinity") == 0) return INFINITY;
    if (strcmp(p, "-Infinity") == 0) return -INFINITY;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
      char *end = NULL;
      errno = 0;
      unsigned long long v = strtoull(p + 2, &end, 16);
      if (end && *end == '\0' && !errno) return (double)v;
      return NAN;
    }
    if (strchr(p, 'i') || strchr(p, 'I') || strchr(p, 'n') || strchr(p, 'N')) {
      /* strtod accepts inf/nan which JS Number() does not */
      return NAN;
    }
    char *end = NULL;
    errno = 0;
    double d = strtod(p, &end);
    if (!end || end == p) return NAN;
    while (*end && isspace((unsigned char)*end)) end++;
    if (*end != '\0') return NAN;
    return d;
  }
  if (tmr_value_is_array(value)) {
    Value s = tmr_value_to_string_value(vm, value);
    return tmr_to_number(vm, s);
  }
  if (tmr_value_is_object(value)) return NAN;
  return NAN;
}

Value tmr_value_to_string_value(Vm *vm, Value value) {
  if (tmr_value_is_string(value)) return value;
  char buf[128];
  if (TMR_IS_NUMBER(value)) {
    js_number_to_string(tmr_as_number(value), buf, sizeof(buf));
    return tmr_obj_value(tmr_new_string_value(vm, buf));
  }
  if (value == TMR_TAG_TRUE) return tmr_obj_value(tmr_new_string_value(vm, "true"));
  if (value == TMR_TAG_FALSE) return tmr_obj_value(tmr_new_string_value(vm, "false"));
  if (TMR_IS_NULL(value)) return tmr_obj_value(tmr_new_string_value(vm, "null"));
  if (tmr_value_is_array(value)) {
    ObjArray *arr = TMR_AS_ARRAY(value);
    size_t cap = 32, len = 0;
    char *buf2 = (char *)malloc(cap);
    if (!buf2) abort();
    for (uint32_t i = 0; i < arr->len; i++) {
      Value item = arr->items[i];
      if (i > 0) {
        if (len + 1 >= cap) { cap *= 2; buf2 = (char *)realloc(buf2, cap); }
        buf2[len++] = ',';
      }
      if (TMR_IS_NULL(item)) continue;
      Value sv = tmr_value_to_string_value(vm, item);
      ObjString *ss = TMR_AS_STRING(sv);
      if (len + ss->len + 1 >= cap) {
        while (len + ss->len + 1 >= cap) cap *= 2;
        buf2 = (char *)realloc(buf2, cap);
      }
      memcpy(buf2 + len, ss->chars, ss->len);
      len += ss->len;
    }
    buf2[len] = '\0';
    ObjString *out = tmr_new_string(vm, buf2, len);
    free(buf2);
    return tmr_obj_value(out);
  }
  if (tmr_value_is_object(value)) return tmr_obj_value(tmr_new_string_value(vm, "[object Object]"));
  if (tmr_value_is_function(value)) {
    ObjFunction *fn = TMR_AS_FUNCTION(value);
    snprintf(buf, sizeof(buf), "function %s() { [native code] }", fn->name ? fn->name : "");
    return tmr_obj_value(tmr_new_string_value(vm, buf));
  }
  return tmr_obj_value(tmr_new_string_value(vm, ""));
}

const char *tmr_value_cstr(Vm *vm, Value value, char *buf, size_t buflen) {
  if (tmr_value_is_string(value)) return TMR_AS_STRING(value)->chars;
  if (TMR_IS_NUMBER(value)) {
    js_number_to_string(tmr_as_number(value), buf, buflen);
    return buf;
  }
  Value s = tmr_value_to_string_value(vm, value);
  const char *chars = TMR_AS_STRING(s)->chars;
  snprintf(buf, buflen, "%s", chars);
  return buf;
}

static bool string_equals(ObjString *a, ObjString *b) {
  return a->len == b->len && memcmp(a->chars, b->chars, a->len) == 0;
}

static bool loose_equals_depth(Vm *vm, Value a, Value b, int depth) {
  if (depth > 16) return false;
  if (TMR_IS_NUMBER(a) && TMR_IS_NUMBER(b)) {
    double da = tmr_as_number(a), db = tmr_as_number(b);
    if (da != da || db != db) return false;
    return da == db;
  }
  if (tmr_value_is_string(a) && tmr_value_is_string(b)) return string_equals(TMR_AS_STRING(a), TMR_AS_STRING(b));
  if (a == b) return true;
  if (TMR_IS_NULL(a) || TMR_IS_NULL(b)) return false;
  if (TMR_IS_BOOL(a)) return loose_equals_depth(vm, tmr_number(a == TMR_TAG_TRUE ? 1.0 : 0.0), b, depth + 1);
  if (TMR_IS_BOOL(b)) return loose_equals_depth(vm, a, tmr_number(b == TMR_TAG_TRUE ? 1.0 : 0.0), depth + 1);
  if (TMR_IS_NUMBER(a) && tmr_value_is_string(b)) return loose_equals_depth(vm, a, tmr_number(tmr_to_number(vm, b)), depth + 1);
  if (tmr_value_is_string(a) && TMR_IS_NUMBER(b)) return loose_equals_depth(vm, tmr_number(tmr_to_number(vm, a)), b, depth + 1);
  if ((tmr_value_is_array(a) || tmr_value_is_object(a)) && !(tmr_value_is_array(b) || tmr_value_is_object(b))) {
    Value sa = tmr_value_to_string_value(vm, a);
    vm_push_root(vm, sa);
    bool r = loose_equals_depth(vm, sa, b, depth + 1);
    vm_pop_roots(vm, 1);
    return r;
  }
  if ((tmr_value_is_array(b) || tmr_value_is_object(b)) && !(tmr_value_is_array(a) || tmr_value_is_object(a))) {
    Value sb = tmr_value_to_string_value(vm, b);
    vm_push_root(vm, sb);
    bool r = loose_equals_depth(vm, a, sb, depth + 1);
    vm_pop_roots(vm, 1);
    return r;
  }
  return false;
}

bool tmr_value_equals(Vm *vm, Value a, Value b, bool strict_eq) {
  if (strict_eq) {
    if (TMR_IS_NUMBER(a) && TMR_IS_NUMBER(b)) {
      double da = tmr_as_number(a), db = tmr_as_number(b);
      return da == db;
    }
    if (tmr_value_is_string(a) && tmr_value_is_string(b)) return string_equals(TMR_AS_STRING(a), TMR_AS_STRING(b));
    return a == b;
  }
  return loose_equals_depth(vm, a, b, 0);
}

int tmr_value_compare(Vm *vm, Value a, Value b, bool *is_nan) {
  *is_nan = false;
  if (tmr_value_is_string(a) && tmr_value_is_string(b)) {
    ObjString *sa = TMR_AS_STRING(a), *sb = TMR_AS_STRING(b);
    size_t min = sa->len < sb->len ? sa->len : sb->len;
    int c = memcmp(sa->chars, sb->chars, min);
    if (c < 0) return -1;
    if (c > 0) return 1;
    if (sa->len < sb->len) return -1;
    if (sa->len > sb->len) return 1;
    return 0;
  }
  double da = tmr_to_number(vm, a);
  double db = tmr_to_number(vm, b);
  if (da != da || db != db) { *is_nan = true; return 0; }
  if (da < db) return -1;
  if (da > db) return 1;
  return 0;
}

static Value to_primitive_string(Vm *vm, Value v) {
  if (tmr_value_is_array(v) || tmr_value_is_object(v)) return tmr_value_to_string_value(vm, v);
  return v;
}

Value tmr_binary_add(Vm *vm, Value a, Value b) {
  /* JS ToPrimitive: objects/arrays become strings for +. */
  a = to_primitive_string(vm, a);
  b = to_primitive_string(vm, b);
  if (tmr_value_is_string(a) || tmr_value_is_string(b)) {
    vm_push_root(vm, a);
    vm_push_root(vm, b);
    Value sa = tmr_value_to_string_value(vm, a);
    vm_push_root(vm, sa);
    Value sb = tmr_value_to_string_value(vm, b);
    vm_push_root(vm, sb);
    ObjString *ssa = TMR_AS_STRING(sa), *ssb = TMR_AS_STRING(sb);
    size_t len = (size_t)ssa->len + ssb->len;
    char *buf = (char *)malloc(len + 1);
    if (!buf) abort();
    memcpy(buf, ssa->chars, ssa->len);
    memcpy(buf + ssa->len, ssb->chars, ssb->len);
    buf[len] = '\0';
    ObjString *out = tmr_new_string(vm, buf, len);
    free(buf);
    vm_pop_roots(vm, 4);
    return tmr_obj_value(out);
  }
  return tmr_number(tmr_to_number(vm, a) + tmr_to_number(vm, b));
}

Value tmr_binary_sub(Value a, Value b) {
  return tmr_number(tmr_as_number(a) - tmr_as_number(b));
}
Value tmr_binary_mul(Value a, Value b) {
  return tmr_number(tmr_as_number(a) * tmr_as_number(b));
}
Value tmr_binary_div(Value a, Value b) {
  return tmr_number(tmr_as_number(a) / tmr_as_number(b));
}
Value tmr_binary_mod(Value a, Value b) {
  return tmr_number(fmod(tmr_as_number(a), tmr_as_number(b)));
}

void tmr_object_set_cstr(Vm *vm, ObjObject *obj, const char *key, Value value) {
  size_t klen = strlen(key);
  for (uint32_t i = 0; i < obj->len; i++) {
    ObjString *k = obj->entries[i].key;
    if (k && k->len == klen && memcmp(k->chars, key, klen) == 0) {
      obj->entries[i].value = value;
      return;
    }
  }
  if (obj->len >= obj->cap) {
    uint32_t new_cap = obj->cap < 4 ? 4 : obj->cap * 2;
    obj->entries = (ObjEntry *)tmr_realloc(vm, obj->entries, obj->cap * sizeof(ObjEntry), new_cap * sizeof(ObjEntry));
    obj->cap = new_cap;
  }
  ObjString *ks = tmr_new_string(vm, key, klen);
  obj->entries[obj->len].key = ks;
  obj->entries[obj->len].value = value;
  obj->len++;
}

Value tmr_object_get_cstr(Vm *vm, ObjObject *obj, const char *key) {
  size_t klen = strlen(key);
  for (uint32_t i = 0; i < obj->len; i++) {
    ObjString *k = obj->entries[i].key;
    if (k && k->len == klen && memcmp(k->chars, key, klen) == 0) return obj->entries[i].value;
  }
  (void)vm;
  return tmr_null();
}

static bool key_to_array_index(Vm *vm, Value key, uint32_t *index) {
  if (TMR_IS_NUMBER(key)) {
    double d = tmr_as_number(key);
    if (d >= 0 && d < 4294967295.0 && floor(d) == d) { *index = (uint32_t)d; return true; }
    return false;
  }
  if (tmr_value_is_string(key)) {
    ObjString *s = TMR_AS_STRING(key);
    if (s->len == 0) return false;
    for (uint32_t i = 0; i < s->len; i++) {
      if (s->chars[i] < '0' || s->chars[i] > '9') return false;
    }
    errno = 0;
    unsigned long v = strtoul(s->chars, NULL, 10);
    if (!errno && v < 4294967295UL) { *index = (uint32_t)v; return true; }
  }
  return false;
}

Value tmr_get_property(Vm *vm, Value obj, Value key) {
  if (tmr_value_is_string(obj)) {
    ObjString *s = TMR_AS_STRING(obj);
    if (tmr_value_is_string(key)) {
      ObjString *k = TMR_AS_STRING(key);
      if (k->len == 6 && memcmp(k->chars, "length", 6) == 0) return tmr_number((double)s->utf16_len);
    }
    uint32_t idx;
    if (key_to_array_index(vm, key, &idx)) {
      bool found = false;
      int byte = tmr_string_utf16_index_to_byte(s, idx, &found);
      if (!found) return tmr_null();
      size_t adv = 1;
      utf8_decode((const uint8_t *)s->chars + byte, s->len - (size_t)byte, &adv);
      return tmr_obj_value(tmr_new_string(vm, s->chars + byte, adv));
    }
    return tmr_null();
  }
  if (tmr_value_is_array(obj)) {
    ObjArray *arr = TMR_AS_ARRAY(obj);
    if (tmr_value_is_string(key)) {
      ObjString *k = TMR_AS_STRING(key);
      if (k->len == 6 && memcmp(k->chars, "length", 6) == 0) return tmr_number((double)arr->len);
    }
    uint32_t idx;
    if (key_to_array_index(vm, key, &idx)) {
      if (idx < arr->len) return arr->items[idx];
      return tmr_null();
    }
    return tmr_null();
  }
  if (tmr_value_is_object(obj)) {
    ObjObject *o = TMR_AS_OBJECT(obj);
    Value ks = tmr_value_to_string_value(vm, key);
    ObjString *k = TMR_AS_STRING(ks);
    for (uint32_t i = 0; i < o->len; i++) {
      if (o->entries[i].key && string_equals(o->entries[i].key, k)) return o->entries[i].value;
    }
    return tmr_null();
  }
  if (TMR_IS_NULL(obj)) {
    vm_error(vm, "TypeError: cannot read property of null");
    return tmr_null();
  }
  return tmr_null();
}

void tmr_set_property(Vm *vm, Value obj, Value key, Value value) {
  if (tmr_value_is_array(obj)) {
    ObjArray *arr = TMR_AS_ARRAY(obj);
    if (tmr_value_is_string(key) && tmr_string_equal_cstr(TMR_AS_STRING(key), "length")) {
      double d = tmr_to_number(vm, value);
      if (d >= 0 && d < 10000000 && floor(d) == d) {
        uint32_t newlen = (uint32_t)d;
        if (newlen > arr->len) {
          while (arr->len < newlen) tmr_array_push(vm, arr, tmr_null());
        } else {
          arr->len = newlen;
        }
      }
      return;
    }
    uint32_t idx;
    if (key_to_array_index(vm, key, &idx)) {
      if (idx >= arr->len) {
        while (arr->len <= idx) tmr_array_push(vm, arr, tmr_null());
      }
      arr->items[idx] = value;
      return;
    }
    vm_error(vm, "TypeError: cannot set non-index property on array");
    return;
  }
  if (tmr_value_is_object(obj)) {
    ObjObject *o = TMR_AS_OBJECT(obj);
    Value ks = tmr_value_to_string_value(vm, key);
    ObjString *k = TMR_AS_STRING(ks);
    for (uint32_t i = 0; i < o->len; i++) {
      if (o->entries[i].key && string_equals(o->entries[i].key, k)) {
        o->entries[i].value = value;
        return;
      }
    }
    if (o->len >= o->cap) {
      uint32_t new_cap = o->cap < 4 ? 4 : o->cap * 2;
      o->entries = (ObjEntry *)tmr_realloc(vm, o->entries, o->cap * sizeof(ObjEntry), new_cap * sizeof(ObjEntry));
      o->cap = new_cap;
    }
    o->entries[o->len].key = k;
    o->entries[o->len].value = value;
    o->len++;
    return;
  }
  if (TMR_IS_NULL(obj)) {
    vm_error(vm, "TypeError: cannot set property of null");
    return;
  }
  vm_error(vm, "TypeError: cannot set property on primitive value");
}

/* Node-style console.log formatting for print(). */
static void inspect_value(Vm *vm, Value value, bool top, FILE *out);

static void inspect_string(ObjString *s, bool top, FILE *out) {
  if (top) {
    fwrite(s->chars, 1, s->len, out);
    return;
  }
  fputc('\'', out);
  for (uint32_t i = 0; i < s->len; i++) {
    char c = s->chars[i];
    if (c == '\'') fputs("\\'", out);
    else if (c == '\\') fputs("\\\\", out);
    else if (c == '\n') fputs("\\n", out);
    else fputc(c, out);
  }
  fputc('\'', out);
}

static void inspect_value(Vm *vm, Value value, bool top, FILE *out) {
  if (TMR_IS_NUMBER(value)) {
    char buf[128];
    js_number_to_string(tmr_as_number(value), buf, sizeof(buf));
    fputs(buf, out);
    return;
  }
  if (value == TMR_TAG_TRUE) { fputs("true", out); return; }
  if (value == TMR_TAG_FALSE) { fputs("false", out); return; }
  if (TMR_IS_NULL(value)) { fputs("null", out); return; }
  if (tmr_value_is_string(value)) { inspect_string(TMR_AS_STRING(value), top, out); return; }
  if (tmr_value_is_array(value)) {
    ObjArray *arr = TMR_AS_ARRAY(value);
    if (arr->len == 0) { fputs("[]", out); return; }
    fputs("[ ", out);
    for (uint32_t i = 0; i < arr->len; i++) {
      if (i > 0) fputs(", ", out);
      inspect_value(vm, arr->items[i], false, out);
    }
    fputs(" ]", out);
    return;
  }
  if (tmr_value_is_object(value)) {
    ObjObject *o = TMR_AS_OBJECT(value);
    if (o->len == 0) { fputs("{}", out); return; }
    fputs("{ ", out);
    for (uint32_t i = 0; i < o->len; i++) {
      if (i > 0) fputs(", ", out);
      ObjString *k = o->entries[i].key;
      bool ident = k->len > 0 && (isalpha((unsigned char)k->chars[0]) || k->chars[0] == '_');
      for (uint32_t j = 1; j < k->len && ident; j++) {
        if (!isalnum((unsigned char)k->chars[j]) && k->chars[j] != '_') ident = false;
      }
      if (ident) fwrite(k->chars, 1, k->len, out);
      else inspect_string(k, false, out);
      fputs(": ", out);
      inspect_value(vm, o->entries[i].value, false, out);
    }
    fputs(" }", out);
    return;
  }
  if (tmr_value_is_function(value)) {
    ObjFunction *fn = TMR_AS_FUNCTION(value);
    fprintf(out, "[Function: %s]", fn->name ? fn->name : "anonymous");
    return;
  }
}

void tmr_print_value(Vm *vm, Value value) {
  inspect_value(vm, value, true, stdout);
}

static Value call_user_stub_thread(Vm *vm, uint32_t id, const Value *args, int argc, Value *out) {
  (void)id; (void)args; (void)argc;
  *out = tmr_null();
  return *out;
}

Value tmr_call_builtin(Vm *vm, uint32_t id, const Value *args, int argc) {
  switch (id) {
    case BI_PRINT:
      for (int i = 0; i < argc; i++) {
        if (i > 0) fputc(' ', stdout);
        inspect_value(vm, args[i], true, stdout);
      }
      fputc('\n', stdout);
      return tmr_null();
    case BI_APPEND: {
      if (argc < 2 || !tmr_value_is_array(args[0])) {
        vm_error(vm, "TypeError: append() requires an array receiver and one value");
        return tmr_null();
      }
      ObjArray *arr = TMR_AS_ARRAY(args[0]);
      tmr_array_push(vm, arr, args[1]);
      return tmr_number((double)arr->len);
    }
    case BI_CREATE_THREAD:
    case BI_SEND:
    case BI_STOP_THREAD:
      return tmr_null();
    case BI_LIST_THREADS: {
      ObjArray *arr = tmr_new_array(vm, 1);
      vm_push_root(vm, tmr_obj_value(arr));
      ObjObject *thread = tmr_new_object(vm);
      vm_push_root(vm, tmr_obj_value(thread));
      Value id = tmr_number(0);
      vm_push_root(vm, id);
      tmr_object_set_cstr(vm, thread, "id", id);
      tmr_object_set_cstr(vm, thread, "isMain", tmr_bool(true));
      tmr_object_set_cstr(vm, thread, "status", tmr_obj_value(tmr_new_string_value(vm, "main")));
      tmr_array_push(vm, arr, tmr_obj_value(thread));
      vm_pop_roots(vm, 3);
      return tmr_obj_value(arr);
    }
    case BI_ABS: return tmr_number(fabs(tmr_to_number(vm, argc > 0 ? args[0] : tmr_null())));
    case BI_SQRT: return tmr_number(sqrt(tmr_to_number(vm, argc > 0 ? args[0] : tmr_null())));
    case BI_POW: return tmr_number(pow(tmr_to_number(vm, argc > 0 ? args[0] : tmr_null()), tmr_to_number(vm, argc > 1 ? args[1] : tmr_null())));
    case BI_FLOOR: return tmr_number(floor(tmr_to_number(vm, argc > 0 ? args[0] : tmr_null())));
    case BI_CEIL: return tmr_number(ceil(tmr_to_number(vm, argc > 0 ? args[0] : tmr_null())));
    case BI_ROUND: {
      double d = tmr_to_number(vm, argc > 0 ? args[0] : tmr_null());
      if (d != d || isinf(d)) return tmr_number(d);
      return tmr_number(floor(d + 0.5));
    }
    case BI_MIN: {
      double a = tmr_to_number(vm, argc > 0 ? args[0] : tmr_null());
      double b = tmr_to_number(vm, argc > 1 ? args[1] : tmr_null());
      if (a != a || b != b) return tmr_number(NAN);
      return tmr_number(a < b ? a : b);
    }
    case BI_MAX: {
      double a = tmr_to_number(vm, argc > 0 ? args[0] : tmr_null());
      double b = tmr_to_number(vm, argc > 1 ? args[1] : tmr_null());
      if (a != a || b != b) return tmr_number(NAN);
      return tmr_number(a > b ? a : b);
    }
    case BI_SIN: return tmr_number(sin(tmr_to_number(vm, argc > 0 ? args[0] : tmr_null())));
    case BI_COS: return tmr_number(cos(tmr_to_number(vm, argc > 0 ? args[0] : tmr_null())));
    case BI_TAN: return tmr_number(tan(tmr_to_number(vm, argc > 0 ? args[0] : tmr_null())));
    case BI_LOG: return tmr_number(log(tmr_to_number(vm, argc > 0 ? args[0] : tmr_null())));
    case BI_EXP: return tmr_number(exp(tmr_to_number(vm, argc > 0 ? args[0] : tmr_null())));
    case BI_RANDOM: {
      uint64_t x = vm->rng_state;
      x ^= x << 13; x ^= x >> 7; x ^= x << 17;
      vm->rng_state = x;
      double r = (double)(x >> 11) * (1.0 / 9007199254740992.0);
      return tmr_number(r);
    }
    default:
      return tmr_null();
  }
}
