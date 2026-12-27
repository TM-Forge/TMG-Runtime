/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR Linux platform layer — Wayland only via libwayland-client + xkbcommon.
 */
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_wayland.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <errno.h>
#include <poll.h>
#include <math.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-keysyms.h>
#include "wayland.h"
#include "xdg-shell-client-protocol.h"
#include "xdg-toplevel-icon-client-protocol.h"
#include "xdg-decoration-client-protocol.h"

struct TmrWayland {
  TmrApp *app;
  struct wl_display *display;
  struct wl_registry *registry;
  struct wl_compositor *compositor;
  struct wl_shm *shm;
  struct xdg_toplevel_icon_manager_v1 *icon_manager;
  struct zxdg_decoration_manager_v1 *decoration_manager;
  struct zxdg_toplevel_decoration_v1 *toplevel_decoration;
#define TMR_MAX_ICON_BUFFERS 8
  struct wl_buffer *icon_buffers[TMR_MAX_ICON_BUFFERS];
  void *icon_data[TMR_MAX_ICON_BUFFERS];
  size_t icon_data_size[TMR_MAX_ICON_BUFFERS];
  int icon_buffer_count;
  struct wl_seat *seat;
  struct wl_keyboard *keyboard;
  struct wl_pointer *pointer;
  struct wl_touch *touch;
  struct xdg_wm_base *wm_base;
  struct wl_surface *surface;
  struct xdg_surface *xdg_surface;
  struct xdg_toplevel *toplevel;
  struct xkb_context *xkb_context;
  struct xkb_keymap *xkb_keymap;
  struct xkb_state *xkb_state;
  uint32_t seat_caps;
  int requested_w, requested_h;
  int logical_w, logical_h;
  int pending_w, pending_h;
  int resize_pending;
  int configured;
  int touch_map[4];
  int fullscreen;
  int custom_frame;
  int maximized;
  uint32_t last_pointer_serial;
  double pointer_x, pointer_y;
  int suppressed_button_mask;
  uint32_t last_top_click_time;
  char text_buf[2048];
  char text_out[2048];
  size_t text_len;
};

static void wl_set_err(char *err, size_t errlen, const char *msg) {
  if (err && errlen) snprintf(err, errlen, "%s", msg);
}

static int allocate_touch_slot(TmrWayland *w, int32_t id) {
  for (int i = 0; i < 4; i++) if (w->touch_map[i] == id) return i;
  for (int i = 0; i < 4; i++) {
    if (w->touch_map[i] == -1) { w->touch_map[i] = id; return i; }
  }
  return -1;
}
static int find_touch_slot(TmrWayland *w, int32_t id) {
  for (int i = 0; i < 4; i++) if (w->touch_map[i] == id) return i;
  return -1;
}

/* ------------------------------ keyboard -------------------------------- */

static void kb_keymap(void *data, struct wl_keyboard *kb, uint32_t format, int32_t fd, uint32_t size) {
  TmrWayland *w = (TmrWayland *)data;
  (void)kb;
  if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) { close(fd); return; }
  char *map = (char *)mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
  if (map == MAP_FAILED) { close(fd); return; }
  struct xkb_keymap *keymap = xkb_keymap_new_from_string(w->xkb_context, map, XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
  munmap(map, size);
  close(fd);
  if (!keymap) return;
  struct xkb_state *state = xkb_state_new(keymap);
  if (w->xkb_state) xkb_state_unref(w->xkb_state);
  if (w->xkb_keymap) xkb_keymap_unref(w->xkb_keymap);
  w->xkb_keymap = keymap;
  w->xkb_state = state;
}

static void release_input_if(TmrWayland *w) {
  if (w->app) tmr_app_release_all_input(w->app);
}

static void kb_enter(void *data, struct wl_keyboard *kb, uint32_t serial, struct wl_surface *surface, struct wl_array *keys) {
  (void)kb; (void)serial; (void)surface; (void)keys;
  TmrWayland *w = (TmrWayland *)data;
  release_input_if(w);
  if (w->app) tmr_app_focus_gain(w->app);
}

static void kb_leave(void *data, struct wl_keyboard *kb, uint32_t serial, struct wl_surface *surface) {
  (void)kb; (void)serial; (void)surface;
  TmrWayland *w = (TmrWayland *)data;
  if (w->app) tmr_app_focus_lost(w->app);
  else release_input_if(w);
}

static const char *control_keysym_name(xkb_keysym_t sym) {
  switch (sym) {
    case XKB_KEY_Left: return "arrowleft";
    case XKB_KEY_Right: return "arrowright";
    case XKB_KEY_Up: return "arrowup";
    case XKB_KEY_Down: return "arrowdown";
    case XKB_KEY_Return: return "enter";
    case XKB_KEY_space: return " ";
    case XKB_KEY_Escape: return "escape";
    case XKB_KEY_BackSpace: return "backspace";
    case XKB_KEY_Tab: return "tab";
    case XKB_KEY_Delete: return "delete";
    case XKB_KEY_Insert: return "insert";
    case XKB_KEY_Home: return "home";
    case XKB_KEY_End: return "end";
    case XKB_KEY_Prior: return "pageup";
    case XKB_KEY_Next: return "pagedown";
    case XKB_KEY_Pause: return "pause";
    case XKB_KEY_Print: return "printscreen";
    case XKB_KEY_Caps_Lock: return "capslock";
    case XKB_KEY_Num_Lock: return "numlock";
    case XKB_KEY_Scroll_Lock: return "scrolllock";
    case XKB_KEY_Shift_L: case XKB_KEY_Shift_R: return "shift";
    case XKB_KEY_Control_L: case XKB_KEY_Control_R: return "control";
    case XKB_KEY_Alt_L: case XKB_KEY_Alt_R: return "alt";
    case XKB_KEY_Super_L: case XKB_KEY_Super_R: case XKB_KEY_Meta_L: case XKB_KEY_Meta_R: return "meta";
    case XKB_KEY_F1: return "f1"; case XKB_KEY_F2: return "f2"; case XKB_KEY_F3: return "f3";
    case XKB_KEY_F4: return "f4"; case XKB_KEY_F5: return "f5"; case XKB_KEY_F6: return "f6";
    case XKB_KEY_F7: return "f7"; case XKB_KEY_F8: return "f8"; case XKB_KEY_F9: return "f9";
    case XKB_KEY_F10: return "f10"; case XKB_KEY_F11: return "f11"; case XKB_KEY_F12: return "f12";
    case XKB_KEY_KP_0: return "numpad0"; case XKB_KEY_KP_1: return "numpad1";
    case XKB_KEY_KP_2: return "numpad2"; case XKB_KEY_KP_3: return "numpad3";
    case XKB_KEY_KP_4: return "numpad4"; case XKB_KEY_KP_5: return "numpad5";
    case XKB_KEY_KP_6: return "numpad6"; case XKB_KEY_KP_7: return "numpad7";
    case XKB_KEY_KP_8: return "numpad8"; case XKB_KEY_KP_9: return "numpad9";
    case XKB_KEY_KP_Add: return "numpadadd";
    case XKB_KEY_KP_Subtract: return "numpadsubtract";
    case XKB_KEY_KP_Multiply: return "numpadmultiply";
    case XKB_KEY_KP_Divide: return "numpaddivide";
    case XKB_KEY_KP_Decimal: return "numpaddecimal";
    case XKB_KEY_KP_Enter: return "numpadenter";
    case XKB_KEY_KP_Equal: return "numpadequal";
    case XKB_KEY_KP_Separator: return "numpadcomma";
    case XKB_KEY_KP_Left: return "numpadparenleft";
    case XKB_KEY_KP_Right: return "numpadparenright";
    default: return NULL;
  }
}

static int keysym_name(TmrWayland *w, xkb_keysym_t sym, char *out, size_t outlen) {
  const char *name = control_keysym_name(sym);
  if (name) { snprintf(out, outlen, "%s", name); return 1; }
  xkb_keysym_t lower = xkb_keysym_to_lower(sym);
  char buf[16];
  int n = xkb_keysym_to_utf8(lower, buf, sizeof(buf));
  if (n <= 0) return 0;
  buf[n] = '\0';
  if (n == 1) {
    unsigned char c = (unsigned char)buf[0];
    if (c < 0x20 || c == 0x7f) return 0;
    if (isupper(c)) buf[0] = (char)tolower(c);
    snprintf(out, outlen, "%s", buf);
    return 1;
  }
  snprintf(out, outlen, "%s", buf);
  return 1;
}

static int evdev_physical_names(uint32_t code, char names[3][24]) {
  int count = 0;
  const char *letter = NULL;
  switch (code) {
    case 16: letter = "q"; break; case 17: letter = "w"; break; case 18: letter = "e"; break;
    case 19: letter = "r"; break; case 20: letter = "t"; break; case 21: letter = "y"; break;
    case 22: letter = "u"; break; case 23: letter = "i"; break; case 24: letter = "o"; break;
    case 25: letter = "p"; break; case 30: letter = "a"; break; case 31: letter = "s"; break;
    case 32: letter = "d"; break; case 33: letter = "f"; break; case 34: letter = "g"; break;
    case 35: letter = "h"; break; case 36: letter = "j"; break; case 37: letter = "k"; break;
    case 38: letter = "l"; break; case 44: letter = "z"; break; case 45: letter = "x"; break;
    case 46: letter = "c"; break; case 47: letter = "v"; break; case 48: letter = "b"; break;
    case 49: letter = "n"; break; case 50: letter = "m"; break;
    default: break;
  }
  if (letter) {
    snprintf(names[count++], 24, "%s", letter);
    snprintf(names[count++], 24, "key%s", letter);
    return count;
  }
  if (code >= 2 && code <= 11) {
    const char *digits = "1234567890";
    char d = digits[code - 2];
    snprintf(names[count++], 24, "%c", d);
    snprintf(names[count++], 24, "digit%c", d);
    return count;
  }
  const char *special = NULL;
  switch (code) {
    case 1: special = "escape"; break; case 14: special = "backspace"; break; case 15: special = "tab"; break;
    case 28: special = "enter"; break; case 57: special = " "; break; case 58: special = "capslock"; break;
    case 103: special = "arrowup"; break; case 105: special = "arrowleft"; break;
    case 106: special = "arrowright"; break; case 108: special = "arrowdown"; break;
    case 102: special = "home"; break; case 107: special = "end"; break;
    case 104: special = "pageup"; break; case 109: special = "pagedown"; break;
    case 110: special = "insert"; break; case 111: special = "delete"; break;
    case 59: special = "f1"; break; case 60: special = "f2"; break; case 61: special = "f3"; break;
    case 62: special = "f4"; break; case 63: special = "f5"; break; case 64: special = "f6"; break;
    case 65: special = "f7"; break; case 66: special = "f8"; break; case 67: special = "f9"; break;
    case 68: special = "f10"; break; case 87: special = "f11"; break; case 88: special = "f12"; break;
    case 82: special = "numpad0"; break; case 79: special = "numpad1"; break; case 80: special = "numpad2"; break;
    case 81: special = "numpad3"; break; case 75: special = "numpad4"; break; case 76: special = "numpad5"; break;
    case 77: special = "numpad6"; break; case 71: special = "numpad7"; break; case 72: special = "numpad8"; break;
    case 73: special = "numpad9"; break; case 78: special = "numpadadd"; break; case 74: special = "numpadsubtract"; break;
    case 55: special = "numpadmultiply"; break; case 98: special = "numpaddivide"; break;
    case 83: special = "numpaddecimal"; break; case 96: special = "numpadenter"; break;
    case 117: special = "numpadequal"; break; case 121: special = "numpadcomma"; break;
    case 179: special = "numpadparenleft"; break; case 180: special = "numpadparenright"; break;
    default: break;
  }
  if (special) { snprintf(names[count++], 24, "%s", special); }
  return count;
}

static void kb_key(void *data, struct wl_keyboard *kb, uint32_t serial, uint32_t time, uint32_t key, uint32_t state) {
  (void)kb; (void)serial; (void)time;
  TmrWayland *w = (TmrWayland *)data;
  if (!w->app) return;
  int down = state == WL_KEYBOARD_KEY_STATE_PRESSED;
  char layout[128] = {0};
  int have_layout = 0;
  if (w->xkb_state) {
    xkb_keysym_t sym = xkb_state_key_get_one_sym(w->xkb_state, key + 8);
    if (sym != XKB_KEY_NoSymbol) have_layout = keysym_name(w, sym, layout, sizeof(layout));
  }
  char phys[3][24];
  int phys_count = evdev_physical_names(key, phys);
  int non_ascii = 0;
  if (have_layout) {
    for (unsigned char *p = (unsigned char *)layout; *p; p++) if (*p >= 0x80) { non_ascii = 1; break; }
    tmr_app_key_event(w->app, layout, down);
    if (!non_ascii) {
      /* ASCII layout already covers the physical letter; add code-style alias for completeness. */
    }
  }
  if (have_layout && !non_ascii && phys_count > 0) {
    /* Still add physical aliases for keys where layout and physical differ (e.g. AZERTY). */
  }
  if ((!have_layout || non_ascii) || phys_count > 0) {
    if (!have_layout || non_ascii) {
      for (int i = 0; i < phys_count; i++) tmr_app_key_event(w->app, phys[i], down);
    } else if (phys_count > 0) {
      /* Add only aliases that differ from the layout name. */
      for (int i = 0; i < phys_count; i++) {
        if (strcmp(phys[i], layout) != 0) tmr_app_key_event(w->app, phys[i], down);
      }
    }
  }
  if (down && w->text_len + 16 < sizeof(w->text_buf)) {
    xkb_keysym_t sym = w->xkb_state ? xkb_state_key_get_one_sym(w->xkb_state, key + 8) : XKB_KEY_NoSymbol;
    if (sym == XKB_KEY_BackSpace) {
      w->text_buf[w->text_len++] = '\r';
    } else if (sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter) {
      w->text_buf[w->text_len++] = '\n';
    } else if (w->xkb_state) {
      char utf8[16];
      int n = xkb_state_key_get_utf8(w->xkb_state, key + 8, utf8, sizeof(utf8));
      if (n > 0) {
        for (int i = 0; i < n; i++) {
          unsigned char c = (unsigned char)utf8[i];
          if (c >= 0x20 && c != 0x7f) w->text_buf[w->text_len++] = (char)c;
        }
      }
    }
  }
}

static void kb_modifiers(void *data, struct wl_keyboard *kb, uint32_t serial, uint32_t depressed, uint32_t latched, uint32_t locked, uint32_t group) {
  (void)kb; (void)serial;
  TmrWayland *w = (TmrWayland *)data;
  if (w->xkb_state) xkb_state_update_mask(w->xkb_state, depressed, latched, locked, 0, 0, group);
}

static void kb_repeat_info(void *data, struct wl_keyboard *kb, int32_t rate, int32_t delay) {
  (void)data; (void)kb; (void)rate; (void)delay;
}

static const struct wl_keyboard_listener keyboard_listener = {
  .keymap = kb_keymap,
  .enter = kb_enter,
  .leave = kb_leave,
  .key = kb_key,
  .modifiers = kb_modifiers,
  .repeat_info = kb_repeat_info,
};

/* ------------------------------- pointer -------------------------------- */

static void ptr_enter(void *data, struct wl_pointer *ptr, uint32_t serial, struct wl_surface *surface, wl_fixed_t sx, wl_fixed_t sy) {
  (void)ptr; (void)serial; (void)surface;
  TmrWayland *w = (TmrWayland *)data;
  w->pointer_x = wl_fixed_to_double(sx);
  w->pointer_y = wl_fixed_to_double(sy);
  if (w->app) tmr_app_pointer_motion(w->app, w->pointer_x, w->pointer_y);
}

static void ptr_leave(void *data, struct wl_pointer *ptr, uint32_t serial, struct wl_surface *surface) {
  (void)ptr; (void)serial; (void)surface;
  TmrWayland *w = (TmrWayland *)data;
  if (w->app) {
    for (int i = 0; i < 3; i++) tmr_app_mouse_button(w->app, i, 0);
  }
  w->suppressed_button_mask = 0;
}

static void ptr_motion(void *data, struct wl_pointer *ptr, uint32_t time, wl_fixed_t sx, wl_fixed_t sy) {
  (void)ptr; (void)time;
  TmrWayland *w = (TmrWayland *)data;
  w->pointer_x = wl_fixed_to_double(sx);
  w->pointer_y = wl_fixed_to_double(sy);
  if (w->app) tmr_app_pointer_motion(w->app, w->pointer_x, w->pointer_y);
}

static int resize_edge_at(TmrWayland *w, double x, double y, int W, int H) {
  if (w->maximized) return 0;
  int left = x < 8, right = x >= W - 8;
  int top = y < 8, bottom = H > 0 && y >= H - 8;
  int clefts = x < 16, cright = x >= W - 16;
  int ctop = y < 16, cbottom = H > 0 && y >= H - 16;
  if (clefts && ctop) return XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT;
  if (cright && ctop) return XDG_TOPLEVEL_RESIZE_EDGE_TOP_RIGHT;
  if (clefts && cbottom) return XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT;
  if (cright && cbottom) return XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT;
  if (left) return XDG_TOPLEVEL_RESIZE_EDGE_LEFT;
  if (right) return XDG_TOPLEVEL_RESIZE_EDGE_RIGHT;
  if (top) return XDG_TOPLEVEL_RESIZE_EDGE_TOP;
  if (bottom) return XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM;
  return 0;
}

static void ptr_button(void *data, struct wl_pointer *ptr, uint32_t serial, uint32_t time, uint32_t button, uint32_t state) {
  (void)ptr;
  TmrWayland *w = (TmrWayland *)data;
  if (!w->app) return;
  int b = -1;
  if (button == 0x110) b = 0;
  else if (button == 0x111) b = 2;
  else if (button == 0x112) b = 1;
  if (b < 0) return;
  int pressed = state == WL_POINTER_BUTTON_STATE_PRESSED;
  w->last_pointer_serial = serial;
  if (pressed && b == 0 && w->custom_frame && w->toplevel) {
    double x = w->pointer_x, y = w->pointer_y;
    int W = w->logical_w > 0 ? w->logical_w : w->requested_w;
    int H = w->logical_h > 0 ? w->logical_h : w->requested_h;
    int top = 28;
    int btn_left = (W - 102) / 2;
    int in_buttons = y >= 0 && y < top && x >= btn_left && x < btn_left + 102;
    if (!in_buttons) {
      int edge = resize_edge_at(w, x, y, W, H);
      if (edge) {
        xdg_toplevel_resize(w->toplevel, w->seat, serial, edge);
        w->suppressed_button_mask |= 1;
        return;
      }
    }
    if (y >= 0 && y < top && !in_buttons) {
      if (w->last_top_click_time && time >= w->last_top_click_time && time - w->last_top_click_time < 400) {
        w->last_top_click_time = 0;
        if (w->maximized) xdg_toplevel_unset_maximized(w->toplevel);
        else xdg_toplevel_set_maximized(w->toplevel);
      } else {
        w->last_top_click_time = time;
        xdg_toplevel_move(w->toplevel, w->seat, serial);
      }
      w->suppressed_button_mask |= 1;
      return;
    }
  }
  if (!pressed && b == 0 && (w->suppressed_button_mask & 1)) {
    w->suppressed_button_mask &= ~1;
    return;
  }
  tmr_app_mouse_button(w->app, b, pressed);
}
static void ptr_axis(void *data, struct wl_pointer *ptr, uint32_t time, uint32_t axis, wl_fixed_t value) {
  (void)data; (void)ptr; (void)time; (void)axis; (void)value;
}
static void ptr_frame(void *data, struct wl_pointer *ptr) { (void)data; (void)ptr; }
static void ptr_axis_source(void *data, struct wl_pointer *ptr, uint32_t source) { (void)data; (void)ptr; (void)source; }
static void ptr_axis_stop(void *data, struct wl_pointer *ptr, uint32_t time, uint32_t axis) { (void)data; (void)ptr; (void)time; (void)axis; }
static void ptr_axis_discrete(void *data, struct wl_pointer *ptr, uint32_t axis, int32_t discrete) { (void)data; (void)ptr; (void)axis; (void)discrete; }
static void ptr_axis_value120(void *data, struct wl_pointer *ptr, uint32_t axis, int32_t value120) { (void)data; (void)ptr; (void)axis; (void)value120; }
static void ptr_axis_relative_direction(void *data, struct wl_pointer *ptr, uint32_t axis, uint32_t direction) { (void)data; (void)ptr; (void)axis; (void)direction; }

static const struct wl_pointer_listener pointer_listener = {
  .enter = ptr_enter, .leave = ptr_leave, .motion = ptr_motion, .button = ptr_button,
  .axis = ptr_axis, .frame = ptr_frame, .axis_source = ptr_axis_source, .axis_stop = ptr_axis_stop,
  .axis_discrete = ptr_axis_discrete, .axis_value120 = ptr_axis_value120,
  .axis_relative_direction = ptr_axis_relative_direction,
};

/* -------------------------------- touch --------------------------------- */

static void touch_down(void *data, struct wl_touch *t, uint32_t serial, uint32_t time, struct wl_surface *surface, int32_t id, wl_fixed_t x, wl_fixed_t y) {
  (void)t; (void)serial; (void)time; (void)surface;
  TmrWayland *w = (TmrWayland *)data;
  int slot = allocate_touch_slot(w, id);
  if (slot >= 0 && w->app) tmr_app_touch_event(w->app, slot, 1, wl_fixed_to_double(x), wl_fixed_to_double(y));
}

static void touch_up(void *data, struct wl_touch *t, uint32_t serial, uint32_t time, int32_t id) {
  (void)t; (void)serial; (void)time;
  TmrWayland *w = (TmrWayland *)data;
  int slot = find_touch_slot(w, id);
  if (slot >= 0) {
    if (w->app) tmr_app_touch_event(w->app, slot, 0, 0, 0);
    w->touch_map[slot] = -1;
  }
}

static void touch_motion(void *data, struct wl_touch *t, uint32_t time, int32_t id, wl_fixed_t x, wl_fixed_t y) {
  (void)t; (void)time;
  TmrWayland *w = (TmrWayland *)data;
  int slot = find_touch_slot(w, id);
  if (slot >= 0 && w->app) tmr_app_touch_event(w->app, slot, 1, wl_fixed_to_double(x), wl_fixed_to_double(y));
}

static void touch_frame(void *data, struct wl_touch *t) { (void)data; (void)t; }
static void touch_cancel(void *data, struct wl_touch *t) {
  (void)t;
  TmrWayland *w = (TmrWayland *)data;
  for (int i = 0; i < 4; i++) {
    if (w->touch_map[i] != -1) {
      if (w->app) tmr_app_touch_event(w->app, i, 0, 0, 0);
      w->touch_map[i] = -1;
    }
  }
}

static const struct wl_touch_listener touch_listener = {
  .down = touch_down, .up = touch_up, .motion = touch_motion,
  .frame = touch_frame, .cancel = touch_cancel,
};

/* -------------------------------- seat ---------------------------------- */

static void seat_capabilities(void *data, struct wl_seat *seat, uint32_t caps) {
  TmrWayland *w = (TmrWayland *)data;
  if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !w->keyboard) {
    w->keyboard = wl_seat_get_keyboard(seat);
    wl_keyboard_add_listener(w->keyboard, &keyboard_listener, w);
  } else if (!(caps & WL_SEAT_CAPABILITY_KEYBOARD) && w->keyboard) {
    wl_keyboard_destroy(w->keyboard);
    w->keyboard = NULL;
  }
  if ((caps & WL_SEAT_CAPABILITY_POINTER) && !w->pointer) {
    w->pointer = wl_seat_get_pointer(seat);
    wl_pointer_add_listener(w->pointer, &pointer_listener, w);
  } else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && w->pointer) {
    wl_pointer_destroy(w->pointer);
    w->pointer = NULL;
  }
  if ((caps & WL_SEAT_CAPABILITY_TOUCH) && !w->touch) {
    w->touch = wl_seat_get_touch(seat);
    wl_touch_add_listener(w->touch, &touch_listener, w);
  } else if (!(caps & WL_SEAT_CAPABILITY_TOUCH) && w->touch) {
    wl_touch_destroy(w->touch);
    w->touch = NULL;
  }
  w->seat_caps = caps;
}

static void seat_name(void *data, struct wl_seat *seat, const char *name) {
  (void)data; (void)seat; (void)name;
}

static const struct wl_seat_listener seat_listener = {
  .capabilities = seat_capabilities,
  .name = seat_name,
};

/* ------------------------------ registry -------------------------------- */

static void icon_manager_size(void *data, struct xdg_toplevel_icon_manager_v1 *manager, int32_t size) {
  (void)data; (void)manager; (void)size;
}
static void icon_manager_done(void *data, struct xdg_toplevel_icon_manager_v1 *manager) {
  (void)data; (void)manager;
}
static const struct xdg_toplevel_icon_manager_v1_listener icon_manager_listener = {
  .icon_size = icon_manager_size,
  .done = icon_manager_done,
};

static void decoration_configure(void *data, struct zxdg_toplevel_decoration_v1 *dec, uint32_t mode) {
  (void)data; (void)dec; (void)mode;
}
static const struct zxdg_toplevel_decoration_v1_listener decoration_listener = {
  .configure = decoration_configure,
};

static void registry_global(void *data, struct wl_registry *registry, uint32_t name, const char *interface, uint32_t version) {
  TmrWayland *w = (TmrWayland *)data;
  if (strcmp(interface, wl_compositor_interface.name) == 0) {
    w->compositor = (struct wl_compositor *)wl_registry_bind(registry, name, &wl_compositor_interface, version < 4 ? version : 4);
  } else if (strcmp(interface, wl_shm_interface.name) == 0) {
    w->shm = (struct wl_shm *)wl_registry_bind(registry, name, &wl_shm_interface, 1);
  } else if (strcmp(interface, xdg_toplevel_icon_manager_v1_interface.name) == 0) {
    w->icon_manager = (struct xdg_toplevel_icon_manager_v1 *)wl_registry_bind(
        registry, name, &xdg_toplevel_icon_manager_v1_interface, 1);
    xdg_toplevel_icon_manager_v1_add_listener(w->icon_manager, &icon_manager_listener, w);
  } else if (strcmp(interface, zxdg_decoration_manager_v1_interface.name) == 0) {
    w->decoration_manager = (struct zxdg_decoration_manager_v1 *)wl_registry_bind(
        registry, name, &zxdg_decoration_manager_v1_interface, 1);
  } else if (strcmp(interface, xdg_wm_base_interface.name) == 0) {
    w->wm_base = (struct xdg_wm_base *)wl_registry_bind(registry, name, &xdg_wm_base_interface, 1);
  } else if (strcmp(interface, wl_seat_interface.name) == 0) {
    uint32_t v = version < 7 ? version : 7;
    w->seat = (struct wl_seat *)wl_registry_bind(registry, name, &wl_seat_interface, v);
    wl_seat_add_listener(w->seat, &seat_listener, w);
  }
}

static void registry_global_remove(void *data, struct wl_registry *registry, uint32_t name) {
  (void)data; (void)registry; (void)name;
}

static const struct wl_registry_listener registry_listener = {
  .global = registry_global,
  .global_remove = registry_global_remove,
};

/* ------------------------------ xdg shell ------------------------------- */

static void wm_base_ping(void *data, struct xdg_wm_base *base, uint32_t serial) {
  (void)data;
  xdg_wm_base_pong(base, serial);
}
static const struct xdg_wm_base_listener wm_base_listener = { .ping = wm_base_ping };

static void xdg_surface_configure(void *data, struct xdg_surface *surface, uint32_t serial) {
  TmrWayland *w = (TmrWayland *)data;
  xdg_surface_ack_configure(surface, serial);
  w->configured = 1;
  if (w->pending_w > 0 && w->pending_h > 0) {
    if (w->pending_w != w->logical_w || w->pending_h != w->logical_h) {
      w->logical_w = w->pending_w;
      w->logical_h = w->pending_h;
      w->resize_pending = 1;
    }
  }
}
static const struct xdg_surface_listener xdg_surface_listener = { .configure = xdg_surface_configure };

static void toplevel_configure(void *data, struct xdg_toplevel *toplevel, int32_t width, int32_t height, struct wl_array *states) {
  (void)toplevel;
  TmrWayland *w = (TmrWayland *)data;
  w->maximized = 0;
  if (states) {
    uint32_t *s;
    for (s = (uint32_t *)states->data; (char *)(s + 1) <= (char *)states->data + states->size; s++) {
      if (*s == XDG_TOPLEVEL_STATE_MAXIMIZED) w->maximized = 1;
    }
  }
  if (width > 0 && height > 0) {
    w->pending_w = width;
    w->pending_h = height;
  }
}

static void toplevel_close(void *data, struct xdg_toplevel *toplevel) {
  (void)toplevel;
  TmrWayland *w = (TmrWayland *)data;
  if (w->app) w->app->quit_requested = 1;
}

static void toplevel_configure_bounds(void *data, struct xdg_toplevel *t, int32_t w, int32_t h) {
  (void)data; (void)t; (void)w; (void)h;
}
static void toplevel_wm_capabilities(void *data, struct xdg_toplevel *t, struct wl_array *caps) {
  (void)data; (void)t; (void)caps;
}

static const struct xdg_toplevel_listener toplevel_listener = {
  .configure = toplevel_configure,
  .close = toplevel_close,
  .configure_bounds = toplevel_configure_bounds,
  .wm_capabilities = toplevel_wm_capabilities,
};

/* ----------------------------- surface provider ------------------------- */

typedef struct {
  TmrWayland *wl;
} SurfaceProviderData;

static int provider_create_surface(void *user, void *vk_instance, void *get_instance_proc, void **out_surface) {
  TmrWayland *w = (TmrWayland *)user;
  PFN_vkGetInstanceProcAddr get_proc = (PFN_vkGetInstanceProcAddr)get_instance_proc;
  PFN_vkCreateWaylandSurfaceKHR create = (PFN_vkCreateWaylandSurfaceKHR)get_proc((VkInstance)vk_instance, "vkCreateWaylandSurfaceKHR");
  if (!create) return 0;
  VkWaylandSurfaceCreateInfoKHR ci;
  memset(&ci, 0, sizeof(ci));
  ci.sType = VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR;
  ci.display = w->display;
  ci.surface = w->surface;
  VkSurfaceKHR surface = VK_NULL_HANDLE;
  VkResult r = create((VkInstance)vk_instance, &ci, NULL, &surface);
  if (r != VK_SUCCESS) return 0;
  *out_surface = (void *)(uintptr_t)surface;
  return 1;
}

void tmr_wayland_surface_provider(TmrWayland *wl, TmrVkSurfaceProvider *out) {
  static const char *exts[] = {VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME};
  memset(out, 0, sizeof(*out));
  out->user = wl;
  out->extensions = exts;
  out->extension_count = 1;
  out->create_surface = provider_create_surface;
}

/* ------------------------------- lifecycle ------------------------------ */

TmrWayland *tmr_wayland_create(int width, int height, const char *title,
                               const char *app_id, char *err, size_t errlen) {
  return tmr_wayland_create_ex(width, height, title, app_id, 0, err, errlen);
}

TmrWayland *tmr_wayland_create_ex(int width, int height, const char *title,
                                  const char *app_id, int custom_frame, char *err, size_t errlen) {
  TmrWayland *w = (TmrWayland *)calloc(1, sizeof(TmrWayland));
  if (!w) abort();
  w->custom_frame = custom_frame ? 1 : 0;
  for (int i = 0; i < 4; i++) w->touch_map[i] = -1;
  w->requested_w = width > 0 ? width : 1280;
  w->requested_h = height > 0 ? height : 720;
  w->logical_w = w->requested_w;
  w->logical_h = w->requested_h;
  w->xkb_context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
  w->display = wl_display_connect(NULL);
  if (!w->display) {
    wl_set_err(err, errlen, "Wayland session not found (TMR requires Wayland; X11/XWayland is not supported)");
    tmr_wayland_destroy(w);
    return NULL;
  }
  w->registry = wl_display_get_registry(w->display);
  wl_registry_add_listener(w->registry, &registry_listener, w);
  wl_display_roundtrip(w->display);
  if (!w->compositor || !w->wm_base) {
    wl_set_err(err, errlen, "Wayland compositor does not provide wl_compositor/xdg_wm_base");
    tmr_wayland_destroy(w);
    return NULL;
  }
  xdg_wm_base_add_listener(w->wm_base, &wm_base_listener, w);
  w->surface = wl_compositor_create_surface(w->compositor);
  if (!w->surface) {
    wl_set_err(err, errlen, "failed to create Wayland surface");
    tmr_wayland_destroy(w);
    return NULL;
  }
  w->xdg_surface = xdg_wm_base_get_xdg_surface(w->wm_base, w->surface);
  xdg_surface_add_listener(w->xdg_surface, &xdg_surface_listener, w);
  w->toplevel = xdg_surface_get_toplevel(w->xdg_surface);
  xdg_toplevel_add_listener(w->toplevel, &toplevel_listener, w);
  xdg_toplevel_set_title(w->toplevel, title ? title : "TMR Game");
  xdg_toplevel_set_app_id(w->toplevel, app_id && *app_id ? app_id : "tmg.game");
  if (w->custom_frame && w->decoration_manager) {
    w->toplevel_decoration = zxdg_decoration_manager_v1_get_toplevel_decoration(w->decoration_manager, w->toplevel);
    zxdg_toplevel_decoration_v1_add_listener(w->toplevel_decoration, &decoration_listener, w);
    zxdg_toplevel_decoration_v1_set_mode(w->toplevel_decoration, ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE);
  }
  wl_surface_commit(w->surface);
  wl_display_roundtrip(w->display);
  /* Second roundtrip lets seat capabilities arrive. */
  wl_display_roundtrip(w->display);
  w->pending_w = w->logical_w;
  w->pending_h = w->logical_h;
  return w;
}

void tmr_wayland_destroy(TmrWayland *w) {
  if (!w) return;
  if (w->pointer) wl_pointer_destroy(w->pointer);
  if (w->keyboard) wl_keyboard_destroy(w->keyboard);
  if (w->touch) wl_touch_destroy(w->touch);
  if (w->seat) wl_seat_destroy(w->seat);
  if (w->toplevel_decoration) zxdg_toplevel_decoration_v1_destroy(w->toplevel_decoration);
  if (w->toplevel) xdg_toplevel_destroy(w->toplevel);
  if (w->decoration_manager) zxdg_decoration_manager_v1_destroy(w->decoration_manager);
  for (int i = 0; i < w->icon_buffer_count; i++) {
    if (w->icon_buffers[i]) wl_buffer_destroy(w->icon_buffers[i]);
    if (w->icon_data[i]) munmap(w->icon_data[i], w->icon_data_size[i]);
  }
  if (w->icon_manager) xdg_toplevel_icon_manager_v1_destroy(w->icon_manager);
  if (w->xdg_surface) xdg_surface_destroy(w->xdg_surface);
  if (w->surface) wl_surface_destroy(w->surface);
  if (w->wm_base) xdg_wm_base_destroy(w->wm_base);
  if (w->shm) wl_shm_destroy(w->shm);
  if (w->compositor) wl_compositor_destroy(w->compositor);
  if (w->registry) wl_registry_destroy(w->registry);
  if (w->display) wl_display_disconnect(w->display);
  if (w->xkb_state) xkb_state_unref(w->xkb_state);
  if (w->xkb_keymap) xkb_keymap_unref(w->xkb_keymap);
  if (w->xkb_context) xkb_context_unref(w->xkb_context);
  free(w);
}

void tmr_wayland_set_app(TmrWayland *w, TmrApp *app) { w->app = app; }

int tmr_wayland_dispatch(TmrWayland *w, int timeout_ms, char *err, size_t errlen) {
  while (wl_display_prepare_read(w->display) != 0) {
    if (wl_display_dispatch_pending(w->display) < 0) {
      wl_set_err(err, errlen, "Wayland connection lost");
      return -1;
    }
  }
  if (wl_display_flush(w->display) < 0 && errno != EAGAIN) {
    wl_display_cancel_read(w->display);
    wl_set_err(err, errlen, "Wayland flush failed");
    return -1;
  }
  struct pollfd pfd;
  pfd.fd = wl_display_get_fd(w->display);
  pfd.events = POLLIN;
  pfd.revents = 0;
  int pr = poll(&pfd, 1, timeout_ms);
  if (pr > 0 && (pfd.revents & POLLIN)) {
    if (wl_display_read_events(w->display) < 0) {
      wl_set_err(err, errlen, "Wayland read failed");
      return -1;
    }
  } else {
    wl_display_cancel_read(w->display);
  }
  if (wl_display_dispatch_pending(w->display) < 0) {
    wl_set_err(err, errlen, "Wayland dispatch failed");
    return -1;
  }
  return 0;
}

int tmr_wayland_width(TmrWayland *w) { return w->logical_w; }
int tmr_wayland_height(TmrWayland *w) { return w->logical_h; }

int tmr_wayland_take_resize(TmrWayland *w, int *width, int *height) {
  if (!w->resize_pending) return 0;
  w->resize_pending = 0;
  *width = w->logical_w;
  *height = w->logical_h;
  return 1;
}

static struct wl_buffer *wayland_icon_buffer(TmrWayland *w, const uint8_t *rgba,
                                              int width, int height, int size) {
  if (w->icon_buffer_count >= TMR_MAX_ICON_BUFFERS) return NULL;
  size_t stride = (size_t)size * 4;
  size_t bytes = stride * (size_t)size;
  int fd = memfd_create("tmr-icon", MFD_CLOEXEC);
  if (fd < 0) return NULL;
  if (ftruncate(fd, (off_t)bytes) < 0) { close(fd); return NULL; }
  void *data = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  if (data == MAP_FAILED) { close(fd); return NULL; }
  double side = width < height ? width : height;
  double sx0 = ((double)width - side) / 2.0, sy0 = ((double)height - side) / 2.0;
  double scale = side / (double)size;
  uint8_t *dst = (uint8_t *)data;
  for (int dy = 0; dy < size; dy++) {
    double y0 = sy0 + dy * scale, y1 = sy0 + (dy + 1) * scale;
    int iy0 = (int)floor(y0), iy1 = (int)ceil(y1);
    if (iy0 < 0) iy0 = 0;
    if (iy1 > height) iy1 = height;
    for (int dx = 0; dx < size; dx++) {
      double x0 = sx0 + dx * scale, x1 = sx0 + (dx + 1) * scale;
      int ix0 = (int)floor(x0), ix1 = (int)ceil(x1);
      if (ix0 < 0) ix0 = 0;
      if (ix1 > width) ix1 = width;
      double sr = 0, sg = 0, sb = 0, sa = 0, weight = 0;
      for (int sy = iy0; sy < iy1; sy++) {
        double wy = fmin(y1, sy + 1.0) - fmax(y0, (double)sy);
        if (wy <= 0) continue;
        for (int sx = ix0; sx < ix1; sx++) {
          double wx = fmin(x1, sx + 1.0) - fmax(x0, (double)sx);
          if (wx <= 0) continue;
          double wt = wx * wy;
          const uint8_t *src = rgba + ((size_t)sy * (size_t)width + (size_t)sx) * 4;
          double a = src[3] / 255.0;
          sr += src[0] * a * wt;
          sg += src[1] * a * wt;
          sb += src[2] * a * wt;
          sa += src[3] * wt;
          weight += wt;
        }
      }
      uint8_t *d = dst + (size_t)dy * stride + (size_t)dx * 4;
      if (weight > 0) {
        /* ARGB8888 little-endian memory is premultiplied B,G,R,A. */
        d[0] = (uint8_t)(sb / weight + 0.5);
        d[1] = (uint8_t)(sg / weight + 0.5);
        d[2] = (uint8_t)(sr / weight + 0.5);
        d[3] = (uint8_t)(sa / weight + 0.5);
      } else {
        memset(d, 0, 4);
      }
    }
  }
  struct wl_shm_pool *pool = wl_shm_create_pool(w->shm, fd, (int32_t)bytes);
  if (!pool) { munmap(data, bytes); close(fd); return NULL; }
  struct wl_buffer *buffer = wl_shm_pool_create_buffer(
      pool, 0, size, size, (int32_t)stride, WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(pool);
  close(fd);
  if (!buffer) { munmap(data, bytes); return NULL; }
  int slot = w->icon_buffer_count++;
  w->icon_buffers[slot] = buffer;
  w->icon_data[slot] = data;
  w->icon_data_size[slot] = bytes;
  return buffer;
}

void tmr_wayland_set_icon(TmrWayland *w, const uint8_t *rgba, int width, int height) {
  static const int sizes[] = {16, 24, 32, 48, 64, 96, 128, 256};
  if (!w || !w->icon_manager || !w->shm || !w->toplevel || !rgba || width <= 0 || height <= 0) return;
  if (w->icon_buffer_count > 0) return;
  struct xdg_toplevel_icon_v1 *icon = xdg_toplevel_icon_manager_v1_create_icon(w->icon_manager);
  int added = 0;
  for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
    struct wl_buffer *buffer = wayland_icon_buffer(w, rgba, width, height, sizes[i]);
    if (!buffer) continue;
    xdg_toplevel_icon_v1_add_buffer(icon, buffer, 1);
    added++;
  }
  if (added > 0) {
    xdg_toplevel_icon_manager_v1_set_icon(w->icon_manager, w->toplevel, icon);
    wl_surface_commit(w->surface);
    wl_display_flush(w->display);
  }
  xdg_toplevel_icon_v1_destroy(icon);
}

void tmr_wayland_set_fullscreen(TmrWayland *w, int fullscreen) {
  if (!w || !w->toplevel) return;
  if (fullscreen) {
    xdg_toplevel_set_fullscreen(w->toplevel, NULL);
  } else {
    xdg_toplevel_unset_fullscreen(w->toplevel);
    if (w->app) tmr_app_fullscreen_changed(w->app, 0);
  }
  w->fullscreen = fullscreen;
  wl_surface_commit(w->surface);
}


void tmr_wayland_set_title(TmrWayland *w, const char *title) {
  if (!w || !w->toplevel) return;
  xdg_toplevel_set_title(w->toplevel, title ? title : "TMR");
}

void tmr_wayland_window_action(TmrWayland *w, const char *action) {
  if (!w || !w->toplevel || !action) return;
  if (strcmp(action, "minimize") == 0) {
    xdg_toplevel_set_minimized(w->toplevel);
  } else if (strcmp(action, "maximize") == 0 || strcmp(action, "toggleMaximize") == 0) {
    if (w->maximized) xdg_toplevel_unset_maximized(w->toplevel);
    else xdg_toplevel_set_maximized(w->toplevel);
  } else if (strcmp(action, "close") == 0) {
    if (w->app) w->app->quit_requested = 1;
  } else if (strcmp(action, "drag") == 0) {
    if (w->seat && w->last_pointer_serial) {
      xdg_toplevel_move(w->toplevel, w->seat, w->last_pointer_serial);
    }
  }
}

int tmr_wayland_is_maximized(TmrWayland *w) {
  return w ? w->maximized : 0;
}

const char *tmr_wayland_take_text(TmrWayland *w) {
  if (!w) return "";
  w->text_buf[w->text_len] = 0;
  snprintf(w->text_out, sizeof(w->text_out), "%s", w->text_buf);
  w->text_len = 0;
  w->text_buf[0] = 0;
  return w->text_out;
}
