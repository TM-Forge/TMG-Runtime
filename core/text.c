/* SPDX-License-Identifier: GPL-3.0-or-later
 * Baked Kanit PNG atlas text layout (Thai clusters + ASCII kerning) for native.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include "text.h"

typedef struct {
  uint32_t gid;
  uint16_t ax, ay, w, h;
  int16_t left, top;
} TmrGlyph;

typedef struct {
  uint32_t key_off;
  uint16_t key_len;
  uint16_t run_count;
  uint32_t run_off;
} TmrGroup;

struct TmrFont {
  const uint8_t *data;
  size_t data_size;
  uint32_t size, line_height, baseline, atlas_w, atlas_h;
  uint32_t glyph_count, group_count;
  TmrGlyph *glyphs;
  TmrGroup *groups;
  int32_t *hash_table;
  uint32_t hash_cap;
  int warned_missing;
};

static uint32_t rd32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static int16_t rdi16(const uint8_t *p) { return (int16_t)rd16(p); }
static uint32_t fnv1a(const uint8_t *p, size_t len) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < len; i++) { h ^= p[i]; h *= 16777619u; }
  return h;
}

static void font_set_err(char *err, size_t errlen, const char *msg) {
  if (err && errlen) snprintf(err, errlen, "%s", msg);
}

TmrFont *tmr_font_load(const uint8_t *data, size_t size, char *err, size_t errlen) {
  if (!data || size < 32 || memcmp(data, "TFNT", 4) != 0) {
    font_set_err(err, errlen, "invalid baked font table");
    return NULL;
  }
  TmrFont *f = (TmrFont *)calloc(1, sizeof(TmrFont));
  if (!f) abort();
  f->data = data;
  f->data_size = size;
  f->size = rd32(data + 4);
  f->line_height = rd32(data + 8);
  f->baseline = rd32(data + 12);
  f->atlas_w = rd32(data + 16);
  f->atlas_h = rd32(data + 20);
  f->glyph_count = rd32(data + 24);
  f->group_count = rd32(data + 28);
  size_t p = 32;
  if (f->size == 0 || f->glyph_count > 65536 || f->group_count > 1000000) {
    free(f); font_set_err(err, errlen, "invalid font table dimensions"); return NULL;
  }
  if (p + (size_t)f->glyph_count * 16 > size) {
    free(f); font_set_err(err, errlen, "truncated font glyph table"); return NULL;
  }
  f->glyphs = (TmrGlyph *)calloc(f->glyph_count ? f->glyph_count : 1, sizeof(TmrGlyph));
  for (uint32_t i = 0; i < f->glyph_count; i++, p += 16) {
    const uint8_t *g = data + p;
    f->glyphs[i].gid = rd32(g);
    f->glyphs[i].ax = rd16(g + 4);
    f->glyphs[i].ay = rd16(g + 6);
    f->glyphs[i].w = rd16(g + 8);
    f->glyphs[i].h = rd16(g + 10);
    f->glyphs[i].left = rdi16(g + 12);
    f->glyphs[i].top = rdi16(g + 14);
  }
  f->groups = (TmrGroup *)calloc(f->group_count ? f->group_count : 1, sizeof(TmrGroup));
  for (uint32_t i = 0; i < f->group_count; i++) {
    if (p + 2 > size) { tmr_font_free(f); font_set_err(err, errlen, "truncated font group"); return NULL; }
    uint16_t key_len = rd16(data + p); p += 2;
    if (p + key_len + 2 > size) { tmr_font_free(f); font_set_err(err, errlen, "truncated font group key"); return NULL; }
    f->groups[i].key_off = (uint32_t)p;
    f->groups[i].key_len = key_len;
    p += key_len;
    uint16_t run_count = rd16(data + p); p += 2;
    if (p + (size_t)run_count * 28 > size) { tmr_font_free(f); font_set_err(err, errlen, "truncated font group run"); return NULL; }
    f->groups[i].run_off = (uint32_t)p;
    f->groups[i].run_count = run_count;
    p += (size_t)run_count * 28;
  }
  uint32_t cap = 16;
  while (cap < f->group_count * 2 + 1) cap <<= 1;
  f->hash_cap = cap;
  f->hash_table = (int32_t *)malloc((size_t)cap * sizeof(int32_t));
  if (!f->hash_table) abort();
  for (uint32_t i = 0; i < cap; i++) f->hash_table[i] = -1;
  for (uint32_t i = 0; i < f->group_count; i++) {
    const TmrGroup *grp = &f->groups[i];
    uint32_t h = fnv1a(data + grp->key_off, grp->key_len) & (cap - 1);
    while (f->hash_table[h] != -1) h = (h + 1) & (cap - 1);
    f->hash_table[h] = (int32_t)i;
  }
  return f;
}

void tmr_font_free(TmrFont *font) {
  if (!font) return;
  free(font->glyphs);
  free(font->groups);
  free(font->hash_table);
  free(font);
}

static int32_t font_find_group(TmrFont *font, const uint8_t *key, size_t len) {
  if (!font || font->group_count == 0) return -1;
  uint32_t h = fnv1a(key, len) & (font->hash_cap - 1);
  while (font->hash_table[h] != -1) {
    int32_t idx = font->hash_table[h];
    const TmrGroup *grp = &font->groups[idx];
    if (grp->key_len == len && memcmp(font->data + grp->key_off, key, len) == 0) return idx;
    h = (h + 1) & (font->hash_cap - 1);
  }
  return -1;
}

static const TmrGlyph *font_find_glyph(TmrFont *font, uint32_t gid) {
  uint32_t lo = 0, hi = font->glyph_count;
  while (lo < hi) {
    uint32_t mid = (lo + hi) >> 1;
    if (font->glyphs[mid].gid < gid) lo = mid + 1;
    else if (font->glyphs[mid].gid > gid) hi = mid;
    else return &font->glyphs[mid];
  }
  return NULL;
}

bool tmr_parse_hex_color(const char *color, double rgba[4]) {
  if (!color) return false;
  while (*color && isspace((unsigned char)*color)) color++;
  if (*color == '#') color++;
  size_t len = 0;
  while (isxdigit((unsigned char)color[len])) len++;
  char buf[9];
  if (len != 6 && len != 8) return false;
  for (size_t i = 0; i < len; i++) buf[i] = color[i];
  buf[len] = '\0';
  unsigned int values[4] = {0, 0, 0, 255};
  for (int i = 0; i < (len == 6 ? 3 : 4); i++) {
    char pair[3] = { buf[i * 2], buf[i * 2 + 1], 0 };
    values[i] = (unsigned int)strtoul(pair, NULL, 16);
  }
  for (int i = 0; i < 4; i++) rgba[i] = (double)values[i] / 255.0;
  return true;
}

static size_t utf8_decode_one(const uint8_t *s, size_t len, uint32_t *cp) {
  if (len == 0) { *cp = 0; return 0; }
  uint8_t c = s[0];
  if (c < 0x80) { *cp = c; return 1; }
  if ((c >> 5) == 0x6 && len >= 2) { *cp = ((uint32_t)(c & 0x1f) << 6) | (s[1] & 0x3f); return 2; }
  if ((c >> 4) == 0xe && len >= 3) { *cp = ((uint32_t)(c & 0x0f) << 12) | ((uint32_t)(s[1] & 0x3f) << 6) | (s[2] & 0x3f); return 3; }
  if ((c >> 3) == 0x1e && len >= 4) { *cp = ((uint32_t)(c & 0x07) << 18) | ((uint32_t)(s[1] & 0x3f) << 12) | ((uint32_t)(s[2] & 0x3f) << 6) | (s[3] & 0x3f); return 4; }
  *cp = c; return 1;
}

double tmr_font_measure_line(TmrFont *font, const char *str, double size) {
  if (!font) return 0;
  double scale = size / font->size;
  double width = 0;
  const uint8_t *s = (const uint8_t *)str;
  size_t total = strlen(str), pos = 0;
  while (pos < total) {
    bool found = false;
    for (int count = 3; count >= 1; count--) {
      size_t p = pos, taken = 0;
      uint32_t cp;
      for (int i = 0; i < count && p < total; i++) { p += utf8_decode_one(s + p, total - p, &cp); taken++; }
      if (taken < count) continue;
      int32_t gi = font_find_group(font, s + pos, p - pos);
      if (gi >= 0) {
        const TmrGroup *grp = &font->groups[gi];
        const uint8_t *run = font->data + grp->run_off;
        for (uint32_t j = 0; j < grp->run_count; j++, run += 28) {
          double adv;
          memcpy(&adv, run + 4, 8);
          width += adv * scale;
        }
        pos = p;
        found = true;
        break;
      }
    }
    if (!found) {
      uint32_t cp;
      size_t adv = utf8_decode_one(s + pos, total - pos, &cp);
      if (adv == 0) break;
      pos += adv;
      width += font->size * 0.6 * scale;
    }
  }
  return width;
}

double tmr_font_text_width(TmrFont *font, const char *str, double size) {
  if (!font || !str) return 0;
  const char *start = str;
  double maxw = 0;
  for (const char *p = str;; p++) {
    if (*p == '\n' || *p == '\0') {
      size_t len = (size_t)(p - start);
      char *line = (char *)malloc(len + 1);
      if (!line) abort();
      memcpy(line, start, len); line[len] = '\0';
      double w = tmr_font_measure_line(font, line, size);
      free(line);
      if (w > maxw) maxw = w;
      if (*p == '\0') break;
      start = p + 1;
    }
  }
  return maxw;
}

void tmr_font_draw(TmrFont *font, const char *str, double x, double y, double size,
                   double r, double g, double b, double a, const TmrTextSink *sink, void *ctx) {
  if (!font || !str || !sink) return;
  double scale = size / font->size;
  double baseline_y = y + font->baseline * scale;
  const uint8_t *s = (const uint8_t *)str;
  size_t total = strlen(str), pos = 0;
  double pen_x = x;
  while (pos <= total) {
    if (pos == total || s[pos] == '\n') {
      baseline_y += font->line_height * scale;
      pen_x = x;
      if (pos == total) break;
      pos++;
      continue;
    }
    bool found = false;
    for (int count = 3; count >= 1; count--) {
      size_t p = pos, taken = 0;
      uint32_t cp;
      for (int i = 0; i < count && p < total && s[p] != '\n'; i++) {
        p += utf8_decode_one(s + p, total - p, &cp);
        taken++;
      }
      if (taken < count) continue;
      int32_t gi = font_find_group(font, s + pos, p - pos);
      if (gi >= 0) {
        const TmrGroup *grp = &font->groups[gi];
        const uint8_t *run = font->data + grp->run_off;
        for (uint32_t j = 0; j < grp->run_count; j++, run += 28) {
          uint32_t gid = rd32(run);
          double adv, xoff, yoff;
          memcpy(&adv, run + 4, 8);
          memcpy(&xoff, run + 12, 8);
          memcpy(&yoff, run + 20, 8);
          const TmrGlyph *gl = font_find_glyph(font, gid);
          if (gl && gl->w > 0 && gl->h > 0 && sink->glyph) {
            double gx = pen_x + (xoff + gl->left) * scale;
            double gy = baseline_y - (yoff + gl->top) * scale;
            double gw = gl->w * scale, gh = gl->h * scale;
            double u0 = (double)gl->ax / font->atlas_w;
            double v0 = (double)gl->ay / font->atlas_h;
            double u1 = (double)(gl->ax + gl->w) / font->atlas_w;
            double v1 = (double)(gl->ay + gl->h) / font->atlas_h;
            sink->glyph(ctx, gx, gy, gw, gh, u0, v0, u1, v1, r, g, b, a);
          }
          pen_x += adv * scale;
        }
        pos = p;
        found = true;
        break;
      }
    }
    if (!found) {
      uint32_t cp;
      size_t adv = utf8_decode_one(s + pos, total - pos, &cp);
      if (adv == 0) break;
      if (!font->warned_missing) {
        font->warned_missing = 1;
        fprintf(stderr, "warning: baked Kanit font has no glyph for character U+%04X; drawing box\n", cp);
      }
      double box = font->size * 0.6 * scale;
      if (sink->box) {
        double thickness = fmax(1.0, box * 0.08);
        sink->box(ctx, pen_x, baseline_y - box, box, thickness, r, g, b, a);
        sink->box(ctx, pen_x, baseline_y - thickness, box, thickness, r, g, b, a);
        sink->box(ctx, pen_x, baseline_y - box, thickness, box, r, g, b, a);
        sink->box(ctx, pen_x + box - thickness, baseline_y - box, thickness, box, r, g, b, a);
      }
      pen_x += box;
      pos += adv;
    }
  }
}
