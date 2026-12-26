/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TMR_PACK_H
#define TMR_PACK_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define TMPK_MAGIC "TMPK"
#define TMPK_VER 1u
#define TMPK_HEADER_SIZE 16u
#define TMPK_ENTRY_SIZE 48u
#define TMPK_TYPE_PNG 1u
#define TMPK_TYPE_WAV 2u
#define TMPK_TYPE_FONT 3u
#define TMPK_TYPE_TSLB 4u
#define TMPK_TYPE_CFG 5u
#define TMPK_FLAG_LZ 1u
#define TMR_FOOTER_SIZE 24u
#define TMR_FOOTER_MAGIC "TMRPK1\0\0"

typedef struct {
  char *path;
  uint32_t type;
  uint32_t width;
  uint32_t height;
  uint32_t aux;
  uint32_t original_size;
  uint32_t hash;
  uint32_t flags;
  uint8_t *data;
  uint32_t data_size;
} TmrPackEntry;

typedef struct {
  uint8_t *buffer;
  size_t size;
  TmrPackEntry *entries;
  uint32_t count;
} TmrPack;

int tmr_pack_load(const uint8_t *data, size_t size, TmrPack *pack, char *err, size_t errlen);
int tmr_pack_load_file(const char *path, TmrPack *pack, char *err, size_t errlen);
int tmr_pack_load_self(const char *argv0, TmrPack *pack, char *err, size_t errlen);
void tmr_pack_free(TmrPack *pack);
TmrPackEntry *tmr_pack_find(TmrPack *pack, const char *path);
TmrPackEntry *tmr_pack_find_type(TmrPack *pack, uint32_t type);

#endif
