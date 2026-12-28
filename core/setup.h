/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR installer (setup) mode: payload/config parsing and file installation.
 */
#ifndef TMR_SETUP_H
#define TMR_SETUP_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include "runtime.h"

#define TMR_SETUP_MAGIC "TMRSU001"
#define TMR_SETUP_FOOTER_SIZE 48
#define TMR_SETUP_MAX_EXTRAS 16

typedef struct {
  char name[256];
  uint64_t offset;
  uint64_t size;
} TmrSetupExtra;

typedef struct {
  char mode[16]; /* "game" or "bundle" */
  char studio[256];
  char name[256];
  char title[256];
  char exe[256];
  char app_id[256];
  char version[64];
  char launcher[256];
  char desktop_file[256];
  char icon_file[256];
  char comment[512];
  char generic_name[128];
  char categories[128];
  uint64_t setup_pack_offset;
  uint64_t setup_pack_size;
  uint64_t payload_offset;
  uint64_t payload_size;
  uint64_t config_offset;
  uint64_t config_size;
  uint64_t icon_offset;
  uint64_t icon_size;
  uint32_t icon_width;
  uint32_t icon_height;
  int extra_count;
  TmrSetupExtra extras[TMR_SETUP_MAX_EXTRAS];
  char self_path[4096];
  char source_dir[4096];
} TmrSetupConfig;

typedef struct {
  char rel[2048];
  char src[4096];
  uint64_t offset;
  uint64_t size;
  uint32_t mode;
  int is_dir;
} TmrSetupJob;

typedef struct TmrSetup {
  TmrSetupConfig cfg;

  /* Platform backend hooks installed by the setup entry point. */
  void *backend_ctx;
  void (*default_dir)(void *ctx, const TmrSetupConfig *cfg, char *out, size_t cap);
  const char *(*browse_folder)(void *ctx, const char *current);
  void (*create_shortcuts)(void *ctx, struct TmrSetup *setup, int desktop, int menu);
  void (*launch)(void *ctx, struct TmrSetup *setup, const char *dest);
  void (*open_folder)(void *ctx, const char *dest);
  void (*window)(void *ctx, const char *action);
  int (*is_maximized)(void *ctx);
  const char *(*take_text)(void *ctx);
  const char *(*uninstall)(void *ctx, struct TmrSetup *setup, const char *dest);

  int silent;
  int uninstall_flag;
  int shortcut_desktop;
  int shortcut_menu;
  char dest_override[4096];

  /* Install state */
  int install_started;
  int install_done;
  int install_ok;
  int stage; /* 0 idle, 1 copying, 2 finalizing, 3 done, 4 failed */
  TmrSetupJob *jobs;
  int job_count;
  int job_cap;
  int job_index;
  uint64_t total_bytes;
  uint64_t copied_bytes;
  FILE *self_fp;
  FILE *cur_in;
  FILE *cur_out;
  uint64_t cur_job_copied;
  char temp[4096];
  char dest[4096];
  int percent;
  char status[256];
  char error[512];
  int used_desktop;
  int used_menu;

  /* Optional setup icon decoded to raw RGBA8 by TMG at export time. */
  unsigned char *icon_rgba;
  size_t icon_rgba_size;

  /* Scratch buffer for setup.info() results. */
  char info_buf[4096];
} TmrSetup;

int tmr_setup_load(const char *self_path, TmrSetup *s, char *err, size_t errlen);
void tmr_setup_free(TmrSetup *s);
void tmr_setup_parse_args(TmrSetup *s, int argc, char **argv);
void tmr_setup_default_dest(const TmrSetup *s, char *out, size_t cap);
int tmr_setup_install_start(TmrSetup *s, const char *dest, int desktop, int menu);
void tmr_setup_install_step(TmrSetup *s, TmrSetupStep *out);
int tmr_setup_run_silent(TmrSetup *s, char *err, size_t errlen);
int tmr_setup_uninstall(TmrSetup *s, const char *dest, char *err, size_t errlen);
void tmr_setup_remove_tree_path(const char *path);
int tmr_setup_load_pack(TmrSetup *s, uint8_t **out_data, size_t *out_size, char *err, size_t errlen);
int tmr_setup_load_icon(TmrSetup *s, char *err, size_t errlen);
void tmr_setup_attach_engine(TmrApp *app, TmrSetup *s);
void tmr_setup_set_error(TmrSetup *s, const char *fmt, ...);

#endif
