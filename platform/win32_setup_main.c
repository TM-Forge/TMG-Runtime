/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR Windows game/app setup runtime entry point — Win32 + Vulkan.
 * The installer UI is a TSL/TME pack rendered by TMR with a TMA-style custom
 * top bar; this entry wires the setup footer/config and Windows installer hooks.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <objbase.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "runtime.h"
#include "win32.h"
#include "setup.h"

void tmr_win32_setup_backend_init(TmrSetup *s, TmrWin32 *w);

static double perf_ms(void) {
  static LARGE_INTEGER freq;
  if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  return (double)now.QuadPart * 1000.0 / (double)freq.QuadPart;
}

static void wide_path_to_utf8(const wchar_t *in, char *out, int count) {
  if (!out || count <= 0) return;
  out[0] = 0;
  if (in) WideCharToMultiByte(CP_UTF8, 0, in, -1, out, count, NULL, NULL);
}

static void show_error(const char *title, const char *text) {
  MessageBoxA(NULL, text && *text ? text : "TMR setup error", title && *title ? title : "TMG Setup", MB_OK | MB_ICONERROR);
}

static int run_setup(void) {
  wchar_t wself[4096];
  if (GetModuleFileNameW(NULL, wself, 4096) == 0) return 2;
  char self[4096];
  wide_path_to_utf8(wself, self, sizeof(self));

  char err[512] = {0};
  TmrSetup setup;
  if (!tmr_setup_load(self, &setup, err, sizeof(err))) {
    show_error("TMG Setup", err[0] ? err : "This installer has no embedded game payload.");
    return 2;
  }

  int wargc = 0;
  LPWSTR *wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
  char **argv = (char **)calloc((size_t)(wargc > 0 ? wargc : 1) + 1, sizeof(char *));
  int argc = 0;
  if (wargv && argv) {
    argv[argc++] = strdup(self);
    for (int i = 1; i < wargc; i++) {
      int need = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, NULL, 0, NULL, NULL);
      if (need <= 0) continue;
      char *arg = (char *)malloc((size_t)need);
      if (!arg) continue;
      WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, arg, need, NULL, NULL);
      argv[argc++] = arg;
    }
  }
  if (wargv) LocalFree(wargv);
  if (argv) tmr_setup_parse_args(&setup, argc, argv);
  CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

  if (setup.silent) {
    tmr_win32_setup_backend_init(&setup, NULL);
    char run_err[512] = {0};
    int ok = tmr_setup_run_silent(&setup, run_err, sizeof(run_err));
    if (!ok && run_err[0]) show_error("TMG Setup", run_err);
    CoUninitialize();
    if (argv) { for (int i = 0; i < argc; i++) free(argv[i]); free(argv); }
    tmr_setup_free(&setup);
    return ok ? 0 : 1;
  }

  uint8_t *pack_data = NULL;
  size_t pack_size = 0;
  if (!tmr_setup_load_pack(&setup, &pack_data, &pack_size, err, sizeof(err))) {
    show_error("TMG Setup", err);
    CoUninitialize();
    if (argv) { for (int i = 0; i < argc; i++) free(argv[i]); free(argv); }
    tmr_setup_free(&setup);
    return 1;
  }
  tmr_setup_load_icon(&setup, err, sizeof(err));
  TmrPack pack;
  memset(&pack, 0, sizeof(pack));
  int loaded = tmr_pack_load(pack_data, pack_size, &pack, err, sizeof(err));
  free(pack_data);
  if (!loaded) {
    show_error("TMG Setup", err);
    CoUninitialize();
    if (argv) { for (int i = 0; i < argc; i++) free(argv[i]); free(argv); }
    tmr_setup_free(&setup);
    return 1;
  }
  TmrApp *app = tmr_app_create(&pack, err, sizeof(err));
  if (!app) {
    show_error("TMG Setup", err);
    CoUninitialize();
    if (argv) { for (int i = 0; i < argc; i++) free(argv[i]); free(argv); }
    tmr_setup_free(&setup);
    return 1;
  }
  if (setup.icon_rgba) {
    tmr_app_add_image(app, "setup-icon.png", setup.icon_rgba, (int)setup.cfg.icon_width, (int)setup.cfg.icon_height);
  }

  char window_title[512];
  snprintf(window_title, sizeof(window_title), "%s Setup", setup.cfg.title);
  TmrWin32 *wl = tmr_win32_create_ex(app->cfg_width, app->cfg_height, window_title,
                                     setup.cfg.app_id[0] ? setup.cfg.app_id : "tmg.setup",
                                     1, err, sizeof(err));
  if (!wl) {
    show_error("TMG Setup", err);
    tmr_app_destroy(app);
    CoUninitialize();
    if (argv) { for (int i = 0; i < argc; i++) free(argv[i]); free(argv); }
    tmr_setup_free(&setup);
    return 1;
  }
  tmr_win32_setup_backend_init(&setup, wl);
  tmr_win32_set_app(wl, app);
  tmr_setup_attach_engine(app, &setup);
  app->platform_ctx = wl;
  app->logical_width = tmr_win32_width(wl);
  app->logical_height = tmr_win32_height(wl);

  TmrVkSurfaceProvider provider;
  tmr_win32_surface_provider(wl, &provider);
  TmrVk *vk = tmr_vk_create(&provider, app->cfg_width, app->cfg_height, err, sizeof(err));
  if (!vk) {
    show_error("TMG Setup", err);
    tmr_win32_destroy(wl);
    tmr_app_destroy(app);
    CoUninitialize();
    if (argv) { for (int i = 0; i < argc; i++) free(argv[i]); free(argv); }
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
    show_error("TMG Setup", err);
    tmr_vk_destroy(vk);
    tmr_win32_destroy(wl);
    tmr_app_destroy(app);
    CoUninitialize();
    if (argv) { for (int i = 0; i < argc; i++) free(argv[i]); free(argv); }
    tmr_setup_free(&setup);
    return 1;
  }

  double start = perf_ms();
  app->start_ms = start;
  double last = start, accum = 0;
  int exit_code = 0;
  char run_err[512] = {0};
  while (!app->quit_requested && !tmr_win32_quit_requested(wl)) {
    if (tmr_win32_dispatch(wl, 1, run_err, sizeof(run_err)) < 0) break;
    int rw = 0, rh = 0;
    if (tmr_win32_take_resize(wl, &rw, &rh)) {
      app->logical_width = rw;
      app->logical_height = rh;
      tmr_vk_set_size(vk, rw, rh);
    }
    double now = perf_ms();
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
  tmr_win32_destroy(wl);
  tmr_app_destroy(app);
  CoUninitialize();
  if (argv) { for (int i = 0; i < argc; i++) free(argv[i]); free(argv); }
  tmr_setup_free(&setup);
  return exit_code;
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmdLine, int nShow) {
  (void)hInst; (void)hPrev; (void)lpCmdLine; (void)nShow;
  return run_setup();
}
