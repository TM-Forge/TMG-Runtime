/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TMR_WIN32_H
#define TMR_WIN32_H
#include <stdint.h>
#include <stddef.h>
#include "../core/runtime.h"

typedef struct TmrWin32 TmrWin32;

TmrWin32 *tmr_win32_create(int width, int height, const char *title,
                           const char *app_id, char *err, size_t errlen);
TmrWin32 *tmr_win32_create_ex(int width, int height, const char *title,
                              const char *app_id, int custom_frame,
                              char *err, size_t errlen);
void tmr_win32_destroy(TmrWin32 *w);
void tmr_win32_set_app(TmrWin32 *w, TmrApp *app);
typedef void (*TmrWin32FrameHook)(void *user);
// Called ~60 Hz by a timer while the user is inside the modal move/resize loop.
void tmr_win32_set_frame_hook(TmrWin32 *w, TmrWin32FrameHook hook, void *user);
int tmr_win32_dispatch(TmrWin32 *w, int timeout_ms, char *err, size_t errlen);
void tmr_win32_surface_provider(TmrWin32 *w, TmrVkSurfaceProvider *out);
int tmr_win32_width(TmrWin32 *w);
int tmr_win32_height(TmrWin32 *w);
int tmr_win32_take_resize(TmrWin32 *w, int *width, int *height);
void tmr_win32_set_fullscreen(TmrWin32 *w, int fullscreen);
int tmr_win32_quit_requested(TmrWin32 *w);
void tmr_win32_set_title(TmrWin32 *w, const char *title);
void tmr_win32_window_action(TmrWin32 *w, const char *action);
int tmr_win32_is_maximized(TmrWin32 *w);
const char *tmr_win32_take_text(TmrWin32 *w);
void *tmr_win32_hwnd(TmrWin32 *w);
#endif
