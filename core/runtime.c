/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR runtime glue: assets, text, draw list, input state and engine callbacks.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <time.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include "runtime.h"

static double now_ms_default(void) {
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

static const struct { const char *upper; const char *target; } KEY_ALIASES[] = {
  {"SPACE", " "}, {"ENTER", "enter"}, {"ESC", "escape"}, {"CTRL", "control"},
  {"SHIFT", "shift"}, {"ALT", "alt"}, {"META", "meta"}, {"FN", "fn"},
  {"CAPSLOCK", "capslock"}, {"NUMLOCK", "numlock"}, {"SCROLLLOCK", "scrolllock"},
  {"TAB", "tab"}, {"UP", "arrowup"}, {"DOWN", "arrowdown"}, {"LEFT", "arrowleft"},
  {"RIGHT", "arrowright"}, {"HOME", "home"}, {"END", "end"}, {"PAGEUP", "pageup"},
  {"PAGEDOWN", "pagedown"}, {"BACKSPACE", "backspace"}, {"DELETE", "delete"},
  {"INSERT", "insert"}, {"CLEAR", "clear"}, {"PAUSE", "pause"}, {"PRINTSCREEN", "printscreen"},
  {"NUMPAD0", "numpad0"}, {"NUMPAD1", "numpad1"}, {"NUMPAD2", "numpad2"},
  {"NUMPAD3", "numpad3"}, {"NUMPAD4", "numpad4"}, {"NUMPAD5", "numpad5"},
  {"NUMPAD6", "numpad6"}, {"NUMPAD7", "numpad7"}, {"NUMPAD8", "numpad8"},
  {"NUMPAD9", "numpad9"}, {"NUMPADADD", "numpadadd"}, {"NUMPADSUB", "numpadsubtract"},
  {"NUPMUL", "numpadmultiply"}, {"NUMPADMUL", "numpadmultiply"},
  {"NUMPADDIV", "numpaddivide"}, {"NUMPADDEC", "numpaddecimal"},
  {"NUMPADENTER", "numpadenter"}, {"NUMPADEQUAL", "numpadequal"},
  {"NUMPADCOMMA", "numpadcomma"}, {"NUMPADPARENLEFT", "numpadparenleft"},
  {"NUMPADPARENRIGHT", "numpadparenright"},
  {NULL, NULL}
};

static void normalize_key(const char *in, char *out, size_t outlen) {
  if (!in) { out[0] = '\0'; return; }
  if (in[0] == '\0' || (in[0] == ' ' && in[1] == '\0')) { snprintf(out, outlen, " "); return; }
  while (*in && isspace((unsigned char)*in)) in++;
  size_t len = strlen(in);
  while (len > 0 && isspace((unsigned char)in[len - 1])) len--;
  if (len == 1 && isalnum((unsigned char)in[0])) {
    snprintf(out, outlen, "%c", tolower((unsigned char)in[0]));
    return;
  }
  char upper[128];
  if (len >= sizeof(upper)) len = sizeof(upper) - 1;
  for (size_t i = 0; i < len; i++) upper[i] = (char)toupper((unsigned char)in[i]);
  upper[len] = '\0';
  for (int i = 0; KEY_ALIASES[i].upper; i++) {
    if (strcmp(upper, KEY_ALIASES[i].upper) == 0) {
      snprintf(out, outlen, "%s", KEY_ALIASES[i].target);
      return;
    }
  }
  snprintf(out, outlen, "%s", in);
  for (char *p = out; *p; p++) *p = (char)tolower((unsigned char)*p);
}

static void config_load(TmrApp *app) {
  TmrPackEntry *cfg = tmr_pack_find_type(&app->pack, TMPK_TYPE_CFG);
  app->cfg_width = 1280;
  app->cfg_height = 720;
  snprintf(app->title, sizeof(app->title), "TMR Game");
  snprintf(app->orientation, sizeof(app->orientation), "landscape");
  app->icon_path[0] = '\0';
  if (!cfg) return;
  char *text = (char *)malloc(cfg->data_size + 1);
  if (!text) abort();
  memcpy(text, cfg->data, cfg->data_size);
  text[cfg->data_size] = '\0';
  char *line = text;
  while (line && *line) {
    char *nl = strchr(line, '\n');
    if (nl) *nl = '\0';
    char *eq = strchr(line, '=');
    if (eq) {
      *eq = '\0';
      const char *k = line, *v = eq + 1;
      if (strcmp(k, "title") == 0) snprintf(app->title, sizeof(app->title), "%s", v);
      else if (strcmp(k, "width") == 0) app->cfg_width = atoi(v);
      else if (strcmp(k, "height") == 0) app->cfg_height = atoi(v);
      else if (strcmp(k, "orientation") == 0) snprintf(app->orientation, sizeof(app->orientation), "%s", v);
      else if (strcmp(k, "appId") == 0) snprintf(app->app_id, sizeof(app->app_id), "%s", v);
      else if (strcmp(k, "icon") == 0) snprintf(app->icon_path, sizeof(app->icon_path), "%s", v);
    }
    line = nl ? nl + 1 : NULL;
  }
  free(text);
  if (app->cfg_width <= 0) app->cfg_width = 1280;
  if (app->cfg_height <= 0) app->cfg_height = 720;
}

/* --------------------------- engine callbacks ---------------------------- */

static void app_add_quad(TmrApp *app, const TmrQuad *q) {
  if (app->draw_count >= TMR_MAX_DRAW_QUADS) {
    if (!app->draw_warned) {
      app->draw_warned = 1;
      fprintf(stderr, "warning: draw call limit (%d) reached; extra draws are skipped\n", TMR_MAX_DRAW_QUADS);
    }
    return;
  }
  app->draw_list[app->draw_count++] = *q;
}

static void cb_rect(void *ctx, double x, double y, double w, double h, const char *color,
                    double rotation, double scale, double alpha) {
  TmrApp *app = (TmrApp *)ctx;
  double rgba[4] = {1, 1, 1, 1};
  if (!tmr_parse_hex_color(color, rgba)) {
    fprintf(stderr, "runtime error: _parseColor: invalid color format \"%s\" (expected \"#rrggbb\" or \"#rrggbbaa\")\n", color ? color : "");
    return;
  }
  double a = alpha < 0 ? rgba[3] : alpha;
  TmrQuad q;
  memset(&q, 0, sizeof(q));
  q.texture = NULL;
  // The quad shader scales around topLeft (matching image()); rect() keeps
  // its historical center-anchored scaling/rotation, so offset its top-left.
  q.x = x + w * (1.0 - scale) * 0.5;
  q.y = y + h * (1.0 - scale) * 0.5;
  q.w = w; q.h = h;
  q.u0 = 0; q.v0 = 0; q.u1 = 1; q.v1 = 1;
  q.rotation = rotation; q.scale = scale; q.alpha = 1;
  q.r = rgba[0]; q.g = rgba[1]; q.b = rgba[2]; q.a = a;
  app_add_quad(app, &q);
}

static TmrImageAsset *find_image_asset(TmrApp *app, const char *path) {
  for (int i = 0; i < app->image_count; i++) {
    if (strcmp(app->images[i].path, path) == 0) return &app->images[i];
  }
  return NULL;
}

static void cb_image(void *ctx, const char *path, double x, double y, double rotation,
                     double scale, double alpha, double crop_x, double crop_y,
                     double crop_end_x, double crop_end_y) {
  TmrApp *app = (TmrApp *)ctx;
  TmrImageAsset *img = find_image_asset(app, path);
  if (!img || img->width == 0 || img->height == 0) return;
  double tex_w = (double)img->width, tex_h = (double)img->height;
  double start_x = crop_x < 0 ? 0 : (crop_x > tex_w ? tex_w : crop_x);
  double start_y = crop_y < 0 ? 0 : (crop_y > tex_h ? tex_h : crop_y);
  double end_x = crop_end_x > 0 ? crop_end_x : tex_w;
  double end_y = crop_end_y > 0 ? crop_end_y : tex_h;
  if (end_x > tex_w) end_x = tex_w;
  if (end_y > tex_h) end_y = tex_h;
  if (end_x < start_x) end_x = start_x;
  if (end_y < start_y) end_y = start_y;
  double frame_w = end_x - start_x, frame_h = end_y - start_y;
  if (frame_w <= 0 || frame_h <= 0) return;
  double u0 = start_x / tex_w, v0 = start_y / tex_h;
  double u1 = end_x / tex_w, v1 = end_y / tex_h;
  TmrQuad q;
  memset(&q, 0, sizeof(q));
  q.texture = img->path;
  q.x = x; q.y = y; q.w = frame_w; q.h = frame_h;
  q.u0 = u0; q.v0 = v0; q.u1 = u1; q.v1 = v1;
  q.rotation = rotation; q.scale = scale; q.alpha = 1;
  q.r = 1; q.g = 1; q.b = 1; q.a = alpha;
  app_add_quad(app, &q);
}

static void cb_get_canvas_size(void *ctx, double *w, double *h) {
  TmrApp *app = (TmrApp *)ctx;
  *w = app->canvas_width > 0 ? app->canvas_width : app->cfg_width;
  *h = app->canvas_height > 0 ? app->canvas_height : app->cfg_height;
}

static bool cb_key(void *ctx, const char *name) {
  return tmr_app_key_pressed((TmrApp *)ctx, name);
}

static void text_glyph_cb(void *ctx, double x, double y, double w, double h,
                          double u0, double v0, double u1, double v1,
                          double r, double g, double b, double a) {
  TmrApp *app = (TmrApp *)ctx;
  TmrQuad q;
  memset(&q, 0, sizeof(q));
  q.texture = "_font/kanit.png";
  q.x = x; q.y = y; q.w = w; q.h = h;
  q.u0 = u0; q.v0 = v0; q.u1 = u1; q.v1 = v1;
  q.rotation = 0; q.scale = 1; q.alpha = 1;
  q.r = r; q.g = g; q.b = b; q.a = a;
  app_add_quad(app, &q);
}

static void text_box_cb(void *ctx, double x, double y, double w, double h,
                        double r, double g, double b, double a) {
  TmrApp *app = (TmrApp *)ctx;
  TmrQuad q;
  memset(&q, 0, sizeof(q));
  q.texture = NULL;
  q.x = x; q.y = y; q.w = w; q.h = h;
  q.u0 = 0; q.v0 = 0; q.u1 = 1; q.v1 = 1;
  q.rotation = 0; q.scale = 1; q.alpha = 1;
  q.r = r; q.g = g; q.b = b; q.a = a;
  app_add_quad(app, &q);
}

static void cb_text(void *ctx, const char *str, double x, double y, double size, const char *color) {
  TmrApp *app = (TmrApp *)ctx;
  if (!app->font) {
    if (!app->text_warned) {
      app->text_warned = 1;
      fprintf(stderr, "warning: baked font data is missing; text() is not drawn\n");
    }
    return;
  }
  double rgba[4] = {1, 1, 1, 1};
  if (!tmr_parse_hex_color(color ? color : "#ffffff", rgba)) return;
  TmrTextSink sink;
  sink.glyph = text_glyph_cb;
  sink.box = text_box_cb;
  tmr_font_draw(app->font, str, x, y, size, rgba[0], rgba[1], rgba[2], rgba[3], &sink, app);
}

static double cb_text_width(void *ctx, const char *str, double size) {
  TmrApp *app = (TmrApp *)ctx;
  if (!app->font) return 0;
  return tmr_font_text_width(app->font, str, size);
}

static void cb_fps(void *ctx, double value) {
  (void)ctx; (void)value;
}

static void cb_request_fullscreen(void *ctx) {
  TmrApp *app = (TmrApp *)ctx;
  if (app->platform_set_fullscreen) app->platform_set_fullscreen(app->platform_ctx, 1);
}

static void cb_exit_fullscreen(void *ctx) {
  TmrApp *app = (TmrApp *)ctx;
  if (app->platform_set_fullscreen) app->platform_set_fullscreen(app->platform_ctx, 0);
}

static bool cb_has_tab_switched(void *ctx, bool reset) {
  TmrApp *app = (TmrApp *)ctx;
  bool value = app->vm->has_tab_switched;
  if (reset) app->vm->has_tab_switched = false;
  return value;
}

static void cb_audio_play(void *ctx, const char *path, const char *type, bool loop) {
  TmrApp *app = (TmrApp *)ctx;
  if (app->mixer) tmr_mixer_play(app->mixer, path, type, loop);
}

static void cb_audio_stop(void *ctx, const char *target) {
  TmrApp *app = (TmrApp *)ctx;
  if (app->mixer) tmr_mixer_stop(app->mixer, target);
}

static void cb_audio_pause(void *ctx) {
  TmrApp *app = (TmrApp *)ctx;
  if (app->mixer) tmr_mixer_pause(app->mixer);
}

static void cb_audio_resume(void *ctx) {
  TmrApp *app = (TmrApp *)ctx;
  if (app->mixer) tmr_mixer_resume(app->mixer);
}

static bool cb_mouse_down(void *ctx, int button) {
  TmrApp *app = (TmrApp *)ctx;
  if (button < 0 || button > 2) return false;
  return app->mouse_down[button];
}

static bool cb_touch_down(void *ctx, int id) {
  TmrApp *app = (TmrApp *)ctx;
  if (id < 0 || id > 3) return false;
  return app->touch_active[id];
}

static double cb_touch_x(void *ctx, int id, bool *valid) {
  TmrApp *app = (TmrApp *)ctx;
  if (id < 0 || id > 3 || !app->touch_active[id]) { *valid = false; return 0; }
  *valid = true;
  return app->touch_x[id];
}

static double cb_touch_y(void *ctx, int id, bool *valid) {
  TmrApp *app = (TmrApp *)ctx;
  if (id < 0 || id > 3 || !app->touch_active[id]) { *valid = false; return 0; }
  *valid = true;
  return app->touch_y[id];
}

static bool cb_preload(void *ctx, const char *path) {
  TmrApp *app = (TmrApp *)ctx;
  TmrPackEntry *e = tmr_pack_find(&app->pack, path);
  return e != NULL;
}

static void cb_unload(void *ctx, const char *path) {
  (void)ctx; (void)path;
}

static void setup_engine(TmrApp *app) {
  TmrEngineOps *ops = &app->vm->engine;
  memset(ops, 0, sizeof(*ops));
  ops->ctx = app;
  ops->rect = cb_rect;
  ops->image = cb_image;
  ops->get_canvas_size = cb_get_canvas_size;
  ops->key = cb_key;
  ops->text = cb_text;
  ops->text_width = cb_text_width;
  ops->fps = cb_fps;
  ops->request_fullscreen = cb_request_fullscreen;
  ops->exit_fullscreen = cb_exit_fullscreen;
  ops->has_tab_switched = cb_has_tab_switched;
  ops->audio_play = cb_audio_play;
  ops->audio_stop = cb_audio_stop;
  ops->audio_pause = cb_audio_pause;
  ops->audio_resume = cb_audio_resume;
  ops->mouse_down = cb_mouse_down;
  ops->touch_down = cb_touch_down;
  ops->touch_x = cb_touch_x;
  ops->touch_y = cb_touch_y;
  ops->preload = cb_preload;
  ops->unload = cb_unload;
  app->vm->has_engine = true;
}

TmrApp *tmr_app_create(TmrPack *pack, char *err, size_t errlen) {
  TmrApp *app = (TmrApp *)calloc(1, sizeof(TmrApp));
  if (!app) abort();
  app->pack = *pack;
  memset(pack, 0, sizeof(*pack));
  app->focused = true;
  app->chrome_hover = -1;
  app->chrome_pressed = -1;
  config_load(app);
  app->logical_width = app->cfg_width;
  app->logical_height = app->cfg_height;
  app->canvas_width = app->cfg_width;
  app->canvas_height = app->cfg_height;

  TmrPackEntry *tslb = tmr_pack_find_type(&app->pack, TMPK_TYPE_TSLB);
  if (!tslb) {
    snprintf(err, errlen, "pack is missing game.tslb");
    free(app); return NULL;
  }
  app->vm = vm_create();
  if (!vm_load_tslb(app->vm, tslb->data, tslb->data_size, err, errlen)) {
    tmr_app_destroy(app); return NULL;
  }
  app->vm->canvas_width = app->canvas_width;
  app->vm->canvas_height = app->canvas_height;
  app->vm->mouse_x = 0;
  app->vm->mouse_y = 0;
  setup_engine(app);

  /* PNG entries become runtime image assets. */
  int png_count = 0;
  for (uint32_t i = 0; i < app->pack.count; i++) if (app->pack.entries[i].type == TMPK_TYPE_PNG) png_count++;
  app->images = (TmrImageAsset *)calloc(png_count ? png_count : 1, sizeof(TmrImageAsset));
  for (uint32_t i = 0; i < app->pack.count; i++) {
    TmrPackEntry *e = &app->pack.entries[i];
    if (e->type == TMPK_TYPE_PNG) {
      app->images[app->image_count].path = e->path;
      app->images[app->image_count].width = e->width;
      app->images[app->image_count].height = e->height;
      app->images[app->image_count].rgba = e->data;
      app->image_count++;
    }
  }
  if (app->icon_path[0]) {
    TmrImageAsset *icon = find_image_asset(app, app->icon_path);
    if (icon) {
      app->icon_rgba = icon->rgba;
      app->icon_width = (int)icon->width;
      app->icon_height = (int)icon->height;
    } else {
      fprintf(stderr, "warning: icon image not found in pack: %s\n", app->icon_path);
    }
  }
  TmrPackEntry *font_entry = tmr_pack_find_type(&app->pack, TMPK_TYPE_FONT);
  if (font_entry) {
    app->font = tmr_font_load(font_entry->data, font_entry->data_size, err, errlen);
    if (!app->font) {
      fprintf(stderr, "warning: %s\n", err);
    }
  } else {
    fprintf(stderr, "warning: pack is missing baked font data\n");
  }
  app->start_ms = now_ms_default();
  return app;
}

int tmr_app_add_image(TmrApp *app, const char *path, const uint8_t *rgba, int width, int height) {
  if (!app || !path || !rgba || width <= 0 || height <= 0) return 0;
  TmrImageAsset *images = (TmrImageAsset *)realloc(app->images, (size_t)(app->image_count + 1) * sizeof(TmrImageAsset));
  if (!images) return 0;
  app->images = images;
  app->images[app->image_count].path = path;
  app->images[app->image_count].width = (uint32_t)width;
  app->images[app->image_count].height = (uint32_t)height;
  app->images[app->image_count].rgba = rgba;
  app->image_count++;
  return 1;
}

void tmr_app_destroy(TmrApp *app) {
  if (!app) return;
  if (app->mixer) tmr_mixer_destroy(app->mixer);
  if (app->vm) vm_destroy(app->vm);
  if (app->font) tmr_font_free(app->font);
  free(app->images);
  for (int i = 0; i < app->key_count; i++) free(app->keys[i]);
  tmr_pack_free(&app->pack);
  free(app);
}

void tmr_app_set_start_time(TmrApp *app, double ms) { app->start_ms = ms; }

int tmr_app_resolve_texture(void *user, const char *path, const uint8_t **rgba, int *w, int *h, int *linear) {
  TmrApp *app = (TmrApp *)user;
  TmrImageAsset *img = find_image_asset(app, path);
  if (!img) return 0;
  *rgba = img->rgba;
  *w = (int)img->width;
  *h = (int)img->height;
  *linear = strcmp(path, "_font/kanit.png") == 0 ? 1 : 0;
  return 1;
}

bool tmr_app_key_pressed(TmrApp *app, const char *key) {
  if (!key) return false;
  char target[128];
  normalize_key(key, target, sizeof(target));
  for (int i = 0; i < app->key_count; i++) {
    if (strcmp(app->keys[i], target) == 0) return true;
  }
  return false;
}

void tmr_app_key_event(TmrApp *app, const char *name, int down) {
  if (!name || !*name) return;
  char normalized[128];
  normalize_key(name, normalized, sizeof(normalized));
  if (!down) {
    for (int i = 0; i < app->key_count; i++) {
      if (strcmp(app->keys[i], normalized) == 0) {
        free(app->keys[i]);
        app->keys[i] = app->keys[--app->key_count];
        return;
      }
    }
    return;
  }
  if (tmr_app_key_pressed(app, normalized)) return;
  if (app->key_count >= TMR_MAX_KEYS) return;
  app->keys[app->key_count++] = strdup(normalized);
}

static double scale_x(TmrApp *app) {
  return app->logical_width > 0 ? (double)app->canvas_width / app->logical_width : 1.0;
}
static double scale_y(TmrApp *app) {
  int game_h = app->logical_height - app->chrome_top;
  return game_h > 0 ? (double)app->canvas_height / game_h : 1.0;
}

void tmr_app_update_canvas(TmrApp *app, int surface_w, int surface_h) {
  if (!app) return;
  int bar = 0;
  if (app->chrome_top > 0) {
    double sx = app->logical_width > 0 ? (double)surface_w / app->logical_width : 1.0;
    bar = (int)(app->chrome_top * sx + 0.5);
    if (bar < 0) bar = 0;
  }
  app->canvas_width = surface_w;
  app->canvas_height = surface_h > bar ? surface_h - bar : 0;
  if (app->vm) {
    app->vm->canvas_width = app->canvas_width;
    app->vm->canvas_height = app->canvas_height;
  }
}

static int chrome_button_at(TmrApp *app, double x, double y) {
  if (!app || app->chrome_top <= 0) return -1;
  if (y < 0 || y >= app->chrome_top) return -1;
  double W = app->logical_width > 0 ? app->logical_width : app->canvas_width;
  double left = (W - 102.0) / 2.0;
  if (x < left || x >= left + 102.0) return -1;
  int idx = (int)((x - left) / 34.0);
  if (idx < 0) idx = 0;
  if (idx > 2) idx = 2;
  return idx;
}

void tmr_app_pointer_motion(TmrApp *app, double x, double y) {
  app->pointer_raw_x = x;
  app->pointer_raw_y = y;
  if (app->chrome_top > 0) app->chrome_hover = chrome_button_at(app, x, y);
  double gy = y - app->chrome_top;
  if (gy < 0) gy = 0;
  app->mouse_x = x * scale_x(app);
  app->mouse_y = gy * scale_y(app);
  if (app->vm) {
    app->vm->mouse_x = app->mouse_x;
    app->vm->mouse_y = app->mouse_y;
  }
}

void tmr_app_mouse_button(TmrApp *app, int button, int down) {
  if (app->chrome_top > 0 && button == 0) {
    int hit = chrome_button_at(app, app->pointer_raw_x, app->pointer_raw_y);
    if (down) {
      if (hit >= 0) {
        app->chrome_pressed = hit;
        return;
      }
      if (app->pointer_raw_y >= 0 && app->pointer_raw_y < app->chrome_top) return;
    } else {
      if (app->chrome_pressed >= 0) {
        int pressed = app->chrome_pressed;
        app->chrome_pressed = -1;
        if (pressed == hit && app->platform_window_action) {
          const char *action = pressed == 0 ? "minimize" : (pressed == 1 ? "toggleMaximize" : "close");
          app->platform_window_action(app->platform_ctx, action);
        }
        return;
      }
      if (app->pointer_raw_y >= 0 && app->pointer_raw_y < app->chrome_top) return;
    }
  }
  if (button >= 0 && button < 3) app->mouse_down[button] = down != 0;
}

void tmr_app_touch_event(TmrApp *app, int slot, int down, double x, double y) {
  if (slot < 0 || slot >= 4) return;
  if (down) {
    app->touch_active[slot] = true;
    app->touch_x[slot] = x * scale_x(app);
    app->touch_y[slot] = y * scale_y(app);
  } else {
    app->touch_active[slot] = false;
    app->touch_x[slot] = 0;
    app->touch_y[slot] = 0;
  }
}

void tmr_app_release_all_input(TmrApp *app) {
  for (int i = 0; i < app->key_count; i++) free(app->keys[i]);
  app->key_count = 0;
  for (int i = 0; i < 3; i++) app->mouse_down[i] = false;
  app->chrome_pressed = -1;
  for (int i = 0; i < 4; i++) { app->touch_active[i] = false; app->touch_x[i] = 0; app->touch_y[i] = 0; }
}

void tmr_app_focus_lost(TmrApp *app) {
  app->focused = false;
  app->vm->has_tab_switched = true;
  tmr_app_release_all_input(app);
  if (app->mixer) tmr_mixer_pause(app->mixer);
}

void tmr_app_focus_gain(TmrApp *app) {
  app->focused = true;
  tmr_app_release_all_input(app);
  if (app->mixer) tmr_mixer_resume(app->mixer);
}

void tmr_app_clear_draw(TmrApp *app) {
  app->draw_count = 0;
}

static void chrome_quad(TmrApp *app, double x, double y, double w, double h,
                        double r, double g, double b, double a,
                        double rotation, double scale) {
  if (app->draw_count >= TMR_MAX_DRAW_QUADS) return;
  TmrQuad q;
  memset(&q, 0, sizeof(q));
  q.texture = NULL;
  q.x = x; q.y = y; q.w = w; q.h = h;
  q.u0 = 0; q.v0 = 0; q.u1 = 1; q.v1 = 1;
  q.rotation = rotation; q.scale = scale; q.alpha = 1;
  q.r = r; q.g = g; q.b = b; q.a = a;
  app->draw_list[app->draw_count++] = q;
}

void tmr_app_prepare_chrome(TmrApp *app) {
  if (!app || app->chrome_top <= 0) return;
  double W = app->canvas_width;
  double sx = app->logical_width > 0 ? (double)app->canvas_width / app->logical_width : 1.0;
  if (sx <= 0) sx = 1.0;
  double bar_h = app->chrome_top * sx;
  if (bar_h <= 0) return;
  int existing = app->draw_count;
  for (int i = 0; i < existing; i++) app->draw_list[i].y += bar_h;

  const double bg[3] = {0x20 / 255.0, 0x21 / 255.0, 0x24 / 255.0};
  const double fg[3] = {0xe8 / 255.0, 0xea / 255.0, 0xed / 255.0};
  const double hover[3] = {0x3b / 255.0, 0x3c / 255.0, 0x3f / 255.0};
  const double pressed[3] = {0x68 / 255.0, 0x69 / 255.0, 0x6c / 255.0};
  chrome_quad(app, 0, 0, W, bar_h, bg[0], bg[1], bg[2], 1.0, 0, 1);

  double bw = 34.0 * sx;
  double left = (W - 3.0 * bw) / 2.0;
  if (left < 0) left = 0;
  for (int i = 0; i < 3; i++) {
    double bx = left + i * bw;
    const double *fill = bg;
    if (app->chrome_pressed == i) fill = pressed;
    else if (app->chrome_hover == i) fill = hover;
    if (fill != bg) chrome_quad(app, bx, 0, bw, bar_h, fill[0], fill[1], fill[2], 1.0, 0, 1);
    double cx = bx + bw * 0.5;
    double cy = bar_h * 0.5;
    double t = 2.0 * sx;
    if (i == 0) {
      chrome_quad(app, cx - 5.0 * sx, cy - t * 0.5, 10.0 * sx, t, fg[0], fg[1], fg[2], 1.0, 0, 1);
    } else if (i == 1) {
      int maxed = app->platform_is_maximized ? app->platform_is_maximized(app->platform_ctx) : 0;
      double gs = 10.0 * sx;
      double gx = cx - gs * 0.5, gy = cy - gs * 0.5;
      if (maxed) {
        double off = 3.0 * sx;
        double bxs = gx + off, bys = gy - off;
        /* back square (top/right edges) */
        chrome_quad(app, bxs, bys, gs, t, fg[0], fg[1], fg[2], 1.0, 0, 1);
        chrome_quad(app, bxs + gs - t, bys, t, off * 2 + t, fg[0], fg[1], fg[2], 1.0, 0, 1);
        /* front square */
        chrome_quad(app, gx, gy, gs, t, fg[0], fg[1], fg[2], 1.0, 0, 1);
        chrome_quad(app, gx, gy + gs - t, gs, t, fg[0], fg[1], fg[2], 1.0, 0, 1);
        chrome_quad(app, gx, gy + t, t, gs - 2 * t, fg[0], fg[1], fg[2], 1.0, 0, 1);
        chrome_quad(app, gx + gs - t, gy + t, t, gs - 2 * t, fg[0], fg[1], fg[2], 1.0, 0, 1);
      } else {
        chrome_quad(app, gx, gy, gs, t, fg[0], fg[1], fg[2], 1.0, 0, 1);
        chrome_quad(app, gx, gy + gs - t, gs, t, fg[0], fg[1], fg[2], 1.0, 0, 1);
        chrome_quad(app, gx, gy + t, t, gs - 2 * t, fg[0], fg[1], fg[2], 1.0, 0, 1);
        chrome_quad(app, gx + gs - t, gy + t, t, gs - 2 * t, fg[0], fg[1], fg[2], 1.0, 0, 1);
      }
    } else {
      double len = 14.1421356 * sx;
      chrome_quad(app, cx - len * 0.5, cy - t * 0.5, len, t, fg[0], fg[1], fg[2], 1.0, 45, 1);
      chrome_quad(app, cx - len * 0.5, cy - t * 0.5, len, t, fg[0], fg[1], fg[2], 1.0, -45, 1);
    }
  }

  /* Maximize/restore glyph is driven by the platform maximized state. */
  (void)0;
}

void tmr_app_fullscreen_changed(TmrApp *app, int fullscreen) {
  (void)fullscreen;
  if (app->vm && tmr_value_is_function(app->vm->fullscreen_callback)) {
    char err[256];
    Value result = tmr_null();
    vm_call_value(app->vm, app->vm->fullscreen_callback, NULL, 0, &result, err, sizeof(err));
  }
}
