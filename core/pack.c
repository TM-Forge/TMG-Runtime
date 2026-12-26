/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMPK asset pack loader and embedded footer reader.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#endif
#include "pack.h"
#include "lz.h"

static uint32_t rd32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static void set_err(char *err, size_t errlen, const char *msg) {
  if (err && errlen) snprintf(err, errlen, "%s", msg);
}

int tmr_pack_load(const uint8_t *data, size_t size, TmrPack *pack, char *err, size_t errlen) {
  memset(pack, 0, sizeof(*pack));
  if (!data || size < TMPK_HEADER_SIZE) { set_err(err, errlen, "TMPK file is too small"); return 0; }
  if (memcmp(data, TMPK_MAGIC, 4) != 0) { set_err(err, errlen, "invalid TMPK magic"); return 0; }
  if (rd16(data + 4) != TMPK_VER) { set_err(err, errlen, "unsupported TMPK version"); return 0; }
  uint32_t count = rd32(data + 8);
  uint32_t total = rd32(data + 12);
  if (total > size) { set_err(err, errlen, "truncated TMPK file"); return 0; }
  if ((uint64_t)TMPK_HEADER_SIZE + (uint64_t)count * TMPK_ENTRY_SIZE > total) {
    set_err(err, errlen, "TMPK entry table out of bounds"); return 0;
  }
  pack->buffer = (uint8_t *)malloc(total ? total : 1);
  if (!pack->buffer) abort();
  memcpy(pack->buffer, data, total);
  pack->size = total;
  pack->count = count;
  pack->entries = (TmrPackEntry *)calloc(count ? count : 1, sizeof(TmrPackEntry));
  const uint8_t *buf = pack->buffer;
  for (uint32_t i = 0; i < count; i++) {
    const uint8_t *p = buf + TMPK_HEADER_SIZE + i * TMPK_ENTRY_SIZE;
    uint32_t path_off = rd32(p), path_len = rd32(p + 4), offset = rd32(p + 8), dsize = rd32(p + 12);
    TmrPackEntry *e = &pack->entries[i];
    e->type = rd32(p + 16);
    e->width = rd32(p + 20);
    e->height = rd32(p + 24);
    e->aux = rd32(p + 28);
    e->original_size = rd32(p + 32);
    e->hash = rd32(p + 36);
    e->flags = rd32(p + 40);
    if ((uint64_t)path_off + path_len > total || (uint64_t)offset + dsize > total) {
      tmr_pack_free(pack); set_err(err, errlen, "TMPK entry out of bounds"); return 0;
    }
    e->path = (char *)malloc(path_len + 1);
    if (!e->path) abort();
    memcpy(e->path, buf + path_off, path_len);
    e->path[path_len] = '\0';
    uint32_t out_size = (e->flags & TMPK_FLAG_LZ) ? e->original_size : dsize;
    e->data_size = out_size;
    e->data = (uint8_t *)malloc(out_size ? out_size : 1);
    if (!e->data) abort();
    if (e->flags & TMPK_FLAG_LZ) {
      if (!tmr_lz_decompress(buf + offset, dsize, e->data, out_size)) {
        tmr_pack_free(pack); set_err(err, errlen, "TMPK LZ decompression failed"); return 0;
      }
    } else if (dsize) {
      memcpy(e->data, buf + offset, dsize);
    }
  }
  return 1;
}

int tmr_pack_load_file(const char *path, TmrPack *pack, char *err, size_t errlen) {
  FILE *f = fopen(path, "rb");
  if (!f) { set_err(err, errlen, "cannot open pack file"); return 0; }
  fseek(f, 0, SEEK_END);
  long sz = ftell(f);
  if (sz <= 0) { fclose(f); set_err(err, errlen, "empty pack file"); return 0; }
  rewind(f);
  uint8_t *data = (uint8_t *)malloc((size_t)sz);
  if (!data) abort();
  size_t got = fread(data, 1, (size_t)sz, f);
  fclose(f);
  if (got != (size_t)sz) { free(data); set_err(err, errlen, "short read on pack file"); return 0; }
  int ok = tmr_pack_load(data, got, pack, err, errlen);
  free(data);
  return ok;
}

int tmr_pack_load_self(const char *argv0, TmrPack *pack, char *err, size_t errlen) {
#ifdef _WIN32
  wchar_t wexe[4096];
  DWORD wlen = GetModuleFileNameW(NULL, wexe, 4096);
  FILE *f = NULL;
  if (wlen > 0 && wlen < 4096) f = _wfopen(wexe, L"rb");
  if (!f && argv0) {
    wchar_t warg[4096];
    MultiByteToWideChar(CP_UTF8, 0, argv0, -1, warg, 4096);
    f = _wfopen(warg, L"rb");
  }
#else
  char exe_path[4096];
  ssize_t len = readlink("/proc/self/exe", exe_path, sizeof(exe_path) - 1);
  if (len > 0) {
    exe_path[len] = '\0';
  } else if (argv0) {
    snprintf(exe_path, sizeof(exe_path), "%s", argv0);
  } else {
    set_err(err, errlen, "cannot locate executable path");
    return 0;
  }
  FILE *f = fopen(exe_path, "rb");
#endif
  if (!f) { set_err(err, errlen, "cannot open executable"); return 0; }
  if (fseek(f, 0, SEEK_END) != 0) { fclose(f); set_err(err, errlen, "cannot seek executable"); return 0; }
  long sz = ftell(f);
  if (sz < (long)TMR_FOOTER_SIZE) { fclose(f); set_err(err, errlen, "executable has no TMR pack footer"); return 0; }
  fseek(f, sz - (long)TMR_FOOTER_SIZE, SEEK_SET);
  uint8_t footer[TMR_FOOTER_SIZE];
  if (fread(footer, 1, TMR_FOOTER_SIZE, f) != TMR_FOOTER_SIZE) { fclose(f); set_err(err, errlen, "cannot read footer"); return 0; }
  if (memcmp(footer, TMR_FOOTER_MAGIC, 8) != 0) { fclose(f); set_err(err, errlen, "executable has no TMR pack footer"); return 0; }
  uint64_t offset = 0, size = 0;
  memcpy(&offset, footer + 8, 8);
  memcpy(&size, footer + 16, 8);
  if (offset + size > (uint64_t)sz - TMR_FOOTER_SIZE || size == 0) {
    fclose(f); set_err(err, errlen, "invalid TMR pack footer offsets"); return 0;
  }
  uint8_t *data = (uint8_t *)malloc((size_t)size);
  if (!data) abort();
  fseek(f, (long)offset, SEEK_SET);
  size_t got = fread(data, 1, (size_t)size, f);
  fclose(f);
  if (got != size) { free(data); set_err(err, errlen, "short read on embedded pack"); return 0; }
  int ok = tmr_pack_load(data, (size_t)size, pack, err, errlen);
  free(data);
  return ok;
}

void tmr_pack_free(TmrPack *pack) {
  if (!pack) return;
  if (pack->entries) {
    for (uint32_t i = 0; i < pack->count; i++) {
      free(pack->entries[i].path);
      free(pack->entries[i].data);
    }
    free(pack->entries);
  }
  free(pack->buffer);
  memset(pack, 0, sizeof(*pack));
}

TmrPackEntry *tmr_pack_find(TmrPack *pack, const char *path) {
  if (!pack || !path) return NULL;
  for (uint32_t i = 0; i < pack->count; i++) {
    if (strcmp(pack->entries[i].path, path) == 0) return &pack->entries[i];
  }
  return NULL;
}

TmrPackEntry *tmr_pack_find_type(TmrPack *pack, uint32_t type) {
  if (!pack) return NULL;
  for (uint32_t i = 0; i < pack->count; i++) {
    if (pack->entries[i].type == type) return &pack->entries[i];
  }
  return NULL;
}
