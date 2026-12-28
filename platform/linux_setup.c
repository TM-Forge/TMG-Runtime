/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR Linux setup backend: folder picker, .desktop entries, icons, launch.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include "setup.h"
#include "wayland.h"

static void join_path(char *out, size_t cap, const char *a, const char *b) {
  if (!a || !*a) { snprintf(out, cap, "%s", b ? b : ""); return; }
  if (!b || !*b) { snprintf(out, cap, "%s", a); return; }
  size_t len = strlen(a);
  if (a[len - 1] == '/') snprintf(out, cap, "%s%s", a, b);
  else snprintf(out, cap, "%s/%s", a, b);
  out[cap - 1] = 0;
}

static int mkdir_p(const char *path) {
  if (!path || !*path) return 0;
  char buf[4096];
  snprintf(buf, sizeof(buf), "%s", path);
  size_t n = strlen(buf);
  while (n > 1 && buf[n - 1] == '/') buf[--n] = 0;
  for (size_t i = 1; i <= n; i++) {
    if (i == n || buf[i] == '/') {
      char saved = buf[i];
      buf[i] = 0;
      if (buf[0] && mkdir(buf, 0755) != 0 && errno != EEXIST) return 0;
      buf[i] = saved;
    }
  }
  return 1;
}

static void dirname_of(const char *path, char *out, size_t cap) {
  snprintf(out, cap, "%s", path ? path : "");
  size_t n = strlen(out);
  while (n > 1 && out[n - 1] == '/') out[--n] = 0;
  char *slash = strrchr(out, '/');
  if (!slash) { snprintf(out, cap, "."); return; }
  if (slash == out) { slash[1] = 0; return; }
  *slash = 0;
}

static int file_exists(const char *path) {
  struct stat st;
  return path && stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static int copy_file(const char *src, const char *dst, unsigned mode) {
  FILE *in = fopen(src, "rb");
  if (!in) return 0;
  char d[4096];
  snprintf(d, sizeof(d), "%s", dst);
  char parent[4096];
  dirname_of(d, parent, sizeof(parent));
  mkdir_p(parent);
  FILE *out = fopen(d, "wb");
  if (!out) { fclose(in); return 0; }
  char buf[65536];
  size_t got;
  int ok = 1;
  while ((got = fread(buf, 1, sizeof(buf), in)) > 0) {
    if (fwrite(buf, 1, got, out) != got) { ok = 0; break; }
  }
  if (fclose(in) != 0) ok = 0;
  if (fclose(out) != 0) ok = 0;
  if (ok && mode) chmod(d, mode);
  return ok;
}

static char *read_text(const char *path) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
  long sz = ftell(f);
  if (sz < 0 || sz > 4 * 1024 * 1024) { fclose(f); return NULL; }
  rewind(f);
  char *buf = (char *)malloc((size_t)sz + 1);
  if (!buf) { fclose(f); return NULL; }
  size_t got = fread(buf, 1, (size_t)sz, f);
  fclose(f);
  buf[got] = 0;
  return buf;
}

static int write_text(const char *path, const char *text, unsigned mode) {
  char parent[4096];
  dirname_of(path, parent, sizeof(parent));
  if (!mkdir_p(parent)) return 0;
  FILE *f = fopen(path, "wb");
  if (!f) return 0;
  size_t len = strlen(text);
  int ok = fwrite(text, 1, len, f) == len;
  if (fclose(f) != 0) ok = 0;
  if (ok && mode) chmod(path, mode);
  return ok;
}

static char *append_line(char *buf, size_t *len, size_t *cap, const char *line) {
  size_t need = strlen(line);
  if (*len + need + 1 > *cap) {
    size_t nc = *cap ? *cap * 2 : 4096;
    while (nc < *len + need + 1) nc *= 2;
    char *nb = (char *)realloc(buf, nc);
    if (!nb) return NULL;
    buf = nb;
    *cap = nc;
  }
  memcpy(buf + *len, line, need);
  *len += need;
  buf[*len] = 0;
  return buf;
}

static void default_dir_cb(void *ctx, const TmrSetupConfig *cfg, char *out, size_t cap) {
  (void)ctx;
  const char *home = getenv("HOME");
  if (!home) home = "";
  if (strcmp(cfg->mode, "bundle") == 0) {
    const char *root = getenv("TMFORGE_ROOT");
    char base[4096];
    if (root && *root) snprintf(base, sizeof(base), "%s", root);
    else join_path(base, sizeof(base), home, "TM-Forge");
    join_path(out, cap, base, cfg->name);
  } else {
    const char *root = getenv("TMFORGE_GAMES_ROOT");
    char base[4096];
    if (root && *root) snprintf(base, sizeof(base), "%s", root);
    else join_path(base, sizeof(base), home, cfg->studio);
    join_path(out, cap, base, cfg->name);
  }
}

static int run_capture(char *const argv[], char *out, size_t cap) {
  int fds[2];
  if (pipe(fds) != 0) return 0;
  pid_t pid = fork();
  if (pid < 0) { close(fds[0]); close(fds[1]); return 0; }
  if (pid == 0) {
    int devnull = open("/dev/null", O_RDWR);
    if (devnull >= 0) {
      dup2(devnull, STDIN_FILENO);
      dup2(devnull, STDERR_FILENO);
      if (devnull > 2) close(devnull);
    }
    dup2(fds[1], STDOUT_FILENO);
    close(fds[0]);
    close(fds[1]);
    execvp(argv[0], argv);
    _exit(127);
  }
  close(fds[1]);
  size_t len = 0;
  char buf[1024];
  ssize_t n;
  while ((n = read(fds[0], buf, sizeof(buf))) > 0) {
    if (len + (size_t)n + 1 < cap) {
      memcpy(out + len, buf, (size_t)n);
      len += (size_t)n;
    }
  }
  out[len] = 0;
  close(fds[0]);
  int status = 0;
  waitpid(pid, &status, 0);
  while (len > 0 && (out[len - 1] == '\n' || out[len - 1] == '\r')) out[--len] = 0;
  return WIFEXITED(status) && WEXITSTATUS(status) == 0 && len > 0;
}

static int have_tool(const char *name) {
  const char *path = getenv("PATH");
  if (!path) return 0;
  char *copy = strdup(path);
  if (!copy) return 0;
  int found = 0;
  char *save = NULL;
  for (char *dir = strtok_r(copy, ":", &save); dir; dir = strtok_r(NULL, ":", &save)) {
    char full[4096];
    join_path(full, sizeof(full), dir, name);
    if (access(full, X_OK) == 0) { found = 1; break; }
  }
  free(copy);
  return found;
}

static const char *browse_folder_cb(void *ctx, const char *current) {
  (void)ctx;
  static char picked[4096];
  picked[0] = 0;
  const char *start = current && *current ? current : (getenv("HOME") ? getenv("HOME") : "");
  char filename_arg[4096];
  snprintf(filename_arg, sizeof(filename_arg), "--filename=%s%s", start,
           (start[0] && start[strlen(start) - 1] == '/') ? "" : "/");
  const char *desktop = getenv("XDG_CURRENT_DESKTOP");
  int kde = desktop && strstr(desktop, "KDE");
  if (kde && have_tool("kdialog")) {
    char *argv[] = {"kdialog", "--getexistingdirectory", (char *)start,
                    "--title", "Select install folder", "--new-window", NULL};
    if (run_capture(argv, picked, sizeof(picked))) return picked;
  }
  if (have_tool("zenity")) {
    char *argv[] = {"zenity", "--file-selection", "--directory",
                    "--title=Select install folder", filename_arg, NULL};
    if (run_capture(argv, picked, sizeof(picked))) return picked;
  }
  if (have_tool("kdialog")) {
    char *argv[] = {"kdialog", "--getexistingdirectory", (char *)start,
                    "--title", "Select install folder", "--new-window", NULL};
    if (run_capture(argv, picked, sizeof(picked))) return picked;
  }
  picked[0] = 0;
  return picked;
}

static void sanitize_name(const char *in, char *out, size_t cap) {
  size_t o = 0;
  for (const char *p = in ? in : ""; *p && o + 1 < cap; p++) {
    char c = *p;
    if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') c = '-';
    out[o++] = c;
  }
  out[o] = 0;
  while (o > 0 && (out[o - 1] == ' ' || out[o - 1] == '.')) out[--o] = 0;
  if (!out[0]) snprintf(out, cap, "Game");
}

static void build_desktop_content(TmrSetup *s, const char *icon_name, char *out_buf[1], size_t *out_len) {
  const TmrSetupConfig *cfg = &s->cfg;
  char *buf = NULL;
  size_t len = 0, cap = 0;
  char exec_line[4300];
  join_path(exec_line, sizeof(exec_line), s->dest, cfg->launcher[0] ? cfg->launcher : cfg->exe);
  char *content = NULL;
  int used_template = 0;
  if (strcmp(cfg->mode, "bundle") == 0 && cfg->desktop_file[0]) {
    char tmpl_path[4096];
    join_path(tmpl_path, sizeof(tmpl_path), s->dest, cfg->desktop_file);
    content = read_text(tmpl_path);
  }
  if (content) {
    used_template = 1;
    char *line = content;
    while (line && *line) {
      char *nl = strchr(line, '\n');
      if (nl) *nl = 0;
      char out_line[4600];
      size_t ll = strlen(line);
      if (ll > 0 && line[ll - 1] == '\r') line[--ll] = 0;
      if (strncmp(line, "Exec=", 5) == 0) {
        snprintf(out_line, sizeof(out_line), "Exec=\"%s\"\n", exec_line);
      } else if (strncmp(line, "Icon=", 5) == 0) {
        if (icon_name && *icon_name) snprintf(out_line, sizeof(out_line), "Icon=%s\n", icon_name);
        else snprintf(out_line, sizeof(out_line), "%s\n", line);
      } else if (strncmp(line, "X-TMFORGE-Version=", 18) == 0) {
        if (cfg->version[0]) snprintf(out_line, sizeof(out_line), "X-TMFORGE-Version=%s\n", cfg->version);
        else snprintf(out_line, sizeof(out_line), "%s\n", line);
      } else {
        snprintf(out_line, sizeof(out_line), "%s\n", line);
      }
      char *nb = append_line(buf, &len, &cap, out_line);
      if (!nb) { free(buf); free(content); *out_buf = NULL; *out_len = 0; return; }
      buf = nb;
      line = nl ? nl + 1 : NULL;
    }
    free(content);
    if (!buf) {
      buf = strdup("");
      len = buf ? strlen(buf) : 0;
    }
  }
  if (!used_template) {
    char tmp[4600];
    snprintf(tmp, sizeof(tmp), "[Desktop Entry]\nType=Application\nName=%s\n", cfg->title);
    buf = append_line(buf, &len, &cap, tmp);
    if (cfg->generic_name[0]) {
      snprintf(tmp, sizeof(tmp), "GenericName=%s\n", cfg->generic_name);
      buf = append_line(buf, &len, &cap, tmp);
    }
    const char *comment = cfg->comment[0] ? cfg->comment : cfg->title;
    snprintf(tmp, sizeof(tmp), "Comment=%s\nExec=\"%s\"\n", comment, exec_line);
    buf = append_line(buf, &len, &cap, tmp);
    if (icon_name && *icon_name) {
      snprintf(tmp, sizeof(tmp), "Icon=%s\n", icon_name);
      buf = append_line(buf, &len, &cap, tmp);
    }
    snprintf(tmp, sizeof(tmp), "Terminal=false\nCategories=%s\nStartupNotify=true\nStartupWMClass=%s\nSingleMainWindow=true\nX-TMFORGE-Version=%s\n",
             cfg->categories[0] ? cfg->categories : (strcmp(cfg->mode, "bundle") == 0 ? "Utility;" : "Game;"),
             cfg->app_id, cfg->version);
    buf = append_line(buf, &len, &cap, tmp);
  }
  *out_buf = buf;
  *out_len = len;
}

static void run_detached_simple(char *const argv[], int wait_for_exit) {
  pid_t pid = fork();
  if (pid < 0) return;
  if (pid == 0) {
    int devnull = open("/dev/null", O_RDWR);
    if (devnull >= 0) {
      dup2(devnull, STDIN_FILENO);
      dup2(devnull, STDOUT_FILENO);
      dup2(devnull, STDERR_FILENO);
      if (devnull > 2) close(devnull);
    }
    execvp(argv[0], argv);
    _exit(127);
  }
  if (wait_for_exit) { int st; waitpid(pid, &st, 0); }
}

static void create_shortcuts_cb(void *ctx, TmrSetup *s, int desktop, int menu) {
  (void)ctx;
  const TmrSetupConfig *cfg = &s->cfg;
  const char *home = getenv("HOME");
  if (!home) home = "";
  char data_home[4096];
  const char *xdg_data = getenv("XDG_DATA_HOME");
  if (xdg_data && *xdg_data) snprintf(data_home, sizeof(data_home), "%s", xdg_data);
  else join_path(data_home, sizeof(data_home), home, ".local/share");
  char icon_name[512] = {0};
  if (cfg->icon_file[0]) {
    char icon_src[4096];
    join_path(icon_src, sizeof(icon_src), s->dest, cfg->icon_file);
    if (file_exists(icon_src)) {
      char icon_dir[4096], icon_dst[4096];
      if (strstr(cfg->icon_file, ".svg")) {
        join_path(icon_dir, sizeof(icon_dir), data_home, "icons/hicolor/scalable/apps");
      } else {
        join_path(icon_dir, sizeof(icon_dir), data_home, "icons/hicolor/256x256/apps");
      }
      char name_ext[600];
      if (strstr(cfg->icon_file, ".svg")) snprintf(name_ext, sizeof(name_ext), "%s.svg", cfg->app_id);
      else snprintf(name_ext, sizeof(name_ext), "%s.png", cfg->app_id);
      join_path(icon_dst, sizeof(icon_dst), icon_dir, name_ext);
      if (copy_file(icon_src, icon_dst, 0644)) snprintf(icon_name, sizeof(icon_name), "%s", cfg->app_id);
    }
  }
  char *content = NULL;
  size_t content_len = 0;
  build_desktop_content(s, icon_name, &content, &content_len);
  if (!content) return;
  char apps_dir[4096], desktop_path[4096];
  join_path(apps_dir, sizeof(apps_dir), data_home, "applications");
  char desktop_name[600];
  snprintf(desktop_name, sizeof(desktop_name), "%s.desktop", cfg->app_id);
  join_path(desktop_path, sizeof(desktop_path), apps_dir, desktop_name);
  if (menu) {
    write_text(desktop_path, content, 0644);
    char *argv[] = {"update-desktop-database", apps_dir, NULL};
    if (have_tool("update-desktop-database")) run_detached_simple(argv, 1);
  }
  if (desktop) {
    char desktop_dir[4096];
    const char *xdg_desktop = getenv("XDG_DESKTOP_DIR");
    if (xdg_desktop && *xdg_desktop) snprintf(desktop_dir, sizeof(desktop_dir), "%s", xdg_desktop);
    else join_path(desktop_dir, sizeof(desktop_dir), home, "Desktop");
    mkdir_p(desktop_dir);
    char safe[512], file_name[600], target[4096];
    sanitize_name(cfg->title, safe, sizeof(safe));
    snprintf(file_name, sizeof(file_name), "%s.desktop", safe);
    join_path(target, sizeof(target), desktop_dir, file_name);
    if (write_text(target, content, 0755)) {
      char *gio_argv[] = {"gio", "set", target, "metadata::trusted", "true", NULL};
      if (have_tool("gio")) run_detached_simple(gio_argv, 1);
    }
  }
  free(content);
}

static void launch_cb(void *ctx, TmrSetup *s, const char *dest) {
  (void)ctx;
  const TmrSetupConfig *cfg = &s->cfg;
  const char *d = dest && *dest ? dest : s->dest;
  char target[4096];
  join_path(target, sizeof(target), d, cfg->launcher[0] ? cfg->launcher : cfg->exe);
  chmod(target, 0755);
  pid_t pid = fork();
  if (pid == 0) {
    setsid();
    int devnull = open("/dev/null", O_RDWR);
    if (devnull >= 0) {
      dup2(devnull, STDIN_FILENO);
      dup2(devnull, STDOUT_FILENO);
      dup2(devnull, STDERR_FILENO);
      if (devnull > 2) close(devnull);
    }
    if (chdir(d) != 0) _exit(126);
    execl(target, target, (char *)NULL);
    _exit(127);
  }
}

static void open_folder_cb(void *ctx, const char *dest) {
  (void)ctx;
  if (!dest || !*dest) return;
  char *argv[] = {"xdg-open", (char *)dest, NULL};
  if (have_tool("xdg-open")) run_detached_simple(argv, 0);
}

static void window_cb(void *ctx, const char *action) {
  tmr_wayland_window_action((TmrWayland *)ctx, action);
}

static int is_maximized_cb(void *ctx) {
  return tmr_wayland_is_maximized((TmrWayland *)ctx);
}

static const char *take_text_cb(void *ctx) {
  if (!ctx) return "";
  return tmr_wayland_take_text((TmrWayland *)ctx);
}

static const char *uninstall_cb(void *ctx, TmrSetup *s, const char *dest) {
  (void)ctx;
  static char result[512];
  result[0] = 0;
  if (!s) return "Uninstall is not available.";
  const char *home = getenv("HOME");
  if (!home) home = "";
  char data_home[4096];
  const char *xdg_data = getenv("XDG_DATA_HOME");
  if (xdg_data && *xdg_data) snprintf(data_home, sizeof(data_home), "%s", xdg_data);
  else join_path(data_home, sizeof(data_home), home, ".local/share");
  if (s->cfg.app_id[0]) {
    char desktop_path[4096], icon_png[4096], icon_svg[4096], desktop_dir[4096], safe[512];
    snprintf(desktop_path, sizeof(desktop_path), "%s/applications/%s.desktop", data_home, s->cfg.app_id);
    unlink(desktop_path);
    snprintf(icon_png, sizeof(icon_png), "%s/icons/hicolor/256x256/apps/%s.png", data_home, s->cfg.app_id);
    unlink(icon_png);
    snprintf(icon_svg, sizeof(icon_svg), "%s/icons/hicolor/scalable/apps/%s.svg", data_home, s->cfg.app_id);
    unlink(icon_svg);
    const char *xdg_desktop = getenv("XDG_DESKTOP_DIR");
    if (xdg_desktop && *xdg_desktop) snprintf(desktop_dir, sizeof(desktop_dir), "%s", xdg_desktop);
    else join_path(desktop_dir, sizeof(desktop_dir), home, "Desktop");
    sanitize_name(s->cfg.title, safe, sizeof(safe));
    char desktop_link[4096];
    snprintf(desktop_link, sizeof(desktop_link), "%s/%s.desktop", desktop_dir, safe);
    unlink(desktop_link);
    char *argv[] = {"update-desktop-database", (char *)data_home, NULL};
    (void)argv;
  }
  char target[4096];
  if (dest && *dest) snprintf(target, sizeof(target), "%s", dest);
  else snprintf(target, sizeof(target), "%s", s->dest);
  if (!target[0] || strcmp(target, "/") == 0 || strcmp(target, home) == 0) {
    snprintf(result, sizeof(result), "Refusing to remove an unsafe install folder.");
    return result;
  }
  tmr_setup_remove_tree_path(target);
  return result;
}

void tmr_linux_setup_backend_init(TmrSetup *s, TmrWayland *wl) {
  if (!s) return;
  s->backend_ctx = wl;
  s->default_dir = default_dir_cb;
  s->browse_folder = browse_folder_cb;
  s->create_shortcuts = create_shortcuts_cb;
  s->launch = launch_cb;
  s->open_folder = open_folder_cb;
  s->window = window_cb;
  s->is_maximized = is_maximized_cb;
  s->take_text = take_text_cb;
  s->uninstall = uninstall_cb;
}
