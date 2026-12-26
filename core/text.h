/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TMR_TEXT_H
#define TMR_TEXT_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

typedef struct {
  void (*glyph)(void *ctx, double x, double y, double w, double h,
                double u0, double v0, double u1, double v1,
                double r, double g, double b, double a);
  void (*box)(void *ctx, double x, double y, double w, double h,
              double r, double g, double b, double a);
} TmrTextSink;

typedef struct TmrFont TmrFont;

TmrFont *tmr_font_load(const uint8_t *data, size_t size, char *err, size_t errlen);
void tmr_font_free(TmrFont *font);
bool tmr_parse_hex_color(const char *color, double rgba[4]);
double tmr_font_measure_line(TmrFont *font, const char *str, double size);
double tmr_font_text_width(TmrFont *font, const char *str, double size);
void tmr_font_draw(TmrFont *font, const char *str, double x, double y, double size,
                   double r, double g, double b, double a, const TmrTextSink *sink, void *ctx);
#endif
