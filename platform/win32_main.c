/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR Windows runtime entry point — Win32 + Vulkan.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "runtime.h"
#include "win32.h"

static double perf_ms(void) {
  static LARGE_INTEGER freq;
  if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  return (double)now.QuadPart * 1000.0 / (double)freq.QuadPart;
}

static void platform_fullscreen_hook(void *ctx, int fullscreen) {
  tmr_win32_set_fullscreen((TmrWin32 *)ctx, fullscreen);
}


static int platform_is_maximized_hook(void *ctx) { return tmr_win32_is_maximized((TmrWin32 *)ctx); }

static void platform_window_action_hook(void *ctx, const char *action) {
  tmr_win32_window_action((TmrWin32 *)ctx, action);
}

static int launch_uninstaller(const char *argv0) {
  (void)argv0;
  wchar_t wself[4096];
  if (GetModuleFileNameW(NULL, wself, 4096) == 0) return 1;
  size_t len = wcslen(wself);
  if (len > 4 && _wcsicmp(wself + len - 4, L".exe") == 0) { wself[len - 4] = 0; len -= 4; }
  wchar_t setup[4200], cmdline[4600];
  _snwprintf(setup, 4200, L"%ls-setup.exe", wself);
  setup[4199] = 0;
  if (GetFileAttributesW(setup) == INVALID_FILE_ATTRIBUTES) {
    MessageBoxA(NULL, "Game uninstaller was not found next to the game executable.", "Uninstall", MB_OK | MB_ICONERROR);
    return 1;
  }
  _snwprintf(cmdline, 4600, L"\"%ls\" -uninstall", setup);
  cmdline[4599] = 0;
  STARTUPINFOW si;
  memset(&si, 0, sizeof(si));
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi;
  memset(&pi, 0, sizeof(pi));
  if (!CreateProcessW(setup, cmdline, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
    MessageBoxA(NULL, "Could not start the game uninstaller.", "Uninstall", MB_OK | MB_ICONERROR);
    return 1;
  }
  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 0;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return (int)code;
}


static void fatal_message(int show_error, const char *title, const char *text) {
  if (show_error) MessageBoxA(NULL, text ? text : "TMR error", title ? title : "TMR Game", MB_OK | MB_ICONERROR);
}

static void profile_hook(void *ctx, uint32_t func_idx, const char *name, int enter, double time_ms) {
  (void)ctx;
  if (!enter) fprintf(stderr, "profile: %s (#%u) %.3f ms\n", name ? name : "?", func_idx, time_ms);
}

static int run_app(int argc, char **argv, int show_error) {
  (void)show_error;
  const char *pack_path = NULL;
  int max_frames = 0;
  int profile = 0;
  int automated = 0;
  int uninstall_requested = 0;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--pack") == 0 && i + 1 < argc) pack_path = argv[++i];
    else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) { max_frames = atoi(argv[++i]); automated = 1; }
    else if (strcmp(argv[i], "--profile") == 0) { profile = 1; automated = 1; }
    else if (strcmp(argv[i], "-uninstall") == 0 || strcmp(argv[i], "--uninstall") == 0) uninstall_requested = 1;
    else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
      printf("Usage: tmr [--pack <game.tmpk>] [--frames N] [--profile]\n");
      return 0;
    } else {
      fprintf(stderr, "Unknown argument: %s\n", argv[i]);
      return 2;
    }
  }
  if (automated) show_error = 0;
  if (uninstall_requested) return launch_uninstaller(argc > 0 ? argv[0] : NULL);
  TmrPack pack;
  memset(&pack, 0, sizeof(pack));
  char err[512] = {0};
  int loaded;
  if (pack_path) loaded = tmr_pack_load_file(pack_path, &pack, err, sizeof(err));
  else loaded = tmr_pack_load_self(argv[0], &pack, err, sizeof(err));
  if (!loaded) {
    fprintf(stderr, "TMR load error: %s\n", err);
    fatal_message(show_error, "TMR Game", err);
    return 1;
  }
  TmrApp *app = tmr_app_create(&pack, err, sizeof(err));
  if (!app) { fprintf(stderr, "TMR init error: %s\n", err); fatal_message(show_error, "TMR Game", err); return 1; }
  if (profile) vm_set_profile_hook(app->vm, profile_hook, NULL);
  TmrWin32 *wl = tmr_win32_create_ex(app->cfg_width, app->cfg_height + 28, app->title,
                                     app->app_id[0] ? app->app_id : "tmg.game", 1, err, sizeof(err));
  if (!wl) { fprintf(stderr, "TMR Win32 error: %s\n", err); fatal_message(show_error, "TMR Game", err); tmr_app_destroy(app); return 1; }
  tmr_win32_set_app(wl, app);
  app->platform_ctx = wl;
  app->platform_set_fullscreen = platform_fullscreen_hook;
  app->platform_window_action = platform_window_action_hook;
  app->platform_is_maximized = platform_is_maximized_hook;
  app->chrome_top = 28;
  app->logical_width = tmr_win32_width(wl);
  app->logical_height = tmr_win32_height(wl);

  TmrVkSurfaceProvider provider;
  tmr_win32_surface_provider(wl, &provider);
  TmrVk *vk = tmr_vk_create(&provider, app->cfg_width, app->cfg_height, err, sizeof(err));
  if (!vk) { fprintf(stderr, "TMR Vulkan error: %s\n", err); fatal_message(show_error, "TMR Game", err); tmr_win32_destroy(wl); tmr_app_destroy(app); return 1; }
  app->vk = vk;
  if (tmr_vk_width(vk) > 0) tmr_app_update_canvas(app, tmr_vk_width(vk), tmr_vk_height(vk));
  app->mixer = tmr_mixer_create(app, err, sizeof(err));
  if (!vm_start(app->vm, err, sizeof(err))) {
    fprintf(stderr, "TMR runtime error: %s\n", err);
    fatal_message(show_error, "TMR Game", err);
    tmr_vk_destroy(vk); tmr_win32_destroy(wl); tmr_app_destroy(app);
    return 1;
  }
  double start = perf_ms();
  app->start_ms = start;
  double last = start, accum = 0;
  int exit_code = 0;
  char run_err[512] = {0};
  while (!app->quit_requested && !tmr_win32_quit_requested(wl) &&
         (max_frames <= 0 || app->presented_frames < max_frames)) {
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
    if (vw > 0 && vh > 0) tmr_app_update_canvas(app, vw, vh);
    double vm_now = now - start;
    app->vm->now_ms = vm_now;
    if (!vm_step(app->vm, vm_now, run_err, sizeof(run_err))) {
      fprintf(stderr, "TMR runtime error: %s\n", run_err);
      exit_code = 1; break;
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
            fprintf(stderr, "TMR runtime error: %s\n", run_err);
            exit_code = 1; break;
          }
        }
        if (tmr_value_is_function(app->vm->game_draw)) {
          Value result = tmr_null();
          if (!vm_call_value(app->vm, app->vm->game_draw, NULL, 0, &result, run_err, sizeof(run_err))) {
            fprintf(stderr, "TMR runtime error: %s\n", run_err);
            exit_code = 1; break;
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
      tmr_app_prepare_chrome(app);
      int rr = tmr_vk_render(vk, app->draw_list, app->draw_count, &resolve, run_err, sizeof(run_err));
      if (rr < 0) { fprintf(stderr, "TMR Vulkan error: %s\n", run_err); exit_code = 1; break; }
      if (rr == 1) app->presented_frames++;
    }
  }
  tmr_vk_destroy(vk);
  tmr_win32_destroy(wl);
  tmr_app_destroy(app);
  return exit_code;
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmdLine, int nShow) {
  (void)hInst; (void)hPrev; (void)lpCmdLine; (void)nShow;
  int wargc = 0;
  LPWSTR *wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
  char **argv = (char **)calloc((size_t)(wargc > 0 ? wargc : 1) + 1, sizeof(char *));
  if (!argv) { if (wargv) LocalFree(wargv); return 1; }
  int argc = 0;
  if (wargv) {
    for (int i = 0; i < wargc; i++) {
      int need = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, NULL, 0, NULL, NULL);
      if (need <= 0) continue;
      char *arg = (char *)malloc((size_t)need);
      if (!arg) continue;
      WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, arg, need, NULL, NULL);
      argv[argc++] = arg;
    }
    LocalFree(wargv);
  }
  if (argc == 0) {
    char exe[4096];
    DWORD n = GetModuleFileNameA(NULL, exe, sizeof(exe));
    if (n > 0 && n < sizeof(exe)) argv[argc++] = _strdup(exe);
  }
  int rc = run_app(argc, argv, 1);
  for (int i = 0; i < argc; i++) free(argv[i]);
  free(argv);
  return rc;
}
