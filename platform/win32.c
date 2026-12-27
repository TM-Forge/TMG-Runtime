/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR Windows platform layer — Win32 window/input + Vulkan Win32 surface.
 */
#define WIN32_LEAN_AND_MEAN
#define VK_NO_PROTOTYPES
#include <windows.h>
#include <windowsx.h>
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_win32.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "win32.h"

struct TmrWin32 {
  TmrApp *app;
  HWND hwnd;
  HINSTANCE hinstance;
  int logical_w, logical_h;
  int pending_w, pending_h;
  int resize_pending;
  int quit_requested;
  int fullscreen;
  RECT saved_rect;
  DWORD saved_style;
  int width, height;
};

static const wchar_t *WINDOW_CLASS = L"TmrGameWindow";

static void w32_err(char *err, size_t errlen, const char *msg) {
  if (err && errlen) snprintf(err, errlen, "%s", msg);
}

static void w32_utf8_to_wide(const char *utf8, wchar_t *out, int out_count) {
  if (!utf8) { out[0] = 0; return; }
  MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out, out_count);
}

static void emit_key(TmrWin32 *w, WPARAM vk, LPARAM lp, int down) {
  if (!w->app) return;
  int extended = (int)((lp >> 24) & 1);
  const char *special = NULL;
  switch (vk) {
    case VK_LEFT: special = "arrowleft"; break;
    case VK_RIGHT: special = "arrowright"; break;
    case VK_UP: special = "arrowup"; break;
    case VK_DOWN: special = "arrowdown"; break;
    case VK_RETURN: special = extended ? "numpadenter" : "enter"; break;
    case VK_ESCAPE: special = "escape"; break;
    case VK_SPACE: special = " "; break;
    case VK_TAB: special = "tab"; break;
    case VK_BACK: special = "backspace"; break;
    case VK_DELETE: special = extended ? "delete" : "numpaddecimal"; break;
    case VK_INSERT: special = "insert"; break;
    case VK_HOME: special = "home"; break;
    case VK_END: special = "end"; break;
    case VK_PRIOR: special = "pageup"; break;
    case VK_NEXT: special = "pagedown"; break;
    case VK_PAUSE: special = "pause"; break;
    case VK_SNAPSHOT: special = "printscreen"; break;
    case VK_CAPITAL: special = "capslock"; break;
    case VK_NUMLOCK: special = "numlock"; break;
    case VK_SCROLL: special = "scrolllock"; break;
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: special = "shift"; break;
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: special = "control"; break;
    case VK_MENU: case VK_LMENU: case VK_RMENU: special = "alt"; break;
    case VK_LWIN: case VK_RWIN: special = "meta"; break;
    case VK_F1: special = "f1"; break; case VK_F2: special = "f2"; break;
    case VK_F3: special = "f3"; break; case VK_F4: special = "f4"; break;
    case VK_F5: special = "f5"; break; case VK_F6: special = "f6"; break;
    case VK_F7: special = "f7"; break; case VK_F8: special = "f8"; break;
    case VK_F9: special = "f9"; break; case VK_F10: special = "f10"; break;
    case VK_F11: special = "f11"; break; case VK_F12: special = "f12"; break;
    case VK_NUMPAD0: special = "numpad0"; break; case VK_NUMPAD1: special = "numpad1"; break;
    case VK_NUMPAD2: special = "numpad2"; break; case VK_NUMPAD3: special = "numpad3"; break;
    case VK_NUMPAD4: special = "numpad4"; break; case VK_NUMPAD5: special = "numpad5"; break;
    case VK_NUMPAD6: special = "numpad6"; break; case VK_NUMPAD7: special = "numpad7"; break;
    case VK_NUMPAD8: special = "numpad8"; break; case VK_NUMPAD9: special = "numpad9"; break;
    case VK_ADD: special = "numpadadd"; break;
    case VK_SUBTRACT: special = "numpadsubtract"; break;
    case VK_MULTIPLY: special = "numpadmultiply"; break;
    case VK_DIVIDE: special = "numpaddivide"; break;
    case VK_DECIMAL: special = "numpaddecimal"; break;
    case VK_SEPARATOR: special = "numpadcomma"; break;
    default: break;
  }
  if (special) {
    tmr_app_key_event(w->app, special, down);
    return;
  }
  char layout[8] = {0};
  int have_layout = 0;
  if (vk >= 'A' && vk <= 'Z') {
    UINT ch = MapVirtualKeyW((UINT)vk, MAPVK_VK_TO_CHAR);
    char c = (char)(ch & 0x7f);
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    if (c >= 0x20 && c < 0x7f) { layout[0] = c; layout[1] = 0; have_layout = 1; }
  } else if (vk >= '0' && vk <= '9') {
    layout[0] = (char)vk; layout[1] = 0; have_layout = 1;
  } else {
    UINT ch = MapVirtualKeyW((UINT)vk, MAPVK_VK_TO_CHAR);
    if (ch >= 0x20 && ch < 0x7f) { layout[0] = (char)ch; layout[1] = 0; have_layout = 1; }
  }
  if (have_layout) tmr_app_key_event(w->app, layout, down);
  if (vk >= 'A' && vk <= 'Z') {
    char phys[2] = { (char)(vk - 'A' + 'a'), 0 };
    if (!have_layout || strcmp(layout, phys) != 0) tmr_app_key_event(w->app, phys, down);
    char code[8];
    snprintf(code, sizeof(code), "key%c", phys[0]);
    tmr_app_key_event(w->app, code, down);
  } else if (vk >= '0' && vk <= '9') {
    char code[10];
    snprintf(code, sizeof(code), "digit%c", (char)vk);
    tmr_app_key_event(w->app, code, down);
  }
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  TmrWin32 *w = (TmrWin32 *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
  if (msg == WM_NCCREATE) {
    CREATESTRUCTW *cs = (CREATESTRUCTW *)lparam;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
    return TRUE;
  }
  if (!w) return DefWindowProcW(hwnd, msg, wparam, lparam);
  switch (msg) {
    case WM_CLOSE:
      w->quit_requested = 1;
      if (w->app) w->app->quit_requested = 1;
      return 0;
    case WM_DESTROY:
      w->quit_requested = 1;
      if (w->app) w->app->quit_requested = 1;
      return 0;
    case WM_SIZE:
      if (wparam != SIZE_MINIMIZED) {
        int nw = LOWORD(lparam), nh = HIWORD(lparam);
        if (nw > 0 && nh > 0) {
          w->logical_w = nw;
          w->logical_h = nh;
          w->pending_w = nw;
          w->pending_h = nh;
          w->resize_pending = 1;
        }
      }
      return 0;
    case WM_SETFOCUS:
      if (w->app) tmr_app_focus_gain(w->app);
      return 0;
    case WM_KILLFOCUS:
      if (w->app) tmr_app_focus_lost(w->app);
      return 0;
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
      emit_key(w, wparam, lparam, 1);
      return 0;
    case WM_KEYUP: case WM_SYSKEYUP:
      emit_key(w, wparam, lparam, 0);
      return 0;
    case WM_MOUSEMOVE:
      if (w->app) tmr_app_pointer_motion(w->app, (double)GET_X_LPARAM(lparam), (double)GET_Y_LPARAM(lparam));
      return 0;
    case WM_LBUTTONDOWN: if (w->app) tmr_app_mouse_button(w->app, 0, 1); return 0;
    case WM_LBUTTONUP: if (w->app) tmr_app_mouse_button(w->app, 0, 0); return 0;
    case WM_MBUTTONDOWN: if (w->app) tmr_app_mouse_button(w->app, 1, 1); return 0;
    case WM_MBUTTONUP: if (w->app) tmr_app_mouse_button(w->app, 1, 0); return 0;
    case WM_RBUTTONDOWN: if (w->app) tmr_app_mouse_button(w->app, 2, 1); return 0;
    case WM_RBUTTONUP: if (w->app) tmr_app_mouse_button(w->app, 2, 0); return 0;
    case WM_TOUCH: {
      UINT count = LOWORD(wparam);
      TOUCHINPUT *inputs = (TOUCHINPUT *)malloc(sizeof(TOUCHINPUT) * (count ? count : 1));
      if (inputs && GetTouchInputInfo((HTOUCHINPUT)lparam, count, inputs, sizeof(TOUCHINPUT))) {
        for (UINT i = 0; i < count; i++) {
          int slot = (int)(inputs[i].dwID % 4);
          double x = inputs[i].x / 100.0, y = inputs[i].y / 100.0;
          if (inputs[i].dwFlags & TOUCHEVENTF_UP) {
            if (w->app) tmr_app_touch_event(w->app, slot, 0, 0, 0);
          } else {
            if (w->app) tmr_app_touch_event(w->app, slot, 1, x, y);
          }
        }
        CloseTouchInputHandle((HTOUCHINPUT)lparam);
      }
      free(inputs);
      return 0;
    }
    default:
      return DefWindowProcW(hwnd, msg, wparam, lparam);
  }
}

TmrWin32 *tmr_win32_create(int width, int height, const char *title,
                           const char *app_id, char *err, size_t errlen) {
  (void)app_id;
  TmrWin32 *w = (TmrWin32 *)calloc(1, sizeof(TmrWin32));
  if (!w) abort();
  w->hinstance = GetModuleHandleW(NULL);
  w->width = width > 0 ? width : 1280;
  w->height = height > 0 ? height : 720;
  w->logical_w = w->width;
  w->logical_h = w->height;

  WNDCLASSEXW wc;
  memset(&wc, 0, sizeof(wc));
  wc.cbSize = sizeof(wc);
  wc.style = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = wnd_proc;
  wc.hInstance = w->hinstance;
  wc.hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512));
  wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
  HICON app_icon_big = (HICON)LoadImageW(w->hinstance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                         GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);
  HICON app_icon_small = (HICON)LoadImageW(w->hinstance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                           GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
  if (!app_icon_big) app_icon_big = LoadIconW(w->hinstance, MAKEINTRESOURCEW(1));
  if (!app_icon_small) app_icon_small = LoadIconW(w->hinstance, MAKEINTRESOURCEW(1));
  if (!app_icon_small) app_icon_small = app_icon_big;
  if (!app_icon_big) app_icon_big = app_icon_small;
  if (app_icon_big) wc.hIcon = app_icon_big;
  if (app_icon_small) wc.hIconSm = app_icon_small;
  wc.lpszClassName = WINDOW_CLASS;
  if (!RegisterClassExW(&wc)) {
    DWORD e = GetLastError();
    if (e != ERROR_CLASS_ALREADY_EXISTS) { w32_err(err, errlen, "failed to register Win32 window class"); free(w); return NULL; }
  }
  RECT rect = {0, 0, w->width, w->height};
  AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
  wchar_t wtitle[512];
  w32_utf8_to_wide(title ? title : "TMR Game", wtitle, 512);
  w->hwnd = CreateWindowExW(0, WINDOW_CLASS, wtitle, WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                            CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top,
                            NULL, NULL, w->hinstance, w);
  if (!w->hwnd) { w32_err(err, errlen, "failed to create Win32 window"); free(w); return NULL; }
  if (app_icon_big) SendMessageW(w->hwnd, WM_SETICON, ICON_BIG, (LPARAM)app_icon_big);
  if (app_icon_small) SendMessageW(w->hwnd, WM_SETICON, ICON_SMALL, (LPARAM)app_icon_small);
  RegisterTouchWindow(w->hwnd, 0);
  ShowWindow(w->hwnd, SW_SHOW);
  UpdateWindow(w->hwnd);
  SetForegroundWindow(w->hwnd);
  SetFocus(w->hwnd);
  return w;
}

void tmr_win32_destroy(TmrWin32 *w) {
  if (!w) return;
  if (w->hwnd) DestroyWindow(w->hwnd);
  free(w);
}

void tmr_win32_set_app(TmrWin32 *w, TmrApp *app) { w->app = app; }

int tmr_win32_dispatch(TmrWin32 *w, int timeout_ms, char *err, size_t errlen) {
  (void)err; (void)errlen;
  MSG msg;
  if (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
    if (msg.message == WM_QUIT) return -1;
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
    return 0;
  }
  if (timeout_ms > 0) Sleep((DWORD)timeout_ms);
  return 0;
}

typedef struct { TmrWin32 *w; } WinSurfaceProviderData;

static int provider_create_surface(void *user, void *vk_instance, void *get_instance_proc, void **out_surface) {
  TmrWin32 *w = (TmrWin32 *)user;
  PFN_vkGetInstanceProcAddr get_proc = (PFN_vkGetInstanceProcAddr)get_instance_proc;
  PFN_vkCreateWin32SurfaceKHR create = (PFN_vkCreateWin32SurfaceKHR)get_proc((VkInstance)vk_instance, "vkCreateWin32SurfaceKHR");
  if (!create) return 0;
  VkWin32SurfaceCreateInfoKHR ci;
  memset(&ci, 0, sizeof(ci));
  ci.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
  ci.hinstance = w->hinstance;
  ci.hwnd = w->hwnd;
  VkSurfaceKHR surface = VK_NULL_HANDLE;
  VkResult r = create((VkInstance)vk_instance, &ci, NULL, &surface);
  if (r != VK_SUCCESS) return 0;
  *out_surface = (void *)(uintptr_t)surface;
  return 1;
}

void tmr_win32_surface_provider(TmrWin32 *w, TmrVkSurfaceProvider *out) {
  static const char *exts[] = {VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
  memset(out, 0, sizeof(*out));
  out->user = w;
  out->extensions = exts;
  out->extension_count = 1;
  out->create_surface = provider_create_surface;
}

int tmr_win32_width(TmrWin32 *w) { return w->logical_w; }
int tmr_win32_height(TmrWin32 *w) { return w->logical_h; }
int tmr_win32_take_resize(TmrWin32 *w, int *width, int *height) {
  if (!w->resize_pending) return 0;
  w->resize_pending = 0;
  *width = w->pending_w;
  *height = w->pending_h;
  return 1;
}
int tmr_win32_quit_requested(TmrWin32 *w) { return w->quit_requested; }

void tmr_win32_set_fullscreen(TmrWin32 *w, int fullscreen) {
  if (!w || !w->hwnd) return;
  if (fullscreen && !w->fullscreen) {
    GetWindowRect(w->hwnd, &w->saved_rect);
    w->saved_style = (DWORD)GetWindowLongPtrW(w->hwnd, GWL_STYLE);
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(w->hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    SetWindowLongPtrW(w->hwnd, GWL_STYLE, (LONG_PTR)(w->saved_style & ~WS_OVERLAPPEDWINDOW));
    SetWindowPos(w->hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                 mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                 SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    w->fullscreen = 1;
  } else if (!fullscreen && w->fullscreen) {
    SetWindowLongPtrW(w->hwnd, GWL_STYLE, (LONG_PTR)w->saved_style);
    SetWindowPos(w->hwnd, NULL, w->saved_rect.left, w->saved_rect.top,
                 w->saved_rect.right - w->saved_rect.left, w->saved_rect.bottom - w->saved_rect.top,
                 SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    w->fullscreen = 0;
    if (w->app) tmr_app_fullscreen_changed(w->app, 0);
  }
}
