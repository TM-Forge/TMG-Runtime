/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TMR_RUNTIME_H
#define TMR_RUNTIME_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "vm.h"
#include "pack.h"
#include "text.h"
#include "vk.h"

#define TMR_MAX_DRAW_QUADS 1024
#define TMR_MAX_KEYS 256

typedef struct TmrMixer TmrMixer;

typedef struct {
  const char *path;
  uint32_t width, height;
  const uint8_t *rgba;
} TmrImageAsset;

typedef struct TmrApp {
  TmrPack pack;
  Vm *vm;
  TmrFont *font;
  TmrImageAsset *images;
  int image_count;
  TmrVk *vk;
  TmrMixer *mixer;

  TmrQuad draw_list[TMR_MAX_DRAW_QUADS];
  int draw_count;
  int draw_warned;
  int text_warned;

  int logical_width, logical_height;
  int canvas_width, canvas_height;
  int chrome_top;      /* reserved top-bar height in logical pixels (0 = none) */
  int chrome_hover;
  int chrome_pressed;
  double pointer_raw_x, pointer_raw_y;
  int cfg_width, cfg_height;
  char title[256];
  char orientation[32];
  char app_id[256];
  char icon_path[256];
  const uint8_t *icon_rgba;
  int icon_width, icon_height;
  int quit_requested;
  int presented_frames;
  int frame_presented;

  /* Input state */
  char *keys[TMR_MAX_KEYS];
  int key_count;
  bool mouse_down[3];
  double mouse_x, mouse_y;
  bool touch_active[4];
  double touch_x[4], touch_y[4];
  bool focused;

  /* Platform hooks */
  void *platform_ctx;
  void (*platform_set_fullscreen)(void *ctx, int fullscreen);
  void (*platform_window_action)(void *ctx, const char *action);
  int (*platform_is_maximized)(void *ctx);
  double (*platform_time_ms)(void *ctx);

  double start_ms;
  /* Installer/setup state attached by the setup runtime entry point. */
  void *setup_user;
} TmrApp;

TmrApp *tmr_app_create(TmrPack *pack, char *err, size_t errlen);
int tmr_app_add_image(TmrApp *app, const char *path, const uint8_t *rgba, int width, int height);
void tmr_app_destroy(TmrApp *app);
void tmr_app_key_event(TmrApp *app, const char *name, int down);
void tmr_app_pointer_motion(TmrApp *app, double x, double y);
void tmr_app_mouse_button(TmrApp *app, int button, int down);
void tmr_app_touch_event(TmrApp *app, int slot, int down, double x, double y);
void tmr_app_focus_lost(TmrApp *app);
void tmr_app_focus_gain(TmrApp *app);
void tmr_app_release_all_input(TmrApp *app);
void tmr_app_clear_draw(TmrApp *app);
int tmr_app_resolve_texture(void *user, const char *path, const uint8_t **rgba, int *w, int *h, int *linear);
bool tmr_app_key_pressed(TmrApp *app, const char *key);
void tmr_app_fullscreen_changed(TmrApp *app, int fullscreen);
void tmr_app_set_start_time(TmrApp *app, double ms);
void tmr_app_update_canvas(TmrApp *app, int surface_w, int surface_h);
void tmr_app_prepare_chrome(TmrApp *app);

/* Mixer (core/mixer.c) */
TmrMixer *tmr_mixer_create(TmrApp *app, char *err, size_t errlen);
void tmr_mixer_destroy(TmrMixer *mixer);
void tmr_mixer_play(TmrMixer *mixer, const char *path, const char *type, int loop);
void tmr_mixer_stop(TmrMixer *mixer, const char *target);
void tmr_mixer_pause(TmrMixer *mixer);
void tmr_mixer_resume(TmrMixer *mixer);

#endif
