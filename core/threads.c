/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR thread API: createThread/send/listThreads/stopThread using pthreads and
 * isolated VM heaps with JSON-copied messages (strict forbids outer captures).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <pthread.h>
#include <unistd.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include "vm.h"

typedef struct ReplyNode {
  char *json;
  struct ReplyNode *next;
} ReplyNode;

typedef struct ThreadJob {
  uint32_t func_idx;
  char *data_json;
  Value on_reply;
  ReplyNode *replies;
  ReplyNode *replies_tail;
  char *return_json;
  int finished;
  struct ThreadJob *next;
} ThreadJob;

typedef struct ThreadSlot {
  int active;
  int stop;
  int running;
  Value handler;
  uint32_t func_idx;
  pthread_t thread;
  ThreadJob *queue_head;
  ThreadJob *queue_tail;
  ThreadJob *done_head;
  ThreadJob *done_tail;
} ThreadSlot;

struct TmrThreadPool {
  Vm *vm;
  int max_threads;
  ThreadSlot *slots;
  pthread_mutex_t lock;
  pthread_cond_t cond;
};

/* ----------------------------- JSON encode ------------------------------ */

typedef struct { char *data; size_t len, cap; } StrBuf;

static void sb_append(StrBuf *b, const char *s, size_t n) {
  if (b->len + n + 1 > b->cap) {
    size_t cap = b->cap ? b->cap * 2 : 64;
    while (cap < b->len + n + 1) cap *= 2;
    b->data = (char *)realloc(b->data, cap);
    if (!b->data) abort();
    b->cap = cap;
  }
  memcpy(b->data + b->len, s, n);
  b->len += n;
  b->data[b->len] = '\0';
}
static void sb_str(StrBuf *b, const char *s) { sb_append(b, s, strlen(s)); }

static void json_encode(Vm *vm, Value v, StrBuf *b, int depth);

static void json_encode_string(const char *s, size_t len, StrBuf *b) {
  sb_append(b, "\"", 1);
  for (size_t i = 0; i < len; i++) {
    unsigned char c = (unsigned char)s[i];
    switch (c) {
      case '"': sb_str(b, "\\\""); break;
      case '\\': sb_str(b, "\\\\"); break;
      case '\n': sb_str(b, "\\n"); break;
      case '\r': sb_str(b, "\\r"); break;
      case '\t': sb_str(b, "\\t"); break;
      case '\b': sb_str(b, "\\b"); break;
      case '\f': sb_str(b, "\\f"); break;
      default:
        if (c < 0x20) {
          char tmp[8];
          snprintf(tmp, sizeof(tmp), "\\u%04x", c);
          sb_str(b, tmp);
        } else {
          sb_append(b, (const char *)&c, 1);
        }
    }
  }
  sb_append(b, "\"", 1);
}

static void json_encode(Vm *vm, Value v, StrBuf *b, int depth) {
  if (depth > 64) { sb_str(b, "null"); return; }
  if (TMR_IS_NUMBER(v)) {
    double d = tmr_as_number(v);
    if (d != d || isinf(d)) { sb_str(b, "null"); return; }
    char tmp[64];
    snprintf(tmp, sizeof(tmp), "%.17g", d);
    sb_str(b, tmp);
    return;
  }
  if (v == TMR_TAG_TRUE) { sb_str(b, "true"); return; }
  if (v == TMR_TAG_FALSE) { sb_str(b, "false"); return; }
  if (TMR_IS_NULL(v)) { sb_str(b, "null"); return; }
  if (tmr_value_is_string(v)) {
    ObjString *s = TMR_AS_STRING(v);
    json_encode_string(s->chars, s->len, b);
    return;
  }
  if (tmr_value_is_array(v)) {
    ObjArray *arr = TMR_AS_ARRAY(v);
    sb_str(b, "[");
    for (uint32_t i = 0; i < arr->len; i++) {
      if (i > 0) sb_str(b, ",");
      json_encode(vm, arr->items[i], b, depth + 1);
    }
    sb_str(b, "]");
    return;
  }
  if (tmr_value_is_object(v)) {
    ObjObject *o = TMR_AS_OBJECT(v);
    sb_str(b, "{");
    for (uint32_t i = 0; i < o->len; i++) {
      if (i > 0) sb_str(b, ",");
      ObjString *k = o->entries[i].key;
      json_encode_string(k->chars, k->len, b);
      sb_str(b, ":");
      json_encode(vm, o->entries[i].value, b, depth + 1);
    }
    sb_str(b, "}");
    return;
  }
  sb_str(b, "null");
}

char *tmr_value_to_json(Vm *vm, Value value) {
  StrBuf b = {0};
  json_encode(vm, value, &b, 0);
  if (!b.data) { b.data = (char *)malloc(1); b.data[0] = '\0'; }
  return b.data;
}

/* ----------------------------- JSON decode ------------------------------ */

typedef struct { const char *s; size_t pos, len; Vm *vm; } JParser;

static void jp_ws(JParser *p) {
  while (p->pos < p->len && isspace((unsigned char)p->s[p->pos])) p->pos++;
}

static Value jp_value(JParser *p, int depth);

static void jp_utf8(StrBuf *b, uint32_t cp) {
  char tmp[4];
  size_t n;
  if (cp < 0x80) { tmp[0] = (char)cp; n = 1; }
  else if (cp < 0x800) { tmp[0] = (char)(0xc0 | (cp >> 6)); tmp[1] = (char)(0x80 | (cp & 0x3f)); n = 2; }
  else if (cp < 0x10000) { tmp[0] = (char)(0xe0 | (cp >> 12)); tmp[1] = (char)(0x80 | ((cp >> 6) & 0x3f)); tmp[2] = (char)(0x80 | (cp & 0x3f)); n = 3; }
  else { tmp[0] = (char)(0xf0 | (cp >> 18)); tmp[1] = (char)(0x80 | ((cp >> 12) & 0x3f)); tmp[2] = (char)(0x80 | ((cp >> 6) & 0x3f)); tmp[3] = (char)(0x80 | (cp & 0x3f)); n = 4; }
  sb_append(b, tmp, n);
}

static char *jp_string(JParser *p) {
  if (p->pos >= p->len || p->s[p->pos] != '"') return NULL;
  p->pos++;
  StrBuf b = {0};
  while (p->pos < p->len) {
    char c = p->s[p->pos++];
    if (c == '"') {
      if (!b.data) { b.data = (char *)malloc(1); b.data[0] = '\0'; }
      return b.data;
    }
    if (c == '\\') {
      if (p->pos >= p->len) break;
      char e = p->s[p->pos++];
      switch (e) {
        case '"': sb_append(&b, "\"", 1); break;
        case '\\': sb_append(&b, "\\", 1); break;
        case '/': sb_append(&b, "/", 1); break;
        case 'b': sb_append(&b, "\b", 1); break;
        case 'f': sb_append(&b, "\f", 1); break;
        case 'n': sb_append(&b, "\n", 1); break;
        case 'r': sb_append(&b, "\r", 1); break;
        case 't': sb_append(&b, "\t", 1); break;
        case 'u': {
          if (p->pos + 4 > p->len) { free(b.data); return NULL; }
          uint32_t cp = 0;
          for (int i = 0; i < 4; i++) {
            char h = p->s[p->pos++];
            cp <<= 4;
            if (h >= '0' && h <= '9') cp |= (uint32_t)(h - '0');
            else if (h >= 'a' && h <= 'f') cp |= (uint32_t)(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') cp |= (uint32_t)(h - 'A' + 10);
            else { free(b.data); return NULL; }
          }
          jp_utf8(&b, cp);
          break;
        }
        default: sb_append(&b, &e, 1); break;
      }
    } else {
      sb_append(&b, &c, 1);
    }
  }
  free(b.data);
  return NULL;
}

static Value jp_value(JParser *p, int depth) {
  if (depth > 64) return tmr_null();
  jp_ws(p);
  if (p->pos >= p->len) return tmr_null();
  char c = p->s[p->pos];
  if (c == '"') {
    char *str = jp_string(p);
    if (!str) return tmr_null();
    ObjString *s = tmr_new_string(p->vm, str, strlen(str));
    free(str);
    return tmr_obj_value(s);
  }
  if (c == '[') {
    p->pos++;
    ObjArray *arr = tmr_new_array(p->vm, 4);
    Value arrv = tmr_obj_value(arr);
    vm_push_root(p->vm, arrv);
    jp_ws(p);
    if (p->pos < p->len && p->s[p->pos] == ']') { p->pos++; vm_pop_roots(p->vm, 1); return arrv; }
    while (p->pos < p->len) {
      Value item = jp_value(p, depth + 1);
      tmr_array_push(p->vm, arr, item);
      jp_ws(p);
      if (p->pos < p->len && p->s[p->pos] == ',') { p->pos++; continue; }
      if (p->pos < p->len && p->s[p->pos] == ']') { p->pos++; break; }
      break;
    }
    vm_pop_roots(p->vm, 1);
    return arrv;
  }
  if (c == '{') {
    p->pos++;
    ObjObject *obj = tmr_new_object(p->vm);
    Value objv = tmr_obj_value(obj);
    vm_push_root(p->vm, objv);
    jp_ws(p);
    if (p->pos < p->len && p->s[p->pos] == '}') { p->pos++; vm_pop_roots(p->vm, 1); return objv; }
    while (p->pos < p->len) {
      jp_ws(p);
      char *key = jp_string(p);
      if (!key) break;
      jp_ws(p);
      if (p->pos < p->len && p->s[p->pos] == ':') p->pos++;
      Value val = jp_value(p, depth + 1);
      tmr_object_set_cstr(p->vm, obj, key, val);
      free(key);
      jp_ws(p);
      if (p->pos < p->len && p->s[p->pos] == ',') { p->pos++; continue; }
      if (p->pos < p->len && p->s[p->pos] == '}') { p->pos++; break; }
      break;
    }
    vm_pop_roots(p->vm, 1);
    return objv;
  }
  if (strncmp(p->s + p->pos, "true", 4) == 0) { p->pos += 4; return tmr_bool(true); }
  if (strncmp(p->s + p->pos, "false", 5) == 0) { p->pos += 5; return tmr_bool(false); }
  if (strncmp(p->s + p->pos, "null", 4) == 0) { p->pos += 4; return tmr_null(); }
  char *end = NULL;
  double d = strtod(p->s + p->pos, &end);
  if (end && end != p->s + p->pos) {
    p->pos = (size_t)(end - p->s);
    return tmr_number(d);
  }
  return tmr_null();
}

Value tmr_json_to_value(Vm *vm, const char *json) {
  if (!json) return tmr_null();
  JParser p = { json, 0, strlen(json), vm };
  return jp_value(&p, 0);
}

/* ------------------------------ worker loop ----------------------------- */

typedef struct WorkerCtx {
  TmrThreadPool *pool;
  ThreadJob *job;
  ObjNative *native;
  ThreadJob *owner_job;
  struct WorkerCtx *prev;
} WorkerCtx;


static Value reply_callback(Vm *vm, void *ctx, int argc, const Value *args) {
  WorkerCtx *wc = (WorkerCtx *)ctx;
  char *json = tmr_value_to_json(vm, argc > 0 ? args[0] : tmr_null());
  ReplyNode *node = (ReplyNode *)calloc(1, sizeof(ReplyNode));
  node->json = json;
  TmrThreadPool *pool = wc->pool;
  pthread_mutex_lock(&pool->lock);
  ThreadJob *job = wc->job;
  if (!job->replies) job->replies = node; else job->replies_tail->next = node;
  job->replies_tail = node;
  pthread_mutex_unlock(&pool->lock);
  return tmr_null();
}

typedef struct WorkerStart {
  TmrThreadPool *pool;
  int slot_id;
} WorkerStart;

static void *thread_worker_main(void *arg) {
  WorkerStart *ws = (WorkerStart *)arg;
  TmrThreadPool *pool = ws->pool;
  int slot_id = ws->slot_id;
  free(ws);
  Vm *src = pool->vm;
  Vm *wvm = vm_create();
  char err[256];
  if (!vm_load_tslb(wvm, src->raw_image, src->raw_size, err, sizeof(err))) {
    pthread_mutex_lock(&pool->lock);
    pool->slots[slot_id].running = 0;
    pthread_mutex_unlock(&pool->lock);
    vm_destroy(wvm);
    return NULL;
  }
  for (;;) {
    pthread_mutex_lock(&pool->lock);
    ThreadSlot *slot = &pool->slots[slot_id];
    while (!slot->queue_head && !slot->stop) pthread_cond_wait(&pool->cond, &pool->lock);
    if (slot->stop && !slot->queue_head) {
      pthread_mutex_unlock(&pool->lock);
      break;
    }
    ThreadJob *job = slot->queue_head;
    slot->queue_head = job->next;
    if (!slot->queue_head) slot->queue_tail = NULL;
    slot->running = 1;
    pthread_mutex_unlock(&pool->lock);

    Value data = tmr_json_to_value(wvm, job->data_json ? job->data_json : "null");
    vm_push_root(wvm, data);
    WorkerCtx wc;
    memset(&wc, 0, sizeof(wc));
    wc.pool = pool;
    wc.job = job;
    ObjNative *native = tmr_new_native(wvm, reply_callback, &wc);
    Value replyv = tmr_obj_value(native);
    vm_push_root(wvm, replyv);
    Value args[2] = { data, replyv };
    Value result = tmr_null();
    vm_call_index(wvm, job->func_idx, args, 2, &result, err, sizeof(err));
    vm_pop_roots(wvm, 2);
    if (!job->replies && !TMR_IS_NULL(result)) {
      char *json = tmr_value_to_json(wvm, result);
      ReplyNode *node = (ReplyNode *)calloc(1, sizeof(ReplyNode));
      node->json = json;
      pthread_mutex_lock(&pool->lock);
      job->replies = node;
      job->replies_tail = node;
      pthread_mutex_unlock(&pool->lock);
    }
    pthread_mutex_lock(&pool->lock);
    job->finished = 1;
    job->next = NULL;
    if (!slot->done_head) slot->done_head = job; else slot->done_tail->next = job;
    slot->done_tail = job;
    slot->running = 0;
    pthread_mutex_unlock(&pool->lock);
  }
  vm_destroy(wvm);
  return NULL;
}

/* ------------------------------ pool API -------------------------------- */

static int thread_id_from_value(Vm *vm, Value target) {
  if (TMR_IS_NUMBER(target)) return (int)tmr_as_number(target);
  if (tmr_value_is_object(target)) {
    Value id = tmr_object_get_cstr(vm, TMR_AS_OBJECT(target), "id");
    if (TMR_IS_NUMBER(id)) return (int)tmr_as_number(id);
  }
  return -1;
}

static void ensure_pool(Vm *vm) {
  if (vm->threads) return;
  TmrThreadPool *pool = (TmrThreadPool *)calloc(1, sizeof(TmrThreadPool));
  if (!pool) abort();
#ifdef _WIN32
  int max_threads = 4;
#else
  long cpus = sysconf(_SC_NPROCESSORS_ONLN);
  int max_threads = (int)(cpus > 0 ? cpus : 4);
#endif
  if (max_threads < 2) max_threads = 2;
  if (max_threads > 9) max_threads = 9; /* ids 0..8 */
  pool->vm = vm;
  pool->max_threads = max_threads;
  pool->slots = (ThreadSlot *)calloc((size_t)max_threads, sizeof(ThreadSlot));
  for (int i = 0; i < max_threads; i++) pool->slots[i].handler = tmr_null();
  pthread_mutex_init(&pool->lock, NULL);
  pthread_cond_init(&pool->cond, NULL);
  vm->threads = pool;
}

Value tmr_thread_create(Vm *vm, uint32_t id, Value handler) {
  ensure_pool(vm);
  TmrThreadPool *pool = vm->threads;
  if (id == 0 || id >= (uint32_t)pool->max_threads) {
    vm_error(vm, "Thread id %u is out of range (allowed: 1..%d)", id, pool->max_threads - 1);
    return tmr_null();
  }
  if (!tmr_value_is_function(handler) || tmr_as_obj(handler)->type != OBJ_FUNCTION) {
    vm_error(vm, "createThread handler must be a function");
    return tmr_null();
  }
  ThreadSlot *slot = &pool->slots[id];
  if (slot->active) {
    vm_error(vm, "Thread %u is already running", id);
    return tmr_null();
  }
  slot->active = 1;
  slot->stop = 0;
  slot->running = 0;
  slot->handler = handler;
  slot->func_idx = TMR_AS_FUNCTION(handler)->func_idx;
  slot->queue_head = slot->queue_tail = NULL;
  slot->done_head = slot->done_tail = NULL;
  WorkerStart *ws = (WorkerStart *)calloc(1, sizeof(WorkerStart));
  ws->pool = pool;
  ws->slot_id = (int)id;
  if (pthread_create(&slot->thread, NULL, thread_worker_main, ws) != 0) {
    free(ws);
    slot->active = 0;
    vm_error(vm, "failed to start thread %u", id);
    return tmr_null();
  }
  ObjObject *thread = tmr_new_object(vm);
  tmr_object_set_cstr(vm, thread, "id", tmr_number((double)id));
  tmr_object_set_cstr(vm, thread, "isMain", tmr_bool(false));
  tmr_object_set_cstr(vm, thread, "status", tmr_obj_value(tmr_new_string_value(vm, "running")));
  return tmr_obj_value(thread);
}

Value tmr_thread_send(Vm *vm, Value target, Value data, Value on_reply) {
  if (!vm->threads) {
    vm_error(vm, "Thread is not running");
    return tmr_null();
  }
  TmrThreadPool *pool = vm->threads;
  int id = thread_id_from_value(vm, target);
  if (id <= 0 || id >= pool->max_threads || !pool->slots[id].active) {
    vm_error(vm, "Thread %d is not running", id);
    return tmr_null();
  }
  ThreadJob *job = (ThreadJob *)calloc(1, sizeof(ThreadJob));
  job->func_idx = pool->slots[id].func_idx;
  job->data_json = tmr_value_to_json(vm, data);
  job->on_reply = tmr_value_is_function(on_reply) ? on_reply : tmr_null();
  pthread_mutex_lock(&pool->lock);
  ThreadSlot *slot = &pool->slots[id];
  if (!slot->queue_head) slot->queue_head = job; else slot->queue_tail->next = job;
  slot->queue_tail = job;
  pthread_cond_broadcast(&pool->cond);
  pthread_mutex_unlock(&pool->lock);
  return tmr_null();
}

Value tmr_thread_stop(Vm *vm, Value target) {
  if (!vm->threads) return tmr_bool(false);
  TmrThreadPool *pool = vm->threads;
  int id = thread_id_from_value(vm, target);
  if (id <= 0 || id >= pool->max_threads) return tmr_bool(false);
  ThreadSlot *slot = &pool->slots[id];
  pthread_mutex_lock(&pool->lock);
  if (!slot->active) { pthread_mutex_unlock(&pool->lock); return tmr_bool(false); }
  slot->stop = 1;
  int busy = slot->running;
  pthread_cond_broadcast(&pool->cond);
  pthread_mutex_unlock(&pool->lock);
  (void)busy;
  pthread_join(slot->thread, NULL);
  pthread_mutex_lock(&pool->lock);
  /* Drop queued jobs. */
  ThreadJob *job = slot->queue_head;
  while (job) {
    ThreadJob *next = job->next;
    free(job->data_json);
    ReplyNode *r = job->replies;
    while (r) { ReplyNode *rn = r->next; free(r->json); free(r); r = rn; }
    free(job);
    job = next;
  }
  job = slot->done_head;
  while (job) {
    ThreadJob *next = job->next;
    free(job->data_json);
    ReplyNode *r = job->replies;
    while (r) { ReplyNode *rn = r->next; free(r->json); free(r); r = rn; }
    free(job);
    job = next;
  }
  slot->queue_head = slot->queue_tail = NULL;
  slot->done_head = slot->done_tail = NULL;
  slot->active = 0;
  slot->stop = 0;
  slot->handler = tmr_null();
  pthread_mutex_unlock(&pool->lock);
  return tmr_bool(true);
}

Value tmr_thread_list(Vm *vm) {
  ensure_pool(vm);
  TmrThreadPool *pool = vm->threads;
  ObjArray *arr = tmr_new_array(vm, (uint32_t)pool->max_threads);
  for (int i = 0; i < pool->max_threads; i++) {
    ObjObject *t = tmr_new_object(vm);
    tmr_object_set_cstr(vm, t, "id", tmr_number((double)i));
    tmr_object_set_cstr(vm, t, "isMain", tmr_bool(i == 0));
    const char *status = i == 0 ? "main" : (pool->slots[i].active ? "running" : "idle");
    tmr_object_set_cstr(vm, t, "status", tmr_obj_value(tmr_new_string_value(vm, status)));
    tmr_array_push(vm, arr, tmr_obj_value(t));
  }
  return tmr_obj_value(arr);
}

void tmr_threads_mark(Vm *vm) {
  if (!vm->threads) return;
  TmrThreadPool *pool = vm->threads;
  for (int i = 0; i < pool->max_threads; i++) {
    if (pool->slots[i].active) tmr_gc_mark_value(vm, pool->slots[i].handler);
  }
  /* Jobs' onReply callbacks are rooted while queued. */
  pthread_mutex_lock(&pool->lock);
  for (int i = 0; i < pool->max_threads; i++) {
    for (ThreadJob *j = pool->slots[i].queue_head; j; j = j->next) {
      tmr_gc_mark_value(vm, j->on_reply);
    }
    for (ThreadJob *j = pool->slots[i].done_head; j; j = j->next) {
      tmr_gc_mark_value(vm, j->on_reply);
    }
  }
  pthread_mutex_unlock(&pool->lock);
}

int tmr_threads_busy(Vm *vm) {
  if (!vm->threads) return 0;
  TmrThreadPool *pool = vm->threads;
  pthread_mutex_lock(&pool->lock);
  int busy = 0;
  for (int i = 1; i < pool->max_threads; i++) {
    if (pool->slots[i].queue_head || pool->slots[i].running || pool->slots[i].done_head) { busy = 1; break; }
  }
  pthread_mutex_unlock(&pool->lock);
  return busy;
}

void tmr_threads_poll(Vm *vm) {
  if (!vm->threads) return;
  TmrThreadPool *pool = vm->threads;
  for (;;) {
    pthread_mutex_lock(&pool->lock);
    int id = -1;
    ThreadJob *job = NULL;
    for (int i = 1; i < pool->max_threads && !job; i++) {
      ThreadJob *j = pool->slots[i].done_head;
      if (j) { id = i; job = j; break; }
    }
    if (!job) { pthread_mutex_unlock(&pool->lock); break; }
    ThreadSlot *slot = &pool->slots[id];
    slot->done_head = job->next;
    if (!slot->done_head) slot->done_tail = NULL;
    pthread_mutex_unlock(&pool->lock);

    if (tmr_value_is_function(job->on_reply)) {
      char *reply_json = NULL;
      if (job->replies) reply_json = job->replies->json;
      Value arg = reply_json ? tmr_json_to_value(vm, reply_json) : tmr_null();
      if (reply_json) {
        Value result = tmr_null();
        char err[256] = {0};
        vm_call_value(vm, job->on_reply, &arg, 1, &result, err, sizeof(err));
      }
    }
    ReplyNode *r = job->replies;
    while (r) { ReplyNode *rn = r->next; free(r->json); free(r); r = rn; }
    free(job->data_json);
    free(job->return_json);
    free(job);
  }
}

void tmr_threads_free(Vm *vm) {
  if (!vm->threads) return;
  TmrThreadPool *pool = vm->threads;
  for (int i = 1; i < pool->max_threads; i++) {
    ThreadSlot *slot = &pool->slots[i];
    if (!slot->active) continue;
    pthread_mutex_lock(&pool->lock);
    slot->stop = 1;
    int busy = slot->running;
    pthread_cond_broadcast(&pool->cond);
    pthread_mutex_unlock(&pool->lock);
    (void)busy;
    pthread_join(slot->thread, NULL);
    ThreadJob *job = slot->queue_head;
    while (job) {
      ThreadJob *next = job->next;
      free(job->data_json);
      ReplyNode *r = job->replies;
      while (r) { ReplyNode *rn = r->next; free(r->json); free(r); r = rn; }
      free(job);
      job = next;
    }
    job = slot->done_head;
    while (job) {
      ThreadJob *next = job->next;
      free(job->data_json);
      ReplyNode *r = job->replies;
      while (r) { ReplyNode *rn = r->next; free(r->json); free(r); r = rn; }
      free(job);
      job = next;
    }
    slot->active = 0;
  }
  /* Give detached workers a brief moment to exit before the VM heap goes away;
   * isolated VMs only hold their own heap, but raw_image is owned by src VM. */
#ifdef _WIN32
  Sleep(2);
#else
  struct timespec ts = {0, 2000000};
  nanosleep(&ts, NULL);
#endif
  pthread_mutex_destroy(&pool->lock);
  pthread_cond_destroy(&pool->cond);
  free(pool->slots);
  free(pool);
  vm->threads = NULL;
}
