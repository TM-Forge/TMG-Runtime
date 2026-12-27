/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TMR_WAYLAND_H
#define TMR_WAYLAND_H
#include <stdint.h>
#include <stddef.h>
#include "../core/runtime.h"

typedef struct TmrWayland TmrWayland;

TmrWayland *tmr_wayland_create(int width, int height, const char *title,
                               const char *app_id, char *err, size_t errlen);
TmrWayland *tmr_wayland_create_ex(int width, int height, const char *title,
                                  const char *app_id, int custom_frame,
                                  char *err, size_t errlen);
void tmr_wayland_destroy(TmrWayland *wl);
void tmr_wayland_set_app(TmrWayland *wl, TmrApp *app);
int tmr_wayland_dispatch(TmrWayland *wl, int timeout_ms, char *err, size_t errlen);
void tmr_wayland_surface_provider(TmrWayland *wl, TmrVkSurfaceProvider *out);
int tmr_wayland_width(TmrWayland *wl);
int tmr_wayland_height(TmrWayland *wl);
int tmr_wayland_take_resize(TmrWayland *wl, int *width, int *height);
void tmr_wayland_set_fullscreen(TmrWayland *wl, int fullscreen);
void tmr_wayland_set_icon(TmrWayland *wl, const uint8_t *rgba, int width, int height);
void tmr_wayland_set_title(TmrWayland *wl, const char *title);
void tmr_wayland_window_action(TmrWayland *wl, const char *action);
int tmr_wayland_is_maximized(TmrWayland *wl);
const char *tmr_wayland_take_text(TmrWayland *wl);
#endif
