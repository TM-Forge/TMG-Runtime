/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR Linux runtime entry point — Wayland + Vulkan only.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "runtime.h"
#include "wayland.h"

static double mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

static void platform_fullscreen_hook(void *ctx, int fullscreen) {
  tmr_wayland_set_fullscreen((TmrWayland *)ctx, fullscreen);
}

static void platform_time_hook_placeholder(void) {}

static void profile_hook(void *ctx, uint32_t func_idx, const char *name, int enter, double time_ms) {
  (void)ctx;
  if (!enter) fprintf(stderr, "profile: %s (#%u) %.3f ms\n", name ? name : "?", func_idx, time_ms);
}

int main(int argc, char **argv) {
  const char *pack_path = NULL;
  int max_frames = 0;
  int profile = 0;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--pack") == 0 && i + 1 < argc) pack_path = argv[++i];
    else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) max_frames = atoi(argv[++i]);
    else if (strcmp(argv[i], "--profile") == 0) profile = 1;
    else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
      printf("Usage: tmr [--pack <game.tmpk>] [--frames N] [--profile]\n");
      return 0;
    } else {
      fprintf(stderr, "Unknown argument: %s\n", argv[i]);
      return 2;
    }
  }
  (void)platform_time_hook_placeholder;

  TmrPack pack;
  memset(&pack, 0, sizeof(pack));
  char err[512] = {0};
  int loaded = 0;
  if (pack_path) {
    loaded = tmr_pack_load_file(pack_path, &pack, err, sizeof(err));
  } else {
    loaded = tmr_pack_load_self(argv[0], &pack, err, sizeof(err));
  }
  if (!loaded) {
    fprintf(stderr, "TMR load error: %s\n", err);
    if (!pack_path) fprintf(stderr, "This executable has no embedded game pack. Export the game from TMG, or pass --pack <file.tmpk> for local testing.\n");
    return 1;
  }

  TmrApp *app = tmr_app_create(&pack, err, sizeof(err));
  if (!app) {
    fprintf(stderr, "TMR init error: %s\n", err);
    return 1;
  }

  if (profile) vm_set_profile_hook(app->vm, profile_hook, NULL);
  TmrWayland *wl = tmr_wayland_create(app->cfg_width, app->cfg_height, app->title,
                                      app->app_id[0] ? app->app_id : "tmg.game", err, sizeof(err));
  if (!wl) {
    fprintf(stderr, "TMR Wayland error: %s\n", err);
    tmr_app_destroy(app);
    return 1;
  }
  if (app->icon_rgba && app->icon_width > 0 && app->icon_height > 0) {
    tmr_wayland_set_icon(wl, app->icon_rgba, app->icon_width, app->icon_height);
  }
  tmr_wayland_set_app(wl, app);
  app->platform_ctx = wl;
  app->platform_set_fullscreen = platform_fullscreen_hook;
  app->logical_width = tmr_wayland_width(wl);
  app->logical_height = tmr_wayland_height(wl);

  TmrVkSurfaceProvider provider;
  tmr_wayland_surface_provider(wl, &provider);
  TmrVk *vk = tmr_vk_create(&provider, app->cfg_width, app->cfg_height, err, sizeof(err));
  if (!vk) {
    fprintf(stderr, "TMR Vulkan error: %s\n", err);
    tmr_wayland_destroy(wl);
    tmr_app_destroy(app);
    return 1;
  }
  app->vk = vk;
  if (tmr_vk_width(vk) > 0) {
    app->canvas_width = tmr_vk_width(vk);
    app->canvas_height = tmr_vk_height(vk);
    app->vm->canvas_width = app->canvas_width;
    app->vm->canvas_height = app->canvas_height;
  }

  app->mixer = tmr_mixer_create(app, err, sizeof(err));
  if (!app->vm) return 1;
  if (!vm_start(app->vm, err, sizeof(err))) {
    fprintf(stderr, "TMR runtime error: %s\n", err);
    tmr_vk_destroy(vk);
    tmr_wayland_destroy(wl);
    tmr_app_destroy(app);
    return 1;
  }

  double start = mono_ms();
  app->start_ms = start;
  double last = start;
  double accum = 0.0;
  int exit_code = 0;
  char run_err[512] = {0};
  while (!app->quit_requested && (max_frames <= 0 || app->presented_frames < max_frames)) {
    if (tmr_wayland_dispatch(wl, 1, run_err, sizeof(run_err)) < 0) {
      fprintf(stderr, "TMR Wayland error: %s\n", run_err);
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
    double vm_now = now - start;
    app->vm->now_ms = vm_now;
    if (!vm_step(app->vm, vm_now, run_err, sizeof(run_err))) {
      fprintf(stderr, "TMR runtime error: %s\n", run_err);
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
          Value dt = tmr_number(step);
          Value result = tmr_null();
          if (!vm_call_value(app->vm, app->vm->game_update, &dt, 1, &result, run_err, sizeof(run_err))) {
            fprintf(stderr, "TMR runtime error: %s\n", run_err);
            exit_code = 1;
            break;
          }
        }
        if (tmr_value_is_function(app->vm->game_draw)) {
          Value result = tmr_null();
          if (!vm_call_value(app->vm, app->vm->game_draw, NULL, 0, &result, run_err, sizeof(run_err))) {
            fprintf(stderr, "TMR runtime error: %s\n", run_err);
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
        fprintf(stderr, "TMR Vulkan error: %s\n", run_err);
        exit_code = 1;
        break;
      }
      if (rr == 1) {
        app->presented_frames++;
        app->frame_presented = 1;
      }
    }
    if (max_frames > 0 && elapsed == 0 && app->presented_frames < max_frames) {
      /* keep the loop responsive when the clock has not advanced yet */
    }
  }
  tmr_vk_destroy(vk);
  tmr_wayland_destroy(wl);
  tmr_app_destroy(app);
  return exit_code;
}
