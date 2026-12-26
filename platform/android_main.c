/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR Android runtime entry point — NativeActivity + Vulkan (dynamic) + AAudio.
 */
#define VK_NO_PROTOTYPES
#include <android_native_app_glue.h>
#include <android/native_window.h>
#include <android/asset_manager.h>
#include <android/input.h>
#include <android/keycodes.h>
#include <android/looper.h>
#include <android/window.h>
#include <android/native_activity.h>
#include <jni.h>
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_android.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ctype.h>
#include "runtime.h"

typedef struct TmrAndroid {
  struct android_app *state;
  TmrApp *app;
  TmrVk *vk;
  ANativeWindow *window;
  int quit;
  int focused;
  int resize_pending;
  int logical_w, logical_h;
  int32_t touch_ids[4];
  int started_vm;
  int key_state[256];
  JNIEnv *jni_env;
} TmrAndroid;

static double android_now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

static int32_t android_unicode_char(TmrAndroid *a, AInputEvent *event, int keycode, int meta) {
  if (!a->state || !a->state->activity || !a->state->activity->vm) return -1;
  if (!a->jni_env) {
    JavaVM *vm = a->state->activity->vm;
    if ((*vm)->GetEnv(vm, (void **)&a->jni_env, JNI_VERSION_1_6) != JNI_OK) {
      if ((*vm)->AttachCurrentThread(vm, (void **)&a->jni_env, NULL) != JNI_OK) { a->jni_env = NULL; return -1; }
    }
  }
  JNIEnv *env = a->jni_env;
  jclass kcm = (*env)->FindClass(env, "android/view/KeyCharacterMap");
  if (!kcm) { (*env)->ExceptionClear(env); return -1; }
  jmethodID load = (*env)->GetStaticMethodID(env, kcm, "load", "(I)Landroid/view/KeyCharacterMap;");
  jmethodID get = (*env)->GetMethodID(env, kcm, "get", "(II)C");
  if (!load || !get) { (*env)->ExceptionClear(env); (*env)->DeleteLocalRef(env, kcm); return -1; }
  int32_t device_id = AInputEvent_getDeviceId(event);
  jobject map = (*env)->CallStaticObjectMethod(env, kcm, load, device_id);
  int32_t result = -1;
  if (map) {
    result = (int32_t)(*env)->CallIntMethod(env, map, get, keycode, meta);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); result = -1; }
    (*env)->DeleteLocalRef(env, map);
  } else {
    (*env)->ExceptionClear(env);
  }
  (*env)->DeleteLocalRef(env, kcm);
  return result;
}

static void emit_key(TmrAndroid *a, AInputEvent *event, int keycode, int meta, int down) {
  if (!a->app) return;
  const char *name = NULL;
  char buf[16] = {0};
  switch (keycode) {
    case AKEYCODE_DPAD_LEFT: name = "arrowleft"; break;
    case AKEYCODE_DPAD_RIGHT: name = "arrowright"; break;
    case AKEYCODE_DPAD_UP: name = "arrowup"; break;
    case AKEYCODE_DPAD_DOWN: name = "arrowdown"; break;
    case AKEYCODE_ENTER: case AKEYCODE_NUMPAD_ENTER: name = keycode == AKEYCODE_NUMPAD_ENTER ? "numpadenter" : "enter"; break;
    case AKEYCODE_ESCAPE: name = "escape"; break;
    case AKEYCODE_SPACE: name = " "; break;
    case AKEYCODE_TAB: name = "tab"; break;
    case AKEYCODE_DEL: name = "backspace"; break;
    case AKEYCODE_FORWARD_DEL: name = "delete"; break;
    case AKEYCODE_MOVE_HOME: name = "home"; break;
    case AKEYCODE_MOVE_END: name = "end"; break;
    case AKEYCODE_PAGE_UP: name = "pageup"; break;
    case AKEYCODE_PAGE_DOWN: name = "pagedown"; break;
    case AKEYCODE_INSERT: name = "insert"; break;
    case AKEYCODE_SHIFT_LEFT: case AKEYCODE_SHIFT_RIGHT: name = "shift"; break;
    case AKEYCODE_CTRL_LEFT: case AKEYCODE_CTRL_RIGHT: name = "control"; break;
    case AKEYCODE_ALT_LEFT: case AKEYCODE_ALT_RIGHT: name = "alt"; break;
    case AKEYCODE_META_LEFT: case AKEYCODE_META_RIGHT: name = "meta"; break;
    case AKEYCODE_CAPS_LOCK: name = "capslock"; break;
    case AKEYCODE_NUM_LOCK: name = "numlock"; break;
    case AKEYCODE_SCROLL_LOCK: name = "scrolllock"; break;
    case AKEYCODE_BREAK: name = "pause"; break;
    case AKEYCODE_SYSRQ: name = "printscreen"; break;
    case AKEYCODE_F1: name = "f1"; break; case AKEYCODE_F2: name = "f2"; break;
    case AKEYCODE_F3: name = "f3"; break; case AKEYCODE_F4: name = "f4"; break;
    case AKEYCODE_F5: name = "f5"; break; case AKEYCODE_F6: name = "f6"; break;
    case AKEYCODE_F7: name = "f7"; break; case AKEYCODE_F8: name = "f8"; break;
    case AKEYCODE_F9: name = "f9"; break; case AKEYCODE_F10: name = "f10"; break;
    case AKEYCODE_F11: name = "f11"; break; case AKEYCODE_F12: name = "f12"; break;
    case AKEYCODE_NUMPAD_0: name = "numpad0"; break; case AKEYCODE_NUMPAD_1: name = "numpad1"; break;
    case AKEYCODE_NUMPAD_2: name = "numpad2"; break; case AKEYCODE_NUMPAD_3: name = "numpad3"; break;
    case AKEYCODE_NUMPAD_4: name = "numpad4"; break; case AKEYCODE_NUMPAD_5: name = "numpad5"; break;
    case AKEYCODE_NUMPAD_6: name = "numpad6"; break; case AKEYCODE_NUMPAD_7: name = "numpad7"; break;
    case AKEYCODE_NUMPAD_8: name = "numpad8"; break; case AKEYCODE_NUMPAD_9: name = "numpad9"; break;
    case AKEYCODE_NUMPAD_ADD: name = "numpadadd"; break;
    case AKEYCODE_NUMPAD_SUBTRACT: name = "numpadsubtract"; break;
    case AKEYCODE_NUMPAD_MULTIPLY: name = "numpadmultiply"; break;
    case AKEYCODE_NUMPAD_DIVIDE: name = "numpaddivide"; break;
    case AKEYCODE_NUMPAD_DOT: name = "numpaddecimal"; break;
    case AKEYCODE_NUMPAD_EQUALS: name = "numpadequal"; break;
    case AKEYCODE_NUMPAD_COMMA: name = "numpadcomma"; break;
    case AKEYCODE_NUMPAD_LEFT_PAREN: name = "numpadparenleft"; break;
    case AKEYCODE_NUMPAD_RIGHT_PAREN: name = "numpadparenright"; break;
    default: break;
  }
  if (name) { tmr_app_key_event(a->app, name, down); return; }
  char layout[8] = {0};
  int have_layout = 0;
  int32_t uc = android_unicode_char(a, event, keycode, meta);
  if (uc >= 0x20 && uc < 0x7f) {
    layout[0] = (char)tolower((unsigned char)uc);
    layout[1] = 0;
    have_layout = 1;
  } else if (uc >= 0x80 && uc <= 0x10ffff) {
    int n = 0;
    if (uc < 0x800) {
      layout[n++] = (char)(0xc0 | (uc >> 6));
      layout[n++] = (char)(0x80 | (uc & 0x3f));
    } else if (uc < 0x10000) {
      layout[n++] = (char)(0xe0 | (uc >> 12));
      layout[n++] = (char)(0x80 | ((uc >> 6) & 0x3f));
      layout[n++] = (char)(0x80 | (uc & 0x3f));
    } else {
      layout[n++] = (char)(0xf0 | (uc >> 18));
      layout[n++] = (char)(0x80 | ((uc >> 12) & 0x3f));
      layout[n++] = (char)(0x80 | ((uc >> 6) & 0x3f));
      layout[n++] = (char)(0x80 | (uc & 0x3f));
    }
    layout[n] = 0;
    have_layout = 1;
  }
  if (have_layout) tmr_app_key_event(a->app, layout, down);
  if (keycode >= AKEYCODE_A && keycode <= AKEYCODE_Z) {
    buf[0] = (char)('a' + (keycode - AKEYCODE_A));
    buf[1] = 0;
    if (!have_layout || strcmp(layout, buf) != 0) tmr_app_key_event(a->app, buf, down);
  } else if (keycode >= AKEYCODE_0 && keycode <= AKEYCODE_9) {
    buf[0] = (char)('0' + (keycode - AKEYCODE_0));
    buf[1] = 0;
    if (!have_layout || strcmp(layout, buf) != 0) tmr_app_key_event(a->app, buf, down);
  }
}

static int32_t find_touch_slot(TmrAndroid *a, int32_t id, int allocate) {
  for (int i = 0; i < 4; i++) if (a->touch_ids[i] == id) return i;
  if (allocate) {
    for (int i = 0; i < 4; i++) if (a->touch_ids[i] == -1) { a->touch_ids[i] = id; return i; }
  }
  return -1;
}

static int32_t handle_input(struct android_app *state, AInputEvent *event) {
  TmrAndroid *a = (TmrAndroid *)state->userData;
  if (!a || !a->app) return 0;
  int32_t type = AInputEvent_getType(event);
  if (type == AINPUT_EVENT_TYPE_KEY) {
    int32_t action = AKeyEvent_getAction(event);
    int32_t keycode = AKeyEvent_getKeyCode(event);
    int32_t meta = AKeyEvent_getMetaState(event);
    int32_t down = action == AKEY_EVENT_ACTION_DOWN || action == AKEY_EVENT_ACTION_MULTIPLE;
    if (keycode >= 0 && keycode < 256) a->key_state[keycode] = down;
    emit_key(a, event, keycode, meta, down);
    if (keycode == AKEYCODE_VOLUME_UP || keycode == AKEYCODE_VOLUME_DOWN) return 0;
    if (keycode == AKEYCODE_BACK && down) {
      // Match the browser Escape key for Back.
    }
    return 1;
  }
  if (type == AINPUT_EVENT_TYPE_MOTION) {
    int32_t source = AInputEvent_getSource(event);
    int32_t action = AMotionEvent_getAction(event);
    int32_t masked = action & AMOTION_EVENT_ACTION_MASK;
    size_t count = AMotionEvent_getPointerCount(event);
    if ((source & AINPUT_SOURCE_MOUSE) == AINPUT_SOURCE_MOUSE) {
      if (count > 0) {
        double x = AMotionEvent_getX(event, 0), y = AMotionEvent_getY(event, 0);
        tmr_app_pointer_motion(a->app, x, y);
      }
      if (masked == AMOTION_EVENT_ACTION_DOWN || masked == AMOTION_EVENT_ACTION_POINTER_DOWN) {
        int32_t btn = AMotionEvent_getButtonState(event);
        if (btn & AMOTION_EVENT_BUTTON_PRIMARY) tmr_app_mouse_button(a->app, 0, 1);
        if (btn & AMOTION_EVENT_BUTTON_TERTIARY) tmr_app_mouse_button(a->app, 1, 1);
        if (btn & AMOTION_EVENT_BUTTON_SECONDARY) tmr_app_mouse_button(a->app, 2, 1);
      } else if (masked == AMOTION_EVENT_ACTION_UP || masked == AMOTION_EVENT_ACTION_POINTER_UP) {
        int32_t btn = AMotionEvent_getButtonState(event);
        if (!(btn & AMOTION_EVENT_BUTTON_PRIMARY)) tmr_app_mouse_button(a->app, 0, 0);
        if (!(btn & AMOTION_EVENT_BUTTON_TERTIARY)) tmr_app_mouse_button(a->app, 1, 0);
        if (!(btn & AMOTION_EVENT_BUTTON_SECONDARY)) tmr_app_mouse_button(a->app, 2, 0);
      }
      return 1;
    }
    if (masked == AMOTION_EVENT_ACTION_DOWN || masked == AMOTION_EVENT_ACTION_POINTER_DOWN) {
      size_t idx = (masked == AMOTION_EVENT_ACTION_POINTER_DOWN)
        ? (size_t)((action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT) : 0;
      int32_t id = AMotionEvent_getPointerId(event, idx);
      int32_t slot = find_touch_slot(a, id, 1);
      if (slot >= 0) tmr_app_touch_event(a->app, slot, 1, AMotionEvent_getX(event, idx), AMotionEvent_getY(event, idx));
    } else if (masked == AMOTION_EVENT_ACTION_UP || masked == AMOTION_EVENT_ACTION_POINTER_UP) {
      size_t idx = (masked == AMOTION_EVENT_ACTION_POINTER_UP)
        ? (size_t)((action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT) : 0;
      int32_t id = AMotionEvent_getPointerId(event, idx);
      int32_t slot = find_touch_slot(a, id, 0);
      if (slot >= 0) { tmr_app_touch_event(a->app, slot, 0, 0, 0); a->touch_ids[slot] = -1; }
    } else if (masked == AMOTION_EVENT_ACTION_MOVE) {
      for (size_t i = 0; i < count; i++) {
        int32_t id = AMotionEvent_getPointerId(event, i);
        int32_t slot = find_touch_slot(a, id, 1);
        if (slot >= 0) tmr_app_touch_event(a->app, slot, 1, AMotionEvent_getX(event, i), AMotionEvent_getY(event, i));
      }
    } else if (masked == AMOTION_EVENT_ACTION_CANCEL) {
      for (int i = 0; i < 4; i++) {
        if (a->touch_ids[i] != -1) { tmr_app_touch_event(a->app, i, 0, 0, 0); a->touch_ids[i] = -1; }
      }
    }
    return 1;
  }
  return 0;
}

static int provider_create_surface(void *user, void *vk_instance, void *get_instance_proc, void **out_surface) {
  TmrAndroid *a = (TmrAndroid *)user;
  PFN_vkGetInstanceProcAddr get_proc = (PFN_vkGetInstanceProcAddr)get_instance_proc;
  PFN_vkCreateAndroidSurfaceKHR create = (PFN_vkCreateAndroidSurfaceKHR)get_proc((VkInstance)vk_instance, "vkCreateAndroidSurfaceKHR");
  if (!create || !a->window) return 0;
  VkAndroidSurfaceCreateInfoKHR ci;
  memset(&ci, 0, sizeof(ci));
  ci.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
  ci.window = a->window;
  VkSurfaceKHR surface = VK_NULL_HANDLE;
  if (create((VkInstance)vk_instance, &ci, NULL, &surface) != VK_SUCCESS) return 0;
  *out_surface = (void *)(uintptr_t)surface;
  return 1;
}

static void android_surface_provider(TmrAndroid *a, TmrVkSurfaceProvider *out) {
  static const char *exts[] = {VK_KHR_ANDROID_SURFACE_EXTENSION_NAME};
  memset(out, 0, sizeof(*out));
  out->user = a;
  out->extensions = exts;
  out->extension_count = 1;
  out->create_surface = provider_create_surface;
}

static void platform_fullscreen_hook(void *ctx, int fullscreen) {
  TmrAndroid *a = (TmrAndroid *)ctx;
  if (a && a->state && a->state->activity) {
    if (fullscreen) ANativeActivity_setWindowFlags(a->state->activity, AWINDOW_FLAG_FULLSCREEN, 0);
    else ANativeActivity_setWindowFlags(a->state->activity, 0, AWINDOW_FLAG_FULLSCREEN);
  }
}

static void create_renderer(TmrAndroid *a, char *err, size_t errlen) {
  if (!a->window || a->vk) return;
  a->logical_w = ANativeWindow_getWidth(a->window);
  a->logical_h = ANativeWindow_getHeight(a->window);
  if (a->logical_w <= 0) a->logical_w = a->app->cfg_width;
  if (a->logical_h <= 0) a->logical_h = a->app->cfg_height;
  TmrVkSurfaceProvider provider;
  android_surface_provider(a, &provider);
  a->vk = tmr_vk_create(&provider, a->logical_w, a->logical_h, err, errlen);
  if (!a->vk) {
    fprintf(stderr, "TMR Vulkan error: %s\n", err);
    return;
  }
  a->app->vk = a->vk;
  a->app->logical_width = a->logical_w;
  a->app->logical_height = a->logical_h;
  a->app->canvas_width = tmr_vk_width(a->vk);
  a->app->canvas_height = tmr_vk_height(a->vk);
  a->app->vm->canvas_width = a->app->canvas_width;
  a->app->vm->canvas_height = a->app->canvas_height;
}

static void destroy_renderer(TmrAndroid *a) {
  if (a->vk) {
    tmr_vk_destroy(a->vk);
    a->vk = NULL;
    a->app->vk = NULL;
  }
}

static void handle_cmd(struct android_app *state, int32_t cmd) {
  TmrAndroid *a = (TmrAndroid *)state->userData;
  char err[512] = {0};
  switch (cmd) {
    case APP_CMD_INIT_WINDOW:
      a->window = state->window;
      if (a->window && state->activity->sdkVersion >= 26) {
        ANativeActivity_setWindowFlags(state->activity, AWINDOW_FLAG_FULLSCREEN, 0);
      }
      create_renderer(a, err, sizeof(err));
      if (a->vk && !a->started_vm) {
        a->app->platform_ctx = a;
        a->app->platform_set_fullscreen = platform_fullscreen_hook;
        if (!a->app->mixer) a->app->mixer = tmr_mixer_create(a->app, err, sizeof(err));
        if (!vm_start(a->app->vm, err, sizeof(err))) {
          fprintf(stderr, "TMR runtime error: %s\n", err);
          a->quit = 1;
          break;
        }
        a->started_vm = 1;
      }
      break;
    case APP_CMD_TERM_WINDOW:
      destroy_renderer(a);
      a->window = NULL;
      break;
    case APP_CMD_GAINED_FOCUS:
      a->focused = 1;
      if (a->app) tmr_app_focus_gain(a->app);
      if (a->app && a->app->mixer) tmr_mixer_resume(a->app->mixer);
      break;
    case APP_CMD_LOST_FOCUS:
      a->focused = 0;
      if (a->app) tmr_app_focus_lost(a->app);
      break;
    case APP_CMD_PAUSE:
      if (a->app && a->app->mixer) tmr_mixer_pause(a->app->mixer);
      break;
    case APP_CMD_RESUME:
      if (a->app && a->app->mixer && a->focused) tmr_mixer_resume(a->app->mixer);
      break;
    case APP_CMD_WINDOW_RESIZED:
    case APP_CMD_CONFIG_CHANGED:
      if (a->window) {
        int nw = ANativeWindow_getWidth(a->window), nh = ANativeWindow_getHeight(a->window);
        if (nw > 0 && nh > 0) { a->logical_w = nw; a->logical_h = nh; a->resize_pending = 1; }
      }
      break;
    case APP_CMD_DESTROY:
      a->quit = 1;
      break;
    default:
      break;
  }
}

void android_main(struct android_app *state) {
  TmrAndroid a;
  memset(&a, 0, sizeof(a));
  for (int i = 0; i < 4; i++) a.touch_ids[i] = -1;
  a.state = state;
  state->userData = &a;
  state->onAppCmd = handle_cmd;
  state->onInputEvent = handle_input;

  char err[512] = {0};
  AAssetManager *mgr = state->activity->assetManager;
  AAsset *asset = AAssetManager_open(mgr, "game.tmpk", AASSET_MODE_BUFFER);
  if (!asset) {
    fprintf(stderr, "TMR load error: assets/game.tmpk is missing from the APK\n");
    return;
  }
  off_t size = AAsset_getLength(asset);
  uint8_t *buf = (uint8_t *)malloc((size_t)size ? (size_t)size : 1);
  if (!buf) abort();
  int read = AAsset_read(asset, buf, (size_t)size);
  AAsset_close(asset);
  if (read != (int)size) {
    fprintf(stderr, "TMR load error: could not read assets/game.tmpk\n");
    free(buf);
    return;
  }
  TmrPack pack;
  memset(&pack, 0, sizeof(pack));
  int ok = tmr_pack_load(buf, (size_t)size, &pack, err, sizeof(err));
  free(buf);
  if (!ok) {
    fprintf(stderr, "TMR load error: %s\n", err);
    return;
  }
  TmrApp *app = tmr_app_create(&pack, err, sizeof(err));
  if (!app) {
    fprintf(stderr, "TMR init error: %s\n", err);
    return;
  }
  a.app = app;

  double start = android_now_ms();
  double last = start, accum = 0;
  app->start_ms = start;
  char run_err[512] = {0};

  while (!a.quit && !state->destroyRequested) {
    int events;
    struct android_poll_source *source;
    int timeout = (a.vk && a.started_vm) ? 1 : -1;
    while (ALooper_pollOnce(timeout, NULL, &events, (void **)&source) >= 0) {
      if (source) source->process(state, source);
      if (state->destroyRequested) { a.quit = 1; break; }
      if (a.vk && a.started_vm) break;
      timeout = (a.vk && a.started_vm) ? 1 : -1;
    }
    if (a.quit || state->destroyRequested) break;
    if (!a.vk || !a.started_vm) continue;
    if (a.resize_pending && a.window) {
      a.resize_pending = 0;
      tmr_vk_set_size(a.vk, a.logical_w, a.logical_h);
      app->logical_width = a.logical_w;
      app->logical_height = a.logical_h;
    }
    double now = android_now_ms();
    double elapsed = (now - last) / 1000.0;
    if (elapsed > 0.25) elapsed = 0.25;
    if (elapsed < 0) elapsed = 0;
    last = now;
    int vw = tmr_vk_width(a.vk), vh = tmr_vk_height(a.vk);
    if (vw > 0 && vh > 0) {
      app->canvas_width = vw; app->canvas_height = vh;
      app->vm->canvas_width = vw; app->vm->canvas_height = vh;
    }
    double vm_now = now - start;
    app->vm->now_ms = vm_now;
    if (!vm_step(app->vm, vm_now, run_err, sizeof(run_err))) {
      fprintf(stderr, "TMR runtime error: %s\n", run_err);
      a.quit = 1;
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
            fprintf(stderr, "TMR runtime error: %s\n", run_err);
            a.quit = 1;
            break;
          }
        }
        if (tmr_value_is_function(app->vm->game_draw)) {
          Value result = tmr_null();
          if (!vm_call_value(app->vm, app->vm->game_draw, NULL, 0, &result, run_err, sizeof(run_err))) {
            fprintf(stderr, "TMR runtime error: %s\n", run_err);
            a.quit = 1;
            break;
          }
        }
      }
      accum -= step;
      steps++;
    }
    if (a.quit) break;
    if (steps > 0) {
      TmrTextureResolve resolve;
      resolve.user = app;
      resolve.resolve = tmr_app_resolve_texture;
      int rr = tmr_vk_render(a.vk, app->draw_list, app->draw_count, &resolve, run_err, sizeof(run_err));
      if (rr < 0) {
        fprintf(stderr, "TMR Vulkan error: %s\n", run_err);
        break;
      }
      if (rr == 1) app->presented_frames++;
    }
  }
  destroy_renderer(&a);
  tmr_app_destroy(app);
  if (a.jni_env && state->activity && state->activity->vm) (*state->activity->vm)->DetachCurrentThread(state->activity->vm);
}
