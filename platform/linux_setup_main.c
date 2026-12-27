/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR Linux game/app setup runtime entry point — Wayland + Vulkan.
 * The installer UI is a normal TSL/TME pack rendered by TMR; this entry only
 * wires the setup footer/config and the platform installer hooks.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include "runtime.h"
#include "wayland.h"
#include "setup.h"

void tmr_linux_setup_backend_init(TmrSetup *s, TmrWayland *wl);

static double mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

int main(int argc, char **argv) {
  char self[4096];
  ssize_t sl = readlink("/proc/self/exe", self, sizeof(self) - 1);
  if (sl > 0) self[sl] = 0;
  else if (argc > 0) snprintf(self, sizeof(self), "%s", argv[0]);
  else self[0] = 0;

  TmrSetup setup;
  char err[512] = {0};
  if (!self[0] || !tmr_setup_load(self, &setup, err, sizeof(err))) {
    fprintf(stderr, "TMR setup load error: %s\n", err[0] ? err : "no embedded setup footer");
    return 2;
  }
  tmr_setup_parse_args(&setup, argc, argv);
  if (setup.silent) {
    tmr_linux_setup_backend_init(&setup, NULL);
    char run_err[512] = {0};
    int ok = tmr_setup_run_silent(&setup, run_err, sizeof(run_err));
    if (!ok) fprintf(stderr, "TMR setup error: %s\n", run_err[0] ? run_err : "installation failed");
    tmr_setup_free(&setup);
    return ok ? 0 : 1;
  }

  uint8_t *pack_data = NULL;
  size_t pack_size = 0;
  if (!tmr_setup_load_pack(&setup, &pack_data, &pack_size, err, sizeof(err))) {
    fprintf(stderr, "TMR setup init error: %s\n", err);
    tmr_setup_free(&setup);
    return 1;
  }
  tmr_setup_load_icon(&setup, err, sizeof(err));
  TmrPack pack;
  memset(&pack, 0, sizeof(pack));
  int loaded = tmr_pack_load(pack_data, pack_size, &pack, err, sizeof(err));
  free(pack_data);
  if (!loaded) {
    fprintf(stderr, "TMR setup pack error: %s\n", err);
    tmr_setup_free(&setup);
    return 1;
  }
  TmrApp *app = tmr_app_create(&pack, err, sizeof(err));
  if (!app) {
    fprintf(stderr, "TMR setup init error: %s\n", err);
    tmr_setup_free(&setup);
    return 1;
  }
  if (setup.icon_rgba) {
    tmr_app_add_image(app, "setup-icon.png", setup.icon_rgba, (int)setup.cfg.icon_width, (int)setup.cfg.icon_height);
  }

  char window_title[512];
  snprintf(window_title, sizeof(window_title), "%s Setup", setup.cfg.title);
  TmrWayland *wl = tmr_wayland_create_ex(app->cfg_width, app->cfg_height, window_title,
                                         setup.cfg.app_id[0] ? setup.cfg.app_id : "tmg.setup",
                                         1, err, sizeof(err));
  if (!wl) {
    fprintf(stderr, "TMR setup Wayland error: %s\n", err);
    tmr_app_destroy(app);
    tmr_setup_free(&setup);
    return 1;
  }
  if (setup.icon_rgba) {
    tmr_wayland_set_icon(wl, setup.icon_rgba, (int)setup.cfg.icon_width, (int)setup.cfg.icon_height);
  }
  tmr_linux_setup_backend_init(&setup, wl);
  tmr_wayland_set_app(wl, app);
  tmr_setup_attach_engine(app, &setup);
  app->platform_ctx = wl;
  app->logical_width = tmr_wayland_width(wl);
  app->logical_height = tmr_wayland_height(wl);

  TmrVkSurfaceProvider provider;
  tmr_wayland_surface_provider(wl, &provider);
  TmrVk *vk = tmr_vk_create(&provider, app->cfg_width, app->cfg_height, err, sizeof(err));
  if (!vk) {
    fprintf(stderr, "TMR setup Vulkan error: %s\n", err);
    tmr_wayland_destroy(wl);
    tmr_app_destroy(app);
    tmr_setup_free(&setup);
    return 1;
  }
  app->vk = vk;
  if (tmr_vk_width(vk) > 0) {
    app->canvas_width = tmr_vk_width(vk);
    app->canvas_height = tmr_vk_height(vk);
    app->vm->canvas_width = app->canvas_width;
    app->vm->canvas_height = app->canvas_height;
  }
  if (!vm_start(app->vm, err, sizeof(err))) {
    fprintf(stderr, "TMR setup runtime error: %s\n", err);
    tmr_vk_destroy(vk);
    tmr_wayland_destroy(wl);
    tmr_app_destroy(app);
    tmr_setup_free(&setup);
    return 1;
  }

  double start = mono_ms();
  app->start_ms = start;
  double last = start, accum = 0.0;
  int exit_code = 0;
  char run_err[512] = {0};
  while (!app->quit_requested) {
    if (tmr_wayland_dispatch(wl, 1, run_err, sizeof(run_err)) < 0) {
      fprintf(stderr, "TMR setup Wayland error: %s\n", run_err);
      exit_code = 1;
      break;
    }
    int rw = 0, rh = 0;
    if (tmr_wayland_take_resize(wl, &rw, &rh)) {
      app->logical_width = rw;
      app->logical_height = rh;
      tmr_vk_set_size(vk, rw, rh);
    }
    double now = mono_ms();
    double elapsed = (now - last) / 1000.0;
    if (elapsed > 0.25) elapsed = 0.25;
    if (elapsed < 0) elapsed = 0;
    last = now;
    int vw = tmr_vk_width(vk), vh = tmr_vk_height(vk);
    if (vw > 0 && vh > 0) {
      app->canvas_width = vw;
      app->canvas_height = vh;
      app->vm->canvas_width = vw;
      app->vm->canvas_height = vh;
    }
    app->vm->now_ms = now - start;
    if (!vm_step(app->vm, app->vm->now_ms, run_err, sizeof(run_err))) {
      fprintf(stderr, "TMR setup runtime error: %s\n", run_err);
      exit_code = 1;
      break;
    }
    int fps = app->vm->target_fps > 0 ? app->vm->target_fps : 60;
    if (fps > 240) fps = 240;
    double step = 1.0 / (double)fps;
    accum += elapsed;
    int steps = 0;
    while (accum >= step && steps < 32) {
      tmr_app_clear_draw(app);
      if (app->vm->game_set) {
        if (tmr_value_is_function(app->vm->game_update)) {
          Value dt = tmr_number(step), result = tmr_null();
          if (!vm_call_value(app->vm, app->vm->game_update, &dt, 1, &result, run_err, sizeof(run_err))) {
            fprintf(stderr, "TMR setup runtime error: %s\n", run_err);
            exit_code = 1;
            break;
          }
        }
        if (tmr_value_is_function(app->vm->game_draw)) {
          Value result = tmr_null();
          if (!vm_call_value(app->vm, app->vm->game_draw, NULL, 0, &result, run_err, sizeof(run_err))) {
            fprintf(stderr, "TMR setup runtime error: %s\n", run_err);
            exit_code = 1;
            break;
          }
        }
      }
      accum -= step;
      steps++;
    }
    if (exit_code) break;
    if (steps > 0) {
      TmrTextureResolve resolve;
      resolve.user = app;
      resolve.resolve = tmr_app_resolve_texture;
      int rr = tmr_vk_render(vk, app->draw_list, app->draw_count, &resolve, run_err, sizeof(run_err));
      if (rr < 0) {
        fprintf(stderr, "TMR setup Vulkan error: %s\n", run_err);
        exit_code = 1;
        break;
      }
      if (rr == 1) app->presented_frames++;
    }
  }
  tmr_vk_destroy(vk);
  tmr_wayland_destroy(wl);
  tmr_app_destroy(app);
  tmr_setup_free(&setup);
  return exit_code;
}
