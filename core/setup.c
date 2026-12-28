/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR installer (setup) mode: reads the TMRSU001 footer/config appended to the
 * setup executable and installs either an embedded game payload or the bundle
 * directory the installer sits in. The UI itself is the TME/TSL setup pack
 * rendered by the same TMR runtime as games.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>
#include <errno.h>
#include <time.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#endif
#include "setup.h"

#ifdef _WIN32
static const char PATH_SEP = '\\';
#else
static const char PATH_SEP = '/';
#endif

static void set_err(char *err, size_t errlen, const char *msg) {
  if (err && errlen) snprintf(err, errlen, "%s", msg ? msg : "");
}

void tmr_setup_set_error(TmrSetup *s, const char *fmt, ...) {
  if (!s) return;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(s->error, sizeof(s->error), fmt, ap);
  va_end(ap);
}

static uint64_t rd64(const unsigned char *p) {
  uint64_t v = 0;
  for (int i = 7; i >= 0; i--) v = (v << 8) | p[i];
  return v;
}

static void trim_value(char *v) {
  size_t n = strlen(v);
  while (n > 0 && (v[n - 1] == '\r' || v[n - 1] == '\n' || v[n - 1] == ' ' || v[n - 1] == '\t')) v[--n] = 0;
  char *p = v;
  while (*p == ' ' || *p == '\t') p++;
  if (p != v) memmove(v, p, strlen(p) + 1);
}

static void path_join(char *out, size_t cap, const char *a, const char *b) {
  if (!out || cap == 0) return;
  if (!a || !*a) { snprintf(out, cap, "%s", b ? b : ""); return; }
  if (!b || !*b) { snprintf(out, cap, "%s", a); return; }
  size_t len = strlen(a);
  if (a[len - 1] == '/' || a[len - 1] == '\\') snprintf(out, cap, "%s%s", a, b);
  else snprintf(out, cap, "%s%c%s", a, PATH_SEP, b);
  out[cap - 1] = 0;
}

static void path_dirname(const char *path, char *out, size_t cap) {
  if (!out || cap == 0) return;
  snprintf(out, cap, "%s", path ? path : "");
  size_t n = strlen(out);
  while (n > 1 && (out[n - 1] == '/' || out[n - 1] == '\\')) out[--n] = 0;
  char *slash = NULL;
  for (char *p = out; *p; p++) if (*p == '/' || *p == '\\') slash = p;
  if (!slash) { snprintf(out, cap, "."); return; }
  if (slash == out) { slash[1] = 0; return; }
#ifdef _WIN32
  if (slash == out + 2 && out[1] == ':') { slash[1] = 0; return; }
#endif
  *slash = 0;
}

static const char *path_basename(const char *path) {
  if (!path) return "";
  const char *base = path;
  for (const char *p = path; *p; p++) if (*p == '/' || *p == '\\') base = p + 1;
  return base;
}

#ifdef _WIN32
static void utf8_to_wide(const char *in, wchar_t *out, int count) {
  if (!out || count <= 0) return;
  out[0] = 0;
  if (!in) return;
  MultiByteToWideChar(CP_UTF8, 0, in, -1, out, count);
}

static void wide_to_utf8(const wchar_t *in, char *out, int count) {
  if (!out || count <= 0) return;
  out[0] = 0;
  if (!in) return;
  WideCharToMultiByte(CP_UTF8, 0, in, -1, out, count, NULL, NULL);
}

static FILE *setup_fopen(const char *path, const char *mode) {
  wchar_t wpath[4096], wmode[16];
  utf8_to_wide(path, wpath, 4096);
  utf8_to_wide(mode, wmode, 16);
  return _wfopen(wpath, wmode);
}

static int setup_is_sep(char c) { return c == '/' || c == '\\'; }

static int setup_path_equal(const char *a, const char *b) {
  wchar_t wa[4096], wb[4096];
  utf8_to_wide(a, wa, 4096);
  utf8_to_wide(b, wb, 4096);
  return _wcsicmp(wa, wb) == 0;
}
#else
static FILE *setup_fopen(const char *path, const char *mode) { return fopen(path, mode); }
static int setup_is_sep(char c) { return c == '/'; }
static int setup_path_equal(const char *a, const char *b) { return strcmp(a, b) == 0; }
#endif

static int setup_file_exists(const char *path) {
  if (!path || !*path) return 0;
#ifdef _WIN32
  wchar_t wpath[4096];
  utf8_to_wide(path, wpath, 4096);
  DWORD attr = GetFileAttributesW(wpath);
  return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
#else
  struct stat st;
  return lstat(path, &st) == 0 && !S_ISDIR(st.st_mode);
#endif
}

static int setup_copy_file(const char *from, const char *to) {
  if (!from || !to || !*from || !*to) return 0;
  FILE *in = setup_fopen(from, "rb");
  if (!in) return 0;
  FILE *out = setup_fopen(to, "wb");
  if (!out) { fclose(in); return 0; }
  unsigned char buf[65536];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
    if (fwrite(buf, 1, n, out) != n) { fclose(in); fclose(out); return 0; }
  }
  int ok = !ferror(in);
  fclose(in);
  if (fclose(out) != 0) ok = 0;
  return ok;
}

static int setup_mkdir_one(const char *path) {
#ifdef _WIN32
  wchar_t wpath[4096];
  utf8_to_wide(path, wpath, 4096);
  if (CreateDirectoryW(wpath, NULL)) return 1;
  DWORD e = GetLastError();
  return e == ERROR_ALREADY_EXISTS;
#else
  if (mkdir(path, 0755) == 0) return 1;
  return errno == EEXIST;
#endif
}

static int setup_mkdir_p(const char *path) {
  if (!path || !*path) return 0;
  char buf[4096];
  snprintf(buf, sizeof(buf), "%s", path);
  size_t n = strlen(buf);
  while (n > 1 && setup_is_sep(buf[n - 1])) buf[--n] = 0;
  for (size_t i = 1; i <= n; i++) {
    if (i == n || setup_is_sep(buf[i])) {
      char saved = buf[i];
      buf[i] = 0;
      if (buf[0] && !(strlen(buf) == 2 && buf[1] == ':')) {
        if (!setup_mkdir_one(buf)) return 0;
      }
      buf[i] = saved;
    }
  }
  return 1;
}

static void setup_remove_tree(const char *path) {
  if (!path || !*path) return;
#ifdef _WIN32
  wchar_t wpath[4096];
  utf8_to_wide(path, wpath, 4096);
  DWORD attr = GetFileAttributesW(wpath);
  if (attr == INVALID_FILE_ATTRIBUTES) return;
  if (!(attr & FILE_ATTRIBUTE_DIRECTORY)) {
    SetFileAttributesW(wpath, FILE_ATTRIBUTE_NORMAL);
    DeleteFileW(wpath);
    return;
  }
  wchar_t pattern[4096];
  _snwprintf(pattern, 4096, L"%ls\\*", wpath);
  pattern[4095] = 0;
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW(pattern, &fd);
  if (h != INVALID_HANDLE_VALUE) {
    do {
      if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
      wchar_t child[4096];
      _snwprintf(child, 4096, L"%ls\\%ls", wpath, fd.cFileName);
      child[4095] = 0;
      char utf8[4096];
      wide_to_utf8(child, utf8, 4096);
      setup_remove_tree(utf8);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
  }
  RemoveDirectoryW(wpath);
#else
  struct stat st;
  if (lstat(path, &st) != 0) return;
  if (!S_ISDIR(st.st_mode)) { unlink(path); return; }
  DIR *d = opendir(path);
  if (d) {
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
      if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
      char child[4096];
      path_join(child, sizeof(child), path, ent->d_name);
      setup_remove_tree(child);
    }
    closedir(d);
  }
  rmdir(path);
#endif
}

static int setup_move_path(const char *from, const char *to) {
  setup_remove_tree(to);
#ifdef _WIN32
  wchar_t wf[4096], wt[4096];
  utf8_to_wide(from, wf, 4096);
  utf8_to_wide(to, wt, 4096);
  return MoveFileExW(wf, wt, MOVEFILE_REPLACE_EXISTING) != 0;
#else
  return rename(from, to) == 0;
#endif
}

static void setup_chmod_path(const char *path, uint32_t mode) {
#ifndef _WIN32
  if (mode) chmod(path, (mode_t)mode);
#else
  (void)path; (void)mode;
#endif
}

static unsigned long setup_pid(void) {
#ifdef _WIN32
  return (unsigned long)GetCurrentProcessId();
#else
  return (unsigned long)getpid();
#endif
}

static int setup_add_job(TmrSetup *s, const TmrSetupJob *job) {
  if (s->job_count >= s->job_cap) {
    int cap = s->job_cap ? s->job_cap * 2 : 64;
    TmrSetupJob *jobs = (TmrSetupJob *)realloc(s->jobs, (size_t)cap * sizeof(TmrSetupJob));
    if (!jobs) return 0;
    s->jobs = jobs;
    s->job_cap = cap;
  }
  s->jobs[s->job_count++] = *job;
  return 1;
}

static int setup_scan_dir(TmrSetup *s, const char *abs_dir, const char *rel_dir) {
#ifdef _WIN32
  wchar_t wdir[4096];
  utf8_to_wide(abs_dir, wdir, 4096);
  wchar_t pattern[4096];
  _snwprintf(pattern, 4096, L"%ls\\*", wdir);
  pattern[4095] = 0;
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW(pattern, &fd);
  if (h == INVALID_HANDLE_VALUE) return 1;
  do {
    if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
    char name[2048];
    wide_to_utf8(fd.cFileName, name, sizeof(name));
    char rel[2048], abs[4096];
    path_join(rel, sizeof(rel), rel_dir, name);
    path_join(abs, sizeof(abs), abs_dir, name);
    if (setup_path_equal(abs, s->cfg.self_path)) continue;
    TmrSetupJob job;
    memset(&job, 0, sizeof(job));
    snprintf(job.rel, sizeof(job.rel), "%s", rel);
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
      job.is_dir = 1;
      if (!setup_add_job(s, &job)) return 0;
      if (!setup_scan_dir(s, abs, rel)) return 0;
    } else {
      snprintf(job.src, sizeof(job.src), "%s", abs);
      job.size = ((uint64_t)fd.nFileSizeHigh << 32) | (uint64_t)fd.nFileSizeLow;
      job.mode = 0644;
      if (!setup_add_job(s, &job)) return 0;
    }
  } while (FindNextFileW(h, &fd));
  FindClose(h);
  return 1;
#else
  DIR *d = opendir(abs_dir);
  if (!d) return 0;
  struct dirent *ent;
  int ok = 1;
  while ((ent = readdir(d)) != NULL) {
    if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
    char rel[2048], abs[4096];
    path_join(rel, sizeof(rel), rel_dir, ent->d_name);
    path_join(abs, sizeof(abs), abs_dir, ent->d_name);
    if (setup_path_equal(abs, s->cfg.self_path)) continue;
    struct stat st;
    if (lstat(abs, &st) != 0) continue;
    if (S_ISLNK(st.st_mode)) continue;
    TmrSetupJob job;
    memset(&job, 0, sizeof(job));
    snprintf(job.rel, sizeof(job.rel), "%s", rel);
    if (S_ISDIR(st.st_mode)) {
      job.is_dir = 1;
      job.mode = (uint32_t)(st.st_mode & 0777);
      if (!setup_add_job(s, &job)) { ok = 0; break; }
      if (!setup_scan_dir(s, abs, rel)) { ok = 0; break; }
    } else if (S_ISREG(st.st_mode)) {
      snprintf(job.src, sizeof(job.src), "%s", abs);
      job.size = (uint64_t)st.st_size;
      job.mode = (uint32_t)(st.st_mode & 0777);
      if (!setup_add_job(s, &job)) { ok = 0; break; }
    }
  }
  closedir(d);
  return ok;
#endif
}

static int parse_bool_str(const char *v) {
  return v && (strcmp(v, "1") == 0 || strcmp(v, "true") == 0 || strcmp(v, "yes") == 0 || strcmp(v, "on") == 0);
}

static void parse_config(TmrSetupConfig *cfg, char *text) {
  memset(cfg, 0, sizeof(*cfg));
  snprintf(cfg->mode, sizeof(cfg->mode), "game");
  snprintf(cfg->studio, sizeof(cfg->studio), "Time And Time Studio");
  char *line = text;
  while (line && *line) {
    char *nl = strchr(line, '\n');
    if (nl) *nl = 0;
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' ')) line[--len] = 0;
    char *eq = strchr(line, '=');
    if (eq) {
      *eq = 0;
      char *k = line, *v = eq + 1;
      trim_value(k);
      trim_value(v);
      if (strcmp(k, "mode") == 0) snprintf(cfg->mode, sizeof(cfg->mode), "%s", v);
      else if (strcmp(k, "studioName") == 0) snprintf(cfg->studio, sizeof(cfg->studio), "%s", v);
      else if (strcmp(k, "name") == 0) snprintf(cfg->name, sizeof(cfg->name), "%s", v);
      else if (strcmp(k, "title") == 0) snprintf(cfg->title, sizeof(cfg->title), "%s", v);
      else if (strcmp(k, "exeName") == 0) snprintf(cfg->exe, sizeof(cfg->exe), "%s", v);
      else if (strcmp(k, "appId") == 0) snprintf(cfg->app_id, sizeof(cfg->app_id), "%s", v);
      else if (strcmp(k, "versionName") == 0) snprintf(cfg->version, sizeof(cfg->version), "%s", v);
      else if (strcmp(k, "launcher") == 0) snprintf(cfg->launcher, sizeof(cfg->launcher), "%s", v);
      else if (strcmp(k, "desktopFile") == 0) snprintf(cfg->desktop_file, sizeof(cfg->desktop_file), "%s", v);
      else if (strcmp(k, "iconFile") == 0) snprintf(cfg->icon_file, sizeof(cfg->icon_file), "%s", v);
      else if (strcmp(k, "comment") == 0) snprintf(cfg->comment, sizeof(cfg->comment), "%s", v);
      else if (strcmp(k, "genericName") == 0) snprintf(cfg->generic_name, sizeof(cfg->generic_name), "%s", v);
      else if (strcmp(k, "categories") == 0) snprintf(cfg->categories, sizeof(cfg->categories), "%s", v);
      else if (strcmp(k, "setupPackOffset") == 0) cfg->setup_pack_offset = strtoull(v, NULL, 10);
      else if (strcmp(k, "setupPackSize") == 0) cfg->setup_pack_size = strtoull(v, NULL, 10);
      else if (strcmp(k, "iconOffset") == 0) cfg->icon_offset = strtoull(v, NULL, 10);
      else if (strcmp(k, "iconSize") == 0) cfg->icon_size = strtoull(v, NULL, 10);
      else if (strcmp(k, "iconWidth") == 0) cfg->icon_width = (uint32_t)strtoul(v, NULL, 10);
      else if (strcmp(k, "iconHeight") == 0) cfg->icon_height = (uint32_t)strtoul(v, NULL, 10);
      else if (strcmp(k, "extraCount") == 0) {
        int n = atoi(v);
        if (n >= 0 && n <= TMR_SETUP_MAX_EXTRAS) cfg->extra_count = n;
      } else if (strncmp(k, "extra", 5) == 0 && k[5] >= '0' && k[5] <= '9') {
        char *endp = NULL;
        long idx = strtol(k + 5, &endp, 10);
        if (idx >= 0 && idx < TMR_SETUP_MAX_EXTRAS && endp) {
          if (strcmp(endp, "Name") == 0) snprintf(cfg->extras[idx].name, sizeof(cfg->extras[idx].name), "%s", v);
          else if (strcmp(endp, "Offset") == 0) cfg->extras[idx].offset = strtoull(v, NULL, 10);
          else if (strcmp(endp, "Size") == 0) cfg->extras[idx].size = strtoull(v, NULL, 10);
        }
      }
    }
    line = nl ? nl + 1 : NULL;
  }
  if (!cfg->studio[0]) snprintf(cfg->studio, sizeof(cfg->studio), "Time And Time Studio");
  if (!cfg->title[0]) snprintf(cfg->title, sizeof(cfg->title), "%s", cfg->name[0] ? cfg->name : "Game");
  if (!cfg->name[0]) snprintf(cfg->name, sizeof(cfg->name), "%s", cfg->title);
  if (!cfg->exe[0]) snprintf(cfg->exe, sizeof(cfg->exe), "%s", cfg->name);
  if (!cfg->launcher[0]) snprintf(cfg->launcher, sizeof(cfg->launcher), "%s", cfg->exe);
  if (!cfg->app_id[0]) snprintf(cfg->app_id, sizeof(cfg->app_id), "com.tmgstudio.game");
  if (!cfg->version[0]) snprintf(cfg->version, sizeof(cfg->version), "1.0.0");
  if (!cfg->mode[0]) snprintf(cfg->mode, sizeof(cfg->mode), "game");
}

int tmr_setup_load(const char *self_path, TmrSetup *s, char *err, size_t errlen) {
  memset(s, 0, sizeof(*s));
  if (!self_path || !*self_path) { set_err(err, errlen, "setup: missing executable path"); return 0; }
  snprintf(s->cfg.self_path, sizeof(s->cfg.self_path), "%s", self_path);
  path_dirname(self_path, s->cfg.source_dir, sizeof(s->cfg.source_dir));
  FILE *f = setup_fopen(self_path, "rb");
  if (!f) { set_err(err, errlen, "setup: cannot open executable"); return 0; }
  if (fseek(f, 0, SEEK_END) != 0) { fclose(f); set_err(err, errlen, "setup: cannot seek executable"); return 0; }
  long fsize = ftell(f);
  if (fsize < (long)TMR_SETUP_FOOTER_SIZE) { fclose(f); set_err(err, errlen, "setup: no embedded setup footer"); return 0; }
  if (fseek(f, fsize - (long)TMR_SETUP_FOOTER_SIZE, SEEK_SET) != 0) { fclose(f); set_err(err, errlen, "setup: cannot read footer"); return 0; }
  unsigned char footer[TMR_SETUP_FOOTER_SIZE];
  if (fread(footer, 1, TMR_SETUP_FOOTER_SIZE, f) != TMR_SETUP_FOOTER_SIZE) {
    fclose(f); set_err(err, errlen, "setup: cannot read footer"); return 0;
  }
  if (memcmp(footer, TMR_SETUP_MAGIC, 8) != 0) {
    fclose(f); set_err(err, errlen, "setup: no embedded setup footer"); return 0;
  }
  uint64_t payload_offset = rd64(footer + 8);
  uint64_t payload_size = rd64(footer + 16);
  uint64_t config_offset = rd64(footer + 24);
  uint64_t config_size = rd64(footer + 32);
  if (payload_offset > (uint64_t)fsize || payload_size > (uint64_t)fsize ||
      config_offset > (uint64_t)fsize || config_size > (uint64_t)fsize ||
      payload_offset + payload_size > (uint64_t)fsize ||
      config_offset + config_size > (uint64_t)fsize ||
      config_size > 1024 * 1024) {
    fclose(f); set_err(err, errlen, "setup: invalid setup footer offsets"); return 0;
  }
  char *text = (char *)malloc((size_t)config_size + 1);
  if (!text) { fclose(f); set_err(err, errlen, "setup: out of memory"); return 0; }
  if (fseek(f, (long)config_offset, SEEK_SET) != 0 || fread(text, 1, (size_t)config_size, f) != config_size) {
    free(text); fclose(f); set_err(err, errlen, "setup: cannot read setup config"); return 0;
  }
  fclose(f);
  text[config_size] = 0;
  parse_config(&s->cfg, text);
  snprintf(s->cfg.self_path, sizeof(s->cfg.self_path), "%s", self_path);
  path_dirname(self_path, s->cfg.source_dir, sizeof(s->cfg.source_dir));
  s->cfg.payload_offset = payload_offset;
  s->cfg.payload_size = payload_size;
  s->cfg.config_offset = config_offset;
  s->cfg.config_size = config_size;
  if (s->cfg.setup_pack_offset > (uint64_t)fsize || s->cfg.setup_pack_size > (uint64_t)fsize ||
      s->cfg.setup_pack_offset + s->cfg.setup_pack_size > (uint64_t)fsize) {
    free(text); set_err(err, errlen, "setup: invalid setup pack offsets"); return 0;
  }
  if (s->cfg.icon_size > 0) {
    if (s->cfg.icon_offset > (uint64_t)fsize || s->cfg.icon_size > (uint64_t)fsize ||
        s->cfg.icon_offset + s->cfg.icon_size > (uint64_t)fsize ||
        s->cfg.icon_width == 0 || s->cfg.icon_height == 0 ||
        s->cfg.icon_size < (uint64_t)s->cfg.icon_width * (uint64_t)s->cfg.icon_height * 4) {
      free(text); set_err(err, errlen, "setup: invalid setup icon offsets"); return 0;
    }
  }
  free(text);
  s->silent = 0;
  if (strcmp(s->cfg.mode, "bundle") == 0) {
#ifdef _WIN32
    s->shortcut_desktop = 1;
    s->shortcut_menu = 1;
#else
    s->shortcut_desktop = 0;
    s->shortcut_menu = 1;
#endif
  } else {
    s->shortcut_desktop = 1;
    s->shortcut_menu = 1;
  }
  return 1;
}

void tmr_setup_free(TmrSetup *s) {
  if (!s) return;
  if (s->cur_in) fclose(s->cur_in);
  if (s->cur_out) fclose(s->cur_out);
  if (s->self_fp) fclose(s->self_fp);
  if (s->stage == 1 && s->temp[0]) setup_remove_tree(s->temp);
  free(s->jobs);
  free(s->icon_rgba);
  memset(s, 0, sizeof(*s));
}

void tmr_setup_parse_args(TmrSetup *s, int argc, char **argv) {
  if (!s) return;
  for (int i = 1; i < argc; i++) {
    const char *a = argv[i];
    if (!a) continue;
    if (strcmp(a, "-uninstall") == 0 || strcmp(a, "--uninstall") == 0 ||
        strcmp(a, "/uninstall") == 0) {
      s->uninstall_flag = 1;
    } else if (strcmp(a, "/S") == 0 || strcmp(a, "/silent") == 0 ||
        strcmp(a, "--silent") == 0 || strcmp(a, "-s") == 0) {
      s->silent = 1;
    } else if (strcmp(a, "/no-shortcuts") == 0 || strcmp(a, "--no-shortcuts") == 0) {
      s->shortcut_desktop = 0;
      s->shortcut_menu = 0;
    } else {
      const char *p = NULL;
      if (strncmp(a, "/D=", 3) == 0) p = a + 3;
      else if (strncmp(a, "--dir=", 6) == 0) p = a + 6;
      if (p) {
        if (*p == '"') p++;
        snprintf(s->dest_override, sizeof(s->dest_override), "%s", p);
        size_t n = strlen(s->dest_override);
        while (n > 0 && s->dest_override[n - 1] == '"') s->dest_override[--n] = 0;
      }
    }
  }
}

void tmr_setup_default_dest(const TmrSetup *s, char *out, size_t cap) {
  if (!s || !out || cap == 0) return;
  out[0] = 0;
  if (s->dest_override[0]) { snprintf(out, cap, "%s", s->dest_override); return; }
  if (s->uninstall_flag && s->cfg.source_dir[0]) {
    char marker[4096];
    path_join(marker, sizeof(marker), s->cfg.source_dir, ".tmforge-installed");
    if (setup_file_exists(marker)) { snprintf(out, cap, "%s", s->cfg.source_dir); return; }
  }
  if (s->default_dir) s->default_dir(s->backend_ctx, &s->cfg, out, cap);
}

int tmr_setup_load_pack(TmrSetup *s, uint8_t **out_data, size_t *out_size, char *err, size_t errlen) {
  *out_data = NULL;
  *out_size = 0;
  if (!s || s->cfg.setup_pack_size == 0) { set_err(err, errlen, "setup: no embedded setup UI pack"); return 0; }
  FILE *f = setup_fopen(s->cfg.self_path, "rb");
  if (!f) { set_err(err, errlen, "setup: cannot open executable"); return 0; }
  if (fseek(f, (long)s->cfg.setup_pack_offset, SEEK_SET) != 0) {
    fclose(f); set_err(err, errlen, "setup: cannot seek setup UI pack"); return 0;
  }
  uint8_t *data = (uint8_t *)malloc((size_t)s->cfg.setup_pack_size);
  if (!data) { fclose(f); set_err(err, errlen, "setup: out of memory"); return 0; }
  if (fread(data, 1, (size_t)s->cfg.setup_pack_size, f) != s->cfg.setup_pack_size) {
    free(data); fclose(f); set_err(err, errlen, "setup: cannot read setup UI pack"); return 0;
  }
  fclose(f);
  *out_data = data;
  *out_size = (size_t)s->cfg.setup_pack_size;
  return 1;
}

int tmr_setup_load_icon(TmrSetup *s, char *err, size_t errlen) {
  if (!s || s->cfg.icon_size == 0) return 0;
  FILE *f = setup_fopen(s->cfg.self_path, "rb");
  if (!f) { set_err(err, errlen, "setup: cannot open executable"); return 0; }
  if (fseek(f, (long)s->cfg.icon_offset, SEEK_SET) != 0) {
    fclose(f); set_err(err, errlen, "setup: cannot seek setup icon"); return 0;
  }
  unsigned char *rgba = (unsigned char *)malloc((size_t)s->cfg.icon_size);
  if (!rgba) { fclose(f); set_err(err, errlen, "setup: out of memory"); return 0; }
  if (fread(rgba, 1, (size_t)s->cfg.icon_size, f) != s->cfg.icon_size) {
    free(rgba); fclose(f); set_err(err, errlen, "setup: cannot read setup icon"); return 0;
  }
  fclose(f);
  s->icon_rgba = rgba;
  s->icon_rgba_size = (size_t)s->cfg.icon_size;
  return 1;
}

static void install_close_files(TmrSetup *s) {
  if (s->cur_in) {
    if (s->cur_in == s->self_fp) s->self_fp = NULL;
    fclose(s->cur_in);
    s->cur_in = NULL;
  }
  if (s->cur_out) { fclose(s->cur_out); s->cur_out = NULL; }
}

static void install_fail(TmrSetup *s, const char *message) {
  install_close_files(s);
  if (s->self_fp) { fclose(s->self_fp); s->self_fp = NULL; }
  if (s->temp[0]) setup_remove_tree(s->temp);
  s->stage = 4;
  s->install_done = 1;
  s->install_ok = 0;
  s->percent = 0;
  snprintf(s->status, sizeof(s->status), "Installation failed.");
  tmr_setup_set_error(s, "%s", message);
}

static void install_cleanup_jobs(TmrSetup *s) {
  free(s->jobs);
  s->jobs = NULL;
  s->job_count = 0;
  s->job_cap = 0;
  s->job_index = 0;
}

int tmr_setup_install_start(TmrSetup *s, const char *dest, int desktop, int menu) {
  if (!s) return 0;
  if (s->install_started) return 0;
  s->install_started = 1;
  s->install_done = 0;
  s->install_ok = 0;
  s->stage = 0;
  s->percent = 0;
  s->copied_bytes = 0;
  s->total_bytes = 0;
  s->error[0] = 0;
  snprintf(s->status, sizeof(s->status), "Preparing install folder...");
  install_cleanup_jobs(s);
  if (!dest || !*dest) {
    tmr_setup_set_error(s, "Choose an install folder.");
    s->install_done = 1; s->stage = 4;
    return 0;
  }
  snprintf(s->dest, sizeof(s->dest), "%s", dest);
  size_t dn = strlen(s->dest);
  while (dn > 1 && setup_is_sep(s->dest[dn - 1])) s->dest[--dn] = 0;

  if (strcmp(s->cfg.mode, "bundle") == 0) {
    if (setup_path_equal(s->dest, s->cfg.source_dir)) {
      tmr_setup_set_error(s, "Choose a different install folder than the package folder.");
      s->install_done = 1; s->stage = 4;
      return 0;
    }
    char source_prefix[4096];
    snprintf(source_prefix, sizeof(source_prefix), "%s%c", s->cfg.source_dir, PATH_SEP);
    if (strncmp(s->dest, source_prefix, strlen(source_prefix)) == 0) {
      tmr_setup_set_error(s, "Choose an install folder outside the package folder.");
      s->install_done = 1; s->stage = 4;
      return 0;
    }
    if (!setup_scan_dir(s, s->cfg.source_dir, "")) {
      tmr_setup_set_error(s, "Could not read the package folder.");
      s->install_done = 1; s->stage = 4;
      return 0;
    }
  } else {
    TmrSetupJob job;
    memset(&job, 0, sizeof(job));
    snprintf(job.rel, sizeof(job.rel), "%s", s->cfg.exe);
    job.offset = s->cfg.payload_offset;
    job.size = s->cfg.payload_size;
#ifdef _WIN32
    job.mode = 0755;
#else
    job.mode = 0755;
#endif
    if (!setup_add_job(s, &job)) {
      tmr_setup_set_error(s, "Out of memory.");
      s->install_done = 1; s->stage = 4;
      return 0;
    }
    for (int i = 0; i < s->cfg.extra_count; i++) {
      if (!s->cfg.extras[i].name[0]) continue;
      memset(&job, 0, sizeof(job));
      snprintf(job.rel, sizeof(job.rel), "%s", s->cfg.extras[i].name);
      job.offset = s->cfg.extras[i].offset;
      job.size = s->cfg.extras[i].size;
      job.mode = 0644;
      if (!setup_add_job(s, &job)) {
        tmr_setup_set_error(s, "Out of memory.");
        s->install_done = 1; s->stage = 4;
        return 0;
      }
    }
  }
  for (int i = 0; i < s->job_count; i++) {
    if (s->jobs[i].is_dir) continue;
    if (s->jobs[i].size > (uint64_t)-1 - s->total_bytes) { s->total_bytes = (uint64_t)-1; break; }
    s->total_bytes += s->jobs[i].size;
  }
  if (s->total_bytes == 0) s->total_bytes = 1;

  char parent[4096];
  path_dirname(s->dest, parent, sizeof(parent));
  if (!setup_mkdir_p(parent)) {
    tmr_setup_set_error(s, "Could not create the install folder parent: %s", parent);
    s->install_done = 1; s->stage = 4;
    return 0;
  }
  char namebuf[256];
  snprintf(namebuf, sizeof(namebuf), "%s", s->cfg.name[0] ? s->cfg.name : "app");
  for (int i = 0; i < 1000; i++) {
    snprintf(s->temp, sizeof(s->temp), "%s%c.%s.install.%lu.%d", parent, PATH_SEP, namebuf,
             setup_pid(), (int)(time(NULL) % 100000) + i);
    if (!setup_mkdir_one(s->temp)) continue;
    if (setup_mkdir_p(s->temp)) break;
    s->temp[0] = 0;
  }
  if (!s->temp[0]) {
    tmr_setup_set_error(s, "Could not create a temporary install folder.");
    s->install_done = 1; s->stage = 4;
    return 0;
  }
  if (strcmp(s->cfg.mode, "bundle") != 0) {
    s->self_fp = setup_fopen(s->cfg.self_path, "rb");
    if (!s->self_fp) {
      install_fail(s, "Could not open the installer executable.");
      return 0;
    }
  }
  s->used_desktop = desktop ? 1 : 0;
  s->used_menu = menu ? 1 : 0;
  s->stage = 1;
  s->job_index = 0;
  s->percent = 0;
  snprintf(s->status, sizeof(s->status), "Copying files...");
  return 1;
}

static void install_finalize(TmrSetup *s) {
  install_close_files(s);
  if (s->self_fp) { fclose(s->self_fp); s->self_fp = NULL; }
  snprintf(s->status, sizeof(s->status), "Finishing installation...");
  if (!setup_move_path(s->temp, s->dest)) {
    install_fail(s, "Could not replace the install folder.");
    return;
  }
  s->temp[0] = 0;
  if (strcmp(s->cfg.mode, "bundle") != 0) {
    char exe_path[4096];
    path_join(exe_path, sizeof(exe_path), s->dest, s->cfg.exe);
    setup_chmod_path(exe_path, 0755);
#ifdef _WIN32
    char setup_name[300];
    snprintf(setup_name, sizeof(setup_name), "%s-setup.exe", s->cfg.name[0] ? s->cfg.name : "game");
#else
    char setup_name[300];
    snprintf(setup_name, sizeof(setup_name), "%s-setup", s->cfg.name[0] ? s->cfg.name : "game");
#endif
    char setup_path[4096];
    path_join(setup_path, sizeof(setup_path), s->dest, setup_name);
    if (!setup_path_equal(s->cfg.self_path, setup_path) && setup_copy_file(s->cfg.self_path, setup_path)) {
      setup_chmod_path(setup_path, 0755);
    }
    char marker_path[4096];
    path_join(marker_path, sizeof(marker_path), s->dest, ".tmforge-installed");
    FILE *mf = setup_fopen(marker_path, "wb");
    if (mf) {
      fprintf(mf, "%s\n%s\n", s->cfg.app_id, s->cfg.title);
      fclose(mf);
    }
  } else if (s->cfg.launcher[0]) {
    char launch_path[4096];
    path_join(launch_path, sizeof(launch_path), s->dest, s->cfg.launcher);
    setup_chmod_path(launch_path, 0755);
  }
  if (s->create_shortcuts && (s->used_desktop || s->used_menu)) {
    snprintf(s->status, sizeof(s->status), "Creating shortcuts...");
    s->create_shortcuts(s->backend_ctx, s, s->used_desktop, s->used_menu);
  }
  s->stage = 3;
  s->install_done = 1;
  s->install_ok = 1;
  s->percent = 100;
  snprintf(s->status, sizeof(s->status), "Installation complete.");
}

void tmr_setup_install_step(TmrSetup *s, TmrSetupStep *out) {
  memset(out, 0, sizeof(*out));
  out->done = 1;
  out->ok = 0;
  if (!s) {
    snprintf(out->message, sizeof(out->message), "Installer is not available.");
    snprintf(out->error, sizeof(out->error), "Installer is not available.");
    return;
  }
  if (!s->install_started) {
    snprintf(out->message, sizeof(out->message), "%s", s->status);
    snprintf(out->error, sizeof(out->error), "%s", s->error);
    out->percent = s->percent;
    out->done = 1;
    out->ok = 0;
    return;
  }
  if (s->stage == 1) {
    const uint64_t budget = 256 * 1024;
    uint64_t moved = 0;
    while (s->job_index < s->job_count && moved < budget) {
      TmrSetupJob *job = &s->jobs[s->job_index];
      if (job->is_dir) {
        char dirpath[4096];
        path_join(dirpath, sizeof(dirpath), s->temp, job->rel);
        if (!setup_mkdir_p(dirpath)) { install_fail(s, "Could not create install folders."); break; }
        s->job_index++;
        continue;
      }
      if (!s->cur_out) {
        char outpath[4096];
        path_join(outpath, sizeof(outpath), s->temp, job->rel);
        char outdir[4096];
        path_dirname(outpath, outdir, sizeof(outdir));
        if (!setup_mkdir_p(outdir)) { install_fail(s, "Could not create install folders."); break; }
        if (strcmp(s->cfg.mode, "bundle") == 0) {
          s->cur_in = setup_fopen(job->src, "rb");
        } else {
          if (!s->self_fp) s->self_fp = setup_fopen(s->cfg.self_path, "rb");
          if (s->self_fp && fseek(s->self_fp, (long)job->offset, SEEK_SET) == 0) s->cur_in = s->self_fp;
        }
        if (!s->cur_in) { install_fail(s, "Could not read source files."); break; }
        s->cur_out = setup_fopen(outpath, "wb");
        if (!s->cur_out) { install_fail(s, "Could not write install files."); break; }
        s->cur_job_copied = 0;
      }
      unsigned char buf[65536];
      while (moved < budget && s->cur_job_copied < job->size) {
        uint64_t left = job->size - s->cur_job_copied;
        size_t want = left > sizeof(buf) ? sizeof(buf) : (size_t)left;
        if (want > (size_t)(budget - moved)) want = (size_t)(budget - moved);
        size_t got = fread(buf, 1, want, s->cur_in);
        if (got != want) { install_fail(s, "Could not read source files."); break; }
        if (fwrite(buf, 1, got, s->cur_out) != got) { install_fail(s, "Could not write install files."); break; }
        moved += got;
        s->cur_job_copied += got;
        s->copied_bytes += got;
      }
      if (s->stage != 1) break;
      if (s->cur_job_copied >= job->size) {
        char outpath[4096];
        path_join(outpath, sizeof(outpath), s->temp, job->rel);
        if (fclose(s->cur_out) != 0) { s->cur_out = NULL; install_fail(s, "Could not write install files."); break; }
        s->cur_out = NULL;
        if (strcmp(s->cfg.mode, "bundle") != 0) {
          s->cur_in = NULL;
        } else {
          if (s->cur_in) fclose(s->cur_in);
          s->cur_in = NULL;
        }
        setup_chmod_path(outpath, job->mode);
        s->job_index++;
        s->cur_job_copied = 0;
      } else if (moved >= budget) {
        break;
      }
    }
    if (s->stage == 1) {
      if (s->job_index >= s->job_count) {
        s->stage = 2;
        install_finalize(s);
      } else {
        int p = (int)((s->copied_bytes * 95) / s->total_bytes);
        if (p < 0) p = 0;
        if (p > 95) p = 95;
        s->percent = p;
      }
    }
  }
  out->percent = s->percent;
  snprintf(out->message, sizeof(out->message), "%s", s->status);
  out->done = s->install_done;
  out->ok = s->install_ok;
  snprintf(out->error, sizeof(out->error), "%s", s->error);
}

int tmr_setup_run_silent(TmrSetup *s, char *err, size_t errlen) {
  if (!s) return 0;
  char dest[4096];
  tmr_setup_default_dest(s, dest, sizeof(dest));
  if (s->uninstall_flag) return tmr_setup_uninstall(s, dest, err, errlen);
  if (!tmr_setup_install_start(s, dest, s->shortcut_desktop, s->shortcut_menu)) {
    if (err && errlen) set_err(err, errlen, s->error);
    return 0;
  }
  TmrSetupStep step;
  do {
    tmr_setup_install_step(s, &step);
  } while (!step.done);
  if (!step.ok && err && errlen) set_err(err, errlen, step.error[0] ? step.error : "installation failed");
  return step.ok;
}

void tmr_setup_remove_tree_path(const char *path) {
  setup_remove_tree(path);
}

int tmr_setup_uninstall(TmrSetup *s, const char *dest, char *err, size_t errlen) {
  if (!s) { set_err(err, errlen, "Uninstall is not available."); return 0; }
  char target[4096];
  if (dest && *dest) snprintf(target, sizeof(target), "%s", dest);
  else tmr_setup_default_dest(s, target, sizeof(target));
  size_t n = strlen(target);
  while (n > 1 && setup_is_sep(target[n - 1])) target[--n] = 0;
  if (!s->uninstall) { set_err(err, errlen, "Uninstall is not supported by this setup build."); return 0; }
  const char *result = s->uninstall(s->backend_ctx, s, target);
  if (result && *result) { set_err(err, errlen, result); return 0; }
  return 1;
}

static const char *setup_cb_info(void *ctx, const char *key) {
  TmrApp *app = (TmrApp *)ctx;
  TmrSetup *s = app && app->setup_user ? (TmrSetup *)app->setup_user : NULL;
  if (!s) return "";
  if (!key) key = "";
  if (strcmp(key, "title") == 0) return s->cfg.title;
  if (strcmp(key, "studioName") == 0) return s->cfg.studio;
  if (strcmp(key, "versionName") == 0) return s->cfg.version;
  if (strcmp(key, "name") == 0) return s->cfg.name;
  if (strcmp(key, "appId") == 0) return s->cfg.app_id;
  if (strcmp(key, "mode") == 0) return s->cfg.mode;
  if (strcmp(key, "exeName") == 0) return s->cfg.exe;
  if (strcmp(key, "launcher") == 0) return s->cfg.launcher;
  if (strcmp(key, "platform") == 0) {
#ifdef _WIN32
    return "windows";
#else
    return "linux";
#endif
  }
  if (strcmp(key, "hasIcon") == 0) return s->icon_rgba ? "1" : "0";
  if (strcmp(key, "uninstall") == 0) return s->uninstall_flag ? "1" : "0";
  if (strcmp(key, "maximized") == 0) {
    return (s->is_maximized && s->is_maximized(s->backend_ctx)) ? "1" : "0";
  }
  if (strcmp(key, "defaultDesktop") == 0) {
    return s->shortcut_desktop ? "1" : "0";
  }
  if (strcmp(key, "defaultMenu") == 0) {
    return s->shortcut_menu ? "1" : "0";
  }
  if (strcmp(key, "defaultDir") == 0) {
    tmr_setup_default_dest(s, s->info_buf, sizeof(s->info_buf));
    return s->info_buf;
  }
  if (strcmp(key, "error") == 0) return s->error;
  return "";
}

static const char *setup_cb_browse(void *ctx, const char *current) {
  TmrApp *app = (TmrApp *)ctx;
  TmrSetup *s = app && app->setup_user ? (TmrSetup *)app->setup_user : NULL;
  if (!s || !s->browse_folder) return current ? current : "";
  const char *picked = s->browse_folder(s->backend_ctx, current ? current : "");
  if (!picked || !*picked) return current ? current : "";
  snprintf(s->info_buf, sizeof(s->info_buf), "%s", picked);
  return s->info_buf;
}

static int setup_cb_install_start(void *ctx, const char *dest, int desktop, int menu) {
  TmrApp *app = (TmrApp *)ctx;
  TmrSetup *s = app && app->setup_user ? (TmrSetup *)app->setup_user : NULL;
  return s ? tmr_setup_install_start(s, dest, desktop, menu) : 0;
}

static void setup_cb_install_step(void *ctx, TmrSetupStep *out) {
  TmrApp *app = (TmrApp *)ctx;
  TmrSetup *s = app && app->setup_user ? (TmrSetup *)app->setup_user : NULL;
  if (!s) {
    memset(out, 0, sizeof(*out));
    out->done = 1; out->ok = 0;
    snprintf(out->message, sizeof(out->message), "Installer is not available.");
    return;
  }
  tmr_setup_install_step(s, out);
}

static void setup_cb_launch(void *ctx, const char *dest) {
  TmrApp *app = (TmrApp *)ctx;
  TmrSetup *s = app && app->setup_user ? (TmrSetup *)app->setup_user : NULL;
  if (s && s->launch) s->launch(s->backend_ctx, s, dest && *dest ? dest : s->dest);
}

static void setup_cb_open_folder(void *ctx, const char *dest) {
  TmrApp *app = (TmrApp *)ctx;
  TmrSetup *s = app && app->setup_user ? (TmrSetup *)app->setup_user : NULL;
  if (s && s->open_folder) s->open_folder(s->backend_ctx, dest && *dest ? dest : s->dest);
}

static void setup_cb_quit(void *ctx) {
  TmrApp *app = (TmrApp *)ctx;
  if (app) app->quit_requested = 1;
}

static void setup_cb_window(void *ctx, const char *action) {
  TmrApp *app = (TmrApp *)ctx;
  TmrSetup *s = app && app->setup_user ? (TmrSetup *)app->setup_user : NULL;
  if (s && s->window) s->window(s->backend_ctx, action ? action : "");
}

static const char *setup_cb_uninstall(void *ctx, const char *dest) {
  TmrApp *app = (TmrApp *)ctx;
  TmrSetup *s = app && app->setup_user ? (TmrSetup *)app->setup_user : NULL;
  if (!s) return "Uninstall is not available.";
  s->info_buf[0] = 0;
  char errbuf[512] = {0};
  if (!tmr_setup_uninstall(s, dest, errbuf, sizeof(errbuf))) {
    snprintf(s->info_buf, sizeof(s->info_buf), "%s", errbuf[0] ? errbuf : "Uninstall failed.");
  }
  return s->info_buf;
}

static const char *setup_cb_text_input(void *ctx) {
  TmrApp *app = (TmrApp *)ctx;
  TmrSetup *s = app && app->setup_user ? (TmrSetup *)app->setup_user : NULL;
  if (!s || !s->take_text) return "";
  return s->take_text(s->backend_ctx);
}

void tmr_setup_attach_engine(TmrApp *app, TmrSetup *s) {
  if (!app || !s) return;
  app->setup_user = s;
  TmrEngineOps *ops = &app->vm->engine;
  ops->setup_info = setup_cb_info;
  ops->setup_browse_folder = setup_cb_browse;
  ops->setup_install_start = setup_cb_install_start;
  ops->setup_install_step = setup_cb_install_step;
  ops->setup_launch = setup_cb_launch;
  ops->setup_open_folder = setup_cb_open_folder;
  ops->setup_quit = setup_cb_quit;
  ops->setup_window = setup_cb_window;
  ops->setup_text_input = setup_cb_text_input;
  ops->setup_uninstall = setup_cb_uninstall;
  (void)parse_bool_str;
}
