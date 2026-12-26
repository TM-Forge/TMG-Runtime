/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TMR_VK_H
#define TMR_VK_H
#include <stdint.h>
#include <stddef.h>

typedef struct TmrQuad {
  const char *texture; /* NULL = solid white (rect / fallback box) */
  double x, y, w, h;
  double u0, v0, u1, v1;
  double rotation, scale, alpha;
  double r, g, b, a;
} TmrQuad;

typedef struct TmrTextureResolve {
  void *user;
  /* Return 1 if the texture exists and provide RGBA8 data. */
  int (*resolve)(void *user, const char *path, const uint8_t **rgba, int *width, int *height, int *linear);
} TmrTextureResolve;

typedef struct {
  void *user;
  const char **extensions;
  uint32_t extension_count;
  int (*create_surface)(void *user, void *vk_instance, void *get_instance_proc, void **out_surface);
} TmrVkSurfaceProvider;

typedef struct TmrVk TmrVk;

TmrVk *tmr_vk_create(const TmrVkSurfaceProvider *provider, int width, int height, char *err, size_t errlen);
void tmr_vk_destroy(TmrVk *vk);
void tmr_vk_set_size(TmrVk *vk, int width, int height);
int tmr_vk_width(TmrVk *vk);
int tmr_vk_height(TmrVk *vk);
/* Render a frame of instanced quads; returns 1 on success, 0 if skipped (out
 * of date), -1 on fatal error. */
int tmr_vk_render(TmrVk *vk, const TmrQuad *quads, int quad_count, const TmrTextureResolve *resolver, char *err, size_t errlen);
/* Optional readback of the last rendered frame (for screenshot tests). */
int tmr_vk_readback(TmrVk *vk, uint8_t *rgba, int width, int height, char *err, size_t errlen);

#endif
