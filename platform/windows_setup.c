/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR Windows game setup installer stub.
 *
 * TMG appends the exported game executable, a UTF-8 key=value config block and
 * a 48-byte footer (magic TMRSU001 + offsets/sizes) to this stub. Running the
 * resulting <name>-setup.exe installs the game under
 * %USERPROFILE%\<Studio Name>\<name>, creates Desktop / Start Menu shortcuts
 * with selectable options, shows copy progress and optionally launches the
 * game. Supports /S [/no-shortcuts] [/D=<dir>] for automated tests.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <initguid.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define SETUP_FOOTER_SIZE 48
static const unsigned char SETUP_MAGIC[8] = {'T', 'M', 'R', 'S', 'U', '0', '0', '1'};

#define CLIENT_W 640
#define CLIENT_H 460
#define HEADER_H 128

#define IDC_PATH_EDIT 1001
#define IDC_BROWSE 1002
#define IDC_DESKTOP 1003
#define IDC_STARTMENU 1004
#define IDC_LAUNCH 1005
#define IDC_OPEN_FOLDER 1006

#define SHORTCUT_DESKTOP 1
#define SHORTCUT_STARTMENU 2

#define MAX_SETUP_EXTRAS 8
typedef struct {
  wchar_t name[128];
  unsigned __int64 offset;
  unsigned __int64 size;
} SetupExtra;

typedef struct {
  unsigned __int64 payload_offset;
  unsigned __int64 payload_size;
  unsigned __int64 config_offset;
  unsigned __int64 config_size;
  wchar_t studio[256];
  wchar_t name[256];
  wchar_t title[256];
  wchar_t exe[256];
  wchar_t app_id[256];
  wchar_t version[64];
  int extra_count;
  SetupExtra extras[MAX_SETUP_EXTRAS];
} SetupConfig;

static unsigned __int64 rd64(const unsigned char *p) {
  unsigned __int64 v = 0;
  for (int i = 7; i >= 0; i--) v = (v << 8) | p[i];
  return v;
}

static void utf8_to_wide(const char *in, wchar_t *out, int out_count) {
  if (!out || out_count <= 0) return;
  out[0] = 0;
  if (!in) return;
  MultiByteToWideChar(CP_UTF8, 0, in, -1, out, out_count);
}

static int read_setup_footer(const wchar_t *self, SetupConfig *cfg, char **config_text) {
  FILE *f = _wfopen(self, L"rb");
  if (!f) return 0;
  if (_fseeki64(f, 0, SEEK_END) != 0) { fclose(f); return 0; }
  __int64 size = _ftelli64(f);
  if (size < SETUP_FOOTER_SIZE) { fclose(f); return 0; }
  if (_fseeki64(f, size - SETUP_FOOTER_SIZE, SEEK_SET) != 0) { fclose(f); return 0; }
  unsigned char footer[SETUP_FOOTER_SIZE];
  if (fread(footer, 1, SETUP_FOOTER_SIZE, f) != SETUP_FOOTER_SIZE) { fclose(f); return 0; }
  if (memcmp(footer, SETUP_MAGIC, 8) != 0) { fclose(f); return 0; }
  cfg->payload_offset = rd64(footer + 8);
  cfg->payload_size = rd64(footer + 16);
  cfg->config_offset = rd64(footer + 24);
  cfg->config_size = rd64(footer + 32);
  if (cfg->payload_offset > (unsigned __int64)size || cfg->payload_size > (unsigned __int64)size ||
      cfg->config_offset > (unsigned __int64)size || cfg->config_size > (unsigned __int64)size ||
      cfg->payload_offset + cfg->payload_size > (unsigned __int64)size ||
      cfg->config_offset + cfg->config_size > (unsigned __int64)size ||
      cfg->config_size > 1024 * 1024) {
    fclose(f); return 0;
  }
  char *text = (char *)malloc((size_t)cfg->config_size + 1);
  if (!text) { fclose(f); return 0; }
  if (_fseeki64(f, (__int64)cfg->config_offset, SEEK_SET) != 0 ||
      fread(text, 1, (size_t)cfg->config_size, f) != cfg->config_size) {
    free(text); fclose(f); return 0;
  }
  fclose(f);
  text[cfg->config_size] = 0;
  *config_text = text;
  return 1;
}

static int safe_extra_name(const wchar_t *name) {
  if (!name || !name[0]) return 0;
  if (wcscmp(name, L".") == 0 || wcscmp(name, L"..") == 0) return 0;
  for (const wchar_t *p = name; *p; p++) {
    if (*p == L'\\' || *p == L'/' || *p == L':' || *p == L'*' || *p == L'?' || *p == L'"' || *p == L'<' || *p == L'>' || *p == L'|') return 0;
  }
  return wcsstr(name, L"..") == NULL;
}

static void parse_config(SetupConfig *cfg, char *text) {
  cfg->studio[0] = cfg->name[0] = cfg->title[0] = cfg->exe[0] = cfg->app_id[0] = cfg->version[0] = 0;
  cfg->extra_count = 0;
  for (int i = 0; i < MAX_SETUP_EXTRAS; i++) { cfg->extras[i].name[0] = 0; cfg->extras[i].offset = 0; cfg->extras[i].size = 0; }
  char *line = text;
  while (line && *line) {
    char *nl = strchr(line, '\n');
    if (nl) *nl = 0;
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' ')) line[--len] = 0;
    char *eq = strchr(line, '=');
    if (eq) {
      *eq = 0;
      const char *k = line, *v = eq + 1;
      if (strcmp(k, "studioName") == 0) utf8_to_wide(v, cfg->studio, 256);
      else if (strcmp(k, "name") == 0) utf8_to_wide(v, cfg->name, 256);
      else if (strcmp(k, "title") == 0) utf8_to_wide(v, cfg->title, 256);
      else if (strcmp(k, "exeName") == 0) utf8_to_wide(v, cfg->exe, 256);
      else if (strcmp(k, "appId") == 0) utf8_to_wide(v, cfg->app_id, 256);
      else if (strcmp(k, "versionName") == 0) utf8_to_wide(v, cfg->version, 64);
      else if (strcmp(k, "extraCount") == 0) {
        int n = atoi(v);
        if (n >= 0 && n <= MAX_SETUP_EXTRAS) cfg->extra_count = n;
      } else if (strncmp(k, "extra", 5) == 0 && k[5] >= '0' && k[5] <= '9') {
        char *endp = NULL;
        long idx = strtol(k + 5, &endp, 10);
        if (idx >= 0 && idx < MAX_SETUP_EXTRAS && endp) {
          if (strcmp(endp, "Name") == 0) {
            wchar_t temp[128];
            utf8_to_wide(v, temp, 128);
            if (safe_extra_name(temp)) wcscpy(cfg->extras[idx].name, temp);
            else cfg->extras[idx].name[0] = 0;
          } else if (strcmp(endp, "Offset") == 0) {
            cfg->extras[idx].offset = _strtoui64(v, NULL, 10);
          } else if (strcmp(endp, "Size") == 0) {
            cfg->extras[idx].size = _strtoui64(v, NULL, 10);
          }
        }
      }
    }
    line = nl ? nl + 1 : NULL;
  }
  if (!cfg->studio[0]) wcscpy(cfg->studio, L"Time And Time Studio");
  if (!cfg->title[0]) wcscpy(cfg->title, cfg->name[0] ? cfg->name : L"Game");
  if (!cfg->name[0]) wcscpy(cfg->name, cfg->title);
  if (!cfg->exe[0]) {
    _snwprintf(cfg->exe, 256, L"%ls.exe", cfg->name);
    cfg->exe[255] = 0;
  }
}

static void join_path(wchar_t *out, size_t cap, const wchar_t *a, const wchar_t *b) {
  if (!out || cap == 0) return;
  if (!a || !*a) _snwprintf(out, cap, L"%s", b ? b : L"");
  else if (!b || !*b) _snwprintf(out, cap, L"%s", a);
  else {
    size_t len = wcslen(a);
    if (len > 0 && (a[len - 1] == L'\\' || a[len - 1] == L'/')) _snwprintf(out, cap, L"%s%s", a, b);
    else _snwprintf(out, cap, L"%s\\%s", a, b);
  }
  out[cap - 1] = 0;
}

static int ensure_dir(const wchar_t *path) {
  int rc = SHCreateDirectoryExW(NULL, path, NULL);
  return rc == ERROR_SUCCESS || rc == ERROR_ALREADY_EXISTS || rc == ERROR_FILE_EXISTS;
}

static void delete_tree(const wchar_t *path) {
  DWORD attr = GetFileAttributesW(path);
  if (attr == INVALID_FILE_ATTRIBUTES) return;
  if (!(attr & FILE_ATTRIBUTE_DIRECTORY)) { DeleteFileW(path); return; }
  wchar_t pattern[4096];
  join_path(pattern, 4096, path, L"*");
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW(pattern, &fd);
  if (h != INVALID_HANDLE_VALUE) {
    do {
      if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
      wchar_t child[4096];
      join_path(child, 4096, path, fd.cFileName);
      if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) delete_tree(child);
      else {
        SetFileAttributesW(child, FILE_ATTRIBUTE_NORMAL);
        DeleteFileW(child);
      }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
  }
  RemoveDirectoryW(path);
}

static void default_install_dir(const SetupConfig *cfg, wchar_t *out, size_t cap) {
  wchar_t root[2048];
  DWORD n = GetEnvironmentVariableW(L"TMFORGE_GAMES_ROOT", root, 2048);
  if (n == 0 || n >= 2048) {
    wchar_t profile[2048];
    n = GetEnvironmentVariableW(L"USERPROFILE", profile, 2048);
    if (n == 0 || n >= 2048) profile[0] = 0;
    join_path(root, 2048, profile, cfg->studio);
  }
  join_path(out, cap, root, cfg->name);
}

typedef void (*ProgressFn)(int percent, const wchar_t *message, void *ctx);

typedef struct {
  unsigned __int64 offset;
  unsigned __int64 size;
  wchar_t target[4096];
} CopyJob;

static int copy_payload(const wchar_t *self, const SetupConfig *cfg, const wchar_t *dest,
                        ProgressFn progress, void *ctx) {
  if (!ensure_dir(dest)) return 0;
  CopyJob jobs[1 + MAX_SETUP_EXTRAS];
  int count = 0;
  unsigned __int64 total = 0;
  join_path(jobs[count].target, 4096, dest, cfg->exe);
  jobs[count].offset = cfg->payload_offset;
  jobs[count].size = cfg->payload_size;
  total += cfg->payload_size;
  count++;
  for (int i = 0; i < cfg->extra_count && i < MAX_SETUP_EXTRAS; i++) {
    if (!safe_extra_name(cfg->extras[i].name) || cfg->extras[i].size == 0) continue;
    join_path(jobs[count].target, 4096, dest, cfg->extras[i].name);
    jobs[count].offset = cfg->extras[i].offset;
    jobs[count].size = cfg->extras[i].size;
    total += cfg->extras[i].size;
    count++;
  }
  if (total == 0) total = 1;
  FILE *in = _wfopen(self, L"rb");
  if (!in) return 0;
  if (_fseeki64(in, 0, SEEK_END) != 0) { fclose(in); return 0; }
  __int64 file_size = _ftelli64(in);
  for (int i = 0; i < count; i++) {
    if ((__int64)jobs[i].offset < 0 || (__int64)(jobs[i].offset + jobs[i].size) > file_size || jobs[i].offset + jobs[i].size < jobs[i].offset) {
      fclose(in); return 0;
    }
  }
  unsigned __int64 copied = 0;
  int last_percent = -1;
  int ok = 1;
  for (int i = 0; i < count && ok; i++) {
    FILE *out = _wfopen(jobs[i].target, L"wb");
    if (!out) { ok = 0; break; }
    if (_fseeki64(in, (__int64)jobs[i].offset, SEEK_SET) != 0) { fclose(out); ok = 0; break; }
    unsigned char buffer[65536];
    unsigned __int64 remaining = jobs[i].size;
    while (remaining > 0) {
      size_t want = remaining > sizeof(buffer) ? sizeof(buffer) : (size_t)remaining;
      size_t got = fread(buffer, 1, want, in);
      if (got != want) { ok = 0; break; }
      if (fwrite(buffer, 1, got, out) != got) { ok = 0; break; }
      remaining -= got;
      copied += got;
      if (progress) {
        int percent = (int)((copied * 100) / total);
        if (percent != last_percent) {
          last_percent = percent;
          progress(percent, L"Copying game files...", ctx);
        }
      }
    }
    fclose(out);
    if (!ok) DeleteFileW(jobs[i].target);
  }
  fclose(in);
  if (ok && progress) progress(100, L"Finishing installation...", ctx);
  return ok;
}

static int create_shortcut(const wchar_t *link_path, const wchar_t *target, const wchar_t *workdir,
                           const wchar_t *description) {
  IShellLinkW *sl = NULL;
  HRESULT hr = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IShellLinkW, (void **)&sl);
  if (FAILED(hr) || !sl) return 0;
  sl->lpVtbl->SetPath(sl, target);
  sl->lpVtbl->SetWorkingDirectory(sl, workdir);
  sl->lpVtbl->SetDescription(sl, description);
  sl->lpVtbl->SetIconLocation(sl, target, 0);
  IPersistFile *pf = NULL;
  hr = sl->lpVtbl->QueryInterface(sl, &IID_IPersistFile, (void **)&pf);
  if (SUCCEEDED(hr) && pf) {
    hr = pf->lpVtbl->Save(pf, link_path, TRUE);
    pf->lpVtbl->Release(pf);
  }
  sl->lpVtbl->Release(sl);
  return SUCCEEDED(hr);
}

static void safe_shortcut_name(const wchar_t *title, wchar_t *out, size_t cap) {
  size_t i = 0;
  for (; title[i] && i + 1 < cap; i++) {
    wchar_t c = title[i];
    if (wcschr(L"\\/:*?\"<>|", c)) c = L'-';
    out[i] = c;
  }
  out[i] = 0;
  while (i > 0 && (out[i - 1] == L' ' || out[i - 1] == L'.')) out[--i] = 0;
  if (!out[0]) _snwprintf(out, cap, L"Game");
}

static int create_shortcuts(const SetupConfig *cfg, const wchar_t *dest, int mask) {
  if (!mask) return 1;
  wchar_t target[4096], safe_title[512], link_name[512];
  join_path(target, 4096, dest, cfg->exe);
  safe_shortcut_name(cfg->title, safe_title, 512);
  _snwprintf(link_name, 512, L"%s.lnk", safe_title);
  const int folders[] = {CSIDL_DESKTOPDIRECTORY, CSIDL_PROGRAMS};
  const int flags[] = {SHORTCUT_DESKTOP, SHORTCUT_STARTMENU};
  for (int i = 0; i < 2; i++) {
    if (!(mask & flags[i])) continue;
    wchar_t folder[MAX_PATH];
    if (FAILED(SHGetFolderPathW(NULL, folders[i], NULL, SHGFP_TYPE_CURRENT, folder))) continue;
    if (!ensure_dir(folder)) continue;
    wchar_t link_path[4096];
    join_path(link_path, 4096, folder, link_name);
    create_shortcut(link_path, target, dest, cfg->title);
  }
  return 1;
}

static int install_game(const wchar_t *self, const SetupConfig *cfg, const wchar_t *dest, int shortcut_mask,
                        ProgressFn progress, void *ctx) {
  if (progress) progress(0, L"Preparing install folder...", ctx);
  delete_tree(dest);
  if (!copy_payload(self, cfg, dest, progress, ctx)) return 0;
  if (progress) progress(100, L"Creating shortcuts...", ctx);
  if (shortcut_mask) create_shortcuts(cfg, dest, shortcut_mask);
  return 1;
}

static void launch_game(const SetupConfig *cfg, const wchar_t *dest) {
  wchar_t target[4096];
  join_path(target, 4096, dest, cfg->exe);
  ShellExecuteW(NULL, L"open", target, NULL, dest, SW_SHOWNORMAL);
}

static void open_folder(const wchar_t *dest) {
  ShellExecuteW(NULL, L"open", L"explorer.exe", dest, NULL, SW_SHOWNORMAL);
}

/* ---------- UI ---------- */

typedef struct {
  const wchar_t *self;
  const SetupConfig *cfg;
  wchar_t default_dest[2048];
  wchar_t installed_dest[2048];
  HWND edit, browse_btn, desktop_check, start_check, launch_check, status_label;
  HWND install_btn, cancel_btn, open_btn;
  HBRUSH white_brush;
  HBRUSH track_brush;
  HFONT font_title, font_sub, font_section, font_body, font_button, font_done;
  HICON header_icon;
  int state; /* 0 ready, 1 installing, 2 done */
  int progress;
  wchar_t status_text[256];
  int shortcut_mask;
  int launched_checked;
} SetupUi;

enum { STATE_READY = 0, STATE_INSTALLING = 1, STATE_DONE = 2 };

static RECT rect_xywh(int x, int y, int w, int h) {
  RECT r; r.left = x; r.top = y; r.right = x + w; r.bottom = y + h; return r;
}

static void fill_rect(HDC dc, int x, int y, int w, int h, COLORREF color) {
  RECT r = rect_xywh(x, y, w, h);
  HBRUSH b = CreateSolidBrush(color);
  FillRect(dc, &r, b);
  DeleteObject(b);
}

static void draw_round_rect(HDC dc, int x, int y, int w, int h, int radius, COLORREF fill, COLORREF border) {
  RECT r = rect_xywh(x, y, w, h);
  HBRUSH b = CreateSolidBrush(fill);
  HPEN pen = CreatePen(PS_SOLID, 1, border);
  HGDIOBJ oldb = SelectObject(dc, b);
  HGDIOBJ oldp = SelectObject(dc, pen);
  RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
  SelectObject(dc, oldb);
  SelectObject(dc, oldp);
  DeleteObject(b);
  DeleteObject(pen);
}

static void draw_text_line(HDC dc, int x, int y, int w, int h, const wchar_t *text, HFONT font, COLORREF color, UINT flags) {
  if (!text) return;
  RECT r = rect_xywh(x, y, w, h);
  HGDIOBJ oldf = SelectObject(dc, font);
  int old_mode = SetBkMode(dc, TRANSPARENT);
  COLORREF old_color = SetTextColor(dc, color);
  DrawTextW(dc, text, -1, &r, flags);
  SetTextColor(dc, old_color);
  SetBkMode(dc, old_mode);
  SelectObject(dc, oldf);
}

static HFONT make_font(int height, int weight) {
  return CreateFontW(-height, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                     DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                     CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
}

static int pick_folder(HWND owner, wchar_t *out, size_t cap) {
  IFileDialog *dlg = NULL;
  HRESULT hr = CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IFileOpenDialog, (void **)&dlg);
  if (FAILED(hr) || !dlg) return 0;
  DWORD options = 0;
  dlg->lpVtbl->GetOptions(dlg, &options);
  dlg->lpVtbl->SetOptions(dlg, options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
  int ok = 0;
  hr = dlg->lpVtbl->Show(dlg, owner);
  if (SUCCEEDED(hr)) {
    IShellItem *item = NULL;
    if (SUCCEEDED(dlg->lpVtbl->GetResult(dlg, &item)) && item) {
      PWSTR path = NULL;
      if (SUCCEEDED(item->lpVtbl->GetDisplayName(item, SIGDN_FILESYSPATH, &path)) && path) {
        wcsncpy(out, path, cap - 1);
        out[cap - 1] = 0;
        CoTaskMemFree(path);
        ok = 1;
      }
      item->lpVtbl->Release(item);
    }
  }
  dlg->lpVtbl->Release(dlg);
  return ok;
}

static void set_window_text_safe(HWND hwnd, const wchar_t *text) {
  if (hwnd) SetWindowTextW(hwnd, text ? text : L"");
}

static void apply_state_visibility(SetupUi *ui) {
  int ready = ui->state == STATE_READY;
  int installing = ui->state == STATE_INSTALLING;
  int done = ui->state == STATE_DONE;
  ShowWindow(ui->edit, ready ? SW_SHOW : SW_HIDE);
  ShowWindow(ui->browse_btn, (ready && !installing) ? SW_SHOW : SW_HIDE);
  ShowWindow(ui->desktop_check, ready ? SW_SHOW : SW_HIDE);
  ShowWindow(ui->start_check, ready ? SW_SHOW : SW_HIDE);
  ShowWindow(ui->launch_check, (ready || done) ? SW_SHOW : SW_HIDE);
  ShowWindow(ui->cancel_btn, ready ? SW_SHOW : SW_HIDE);
  ShowWindow(ui->install_btn, SW_SHOW);
  ShowWindow(ui->open_btn, done ? SW_SHOW : SW_HIDE);
  EnableWindow(ui->edit, ready ? TRUE : FALSE);
  EnableWindow(ui->browse_btn, ready ? TRUE : FALSE);
  EnableWindow(ui->desktop_check, ready ? TRUE : FALSE);
  EnableWindow(ui->start_check, ready ? TRUE : FALSE);
  EnableWindow(ui->launch_check, (ready || done) ? TRUE : FALSE);
  EnableWindow(ui->open_btn, done ? TRUE : FALSE);
  EnableWindow(ui->cancel_btn, ready ? TRUE : FALSE);
  EnableWindow(ui->install_btn, installing ? FALSE : TRUE);
  set_window_text_safe(ui->install_btn, done ? L"Finish" : L"Install");
  if (done) {
    MoveWindow(ui->launch_check, 32, 304, 560, 26, TRUE);
  } else {
    MoveWindow(ui->launch_check, 32, 292, 560, 26, TRUE);
  }
  InvalidateRect(GetParent(ui->install_btn), NULL, FALSE);
}

static void install_progress_cb(int percent, const wchar_t *message, void *ctx) {
  SetupUi *ui = (SetupUi *)ctx;
  if (percent < 0) percent = 0;
  if (percent > 100) percent = 100;
  ui->progress = percent;
  if (message) {
    wcsncpy(ui->status_text, message, 255);
    ui->status_text[255] = 0;
  }
  MSG msg;
  while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
    if (msg.message == WM_QUIT) continue;
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  HWND parent = GetParent(ui->install_btn);
  if (parent) {
    InvalidateRect(parent, NULL, FALSE);
    UpdateWindow(parent);
  }
  Sleep(4);
}

static int shortcuts_mask_from_ui(SetupUi *ui) {
  int mask = 0;
  if (SendMessageW(ui->desktop_check, BM_GETCHECK, 0, 0) == BST_CHECKED) mask |= SHORTCUT_DESKTOP;
  if (SendMessageW(ui->start_check, BM_GETCHECK, 0, 0) == BST_CHECKED) mask |= SHORTCUT_STARTMENU;
  return mask;
}

static LRESULT draw_owner_button(const DRAWITEMSTRUCT *dis) {
  if (!dis || dis->CtlType != ODT_BUTTON) return 0;
  int id = (int)dis->CtlID;
  int primary = (id == IDOK);
  int disabled = (dis->itemState & ODS_DISABLED) != 0;
  int pressed = (dis->itemState & ODS_SELECTED) != 0;
  int hover = (dis->itemState & ODS_HOTLIGHT) != 0;
  HDC dc = dis->hDC;
  RECT r = dis->rcItem;
  COLORREF bg, fg, border;
  if (primary) {
    bg = disabled ? RGB(246, 190, 160) : (pressed ? RGB(226, 95, 16) : (hover ? RGB(255, 142, 72) : RGB(255, 117, 31)));
    fg = RGB(255, 255, 255);
    border = bg;
  } else {
    bg = disabled ? RGB(248, 249, 251) : (pressed ? RGB(233, 236, 241) : (hover ? RGB(246, 247, 249) : RGB(255, 255, 255)));
    fg = disabled ? RGB(156, 163, 175) : RGB(31, 41, 55);
    border = RGB(209, 213, 219);
  }
  fill_rect(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, RGB(255, 255, 255));
  draw_round_rect(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, 12, bg, border);
  wchar_t text[128] = {0};
  GetWindowTextW(dis->hwndItem, text, 128);
  HFONT font = NULL;
  /* Buttons need a slightly bolder face; use a cached NULL-safe creation. */
  font = make_font(15, FW_SEMIBOLD);
  HGDIOBJ oldf = SelectObject(dc, font);
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, fg);
  DrawTextW(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  SelectObject(dc, oldf);
  DeleteObject(font);
  if (dis->itemState & ODS_FOCUS) {
    RECT fr = r;
    InflateRect(&fr, -4, -4);
    DrawFocusRect(dc, &fr);
  }
  return 1;
}

static void ui_begin_install(SetupUi *ui, HWND hwnd);

static LRESULT CALLBACK setup_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  SetupUi *ui = (SetupUi *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
  switch (msg) {
    case WM_CREATE: {
      CREATESTRUCTW *cs = (CREATESTRUCTW *)lp;
      ui = (SetupUi *)cs->lpCreateParams;
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)ui);
      HINSTANCE inst = cs->hInstance;
      ui->white_brush = CreateSolidBrush(RGB(255, 255, 255));
      ui->track_brush = CreateSolidBrush(RGB(229, 231, 235));
      ui->font_title = make_font(27, FW_BOLD);
      ui->font_sub = make_font(15, FW_NORMAL);
      ui->font_section = make_font(12, FW_SEMIBOLD);
      ui->font_body = make_font(15, FW_NORMAL);
      ui->font_button = make_font(15, FW_SEMIBOLD);
      ui->font_done = make_font(25, FW_BOLD);
      ui->header_icon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, 64, 64, LR_DEFAULTCOLOR);

      ui->edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", ui->default_dest,
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                 32, 168, 496, 32, hwnd, (HMENU)IDC_PATH_EDIT, inst, NULL);
      ui->browse_btn = CreateWindowExW(0, L"BUTTON", L"Browse...",
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                       536, 168, 72, 32, hwnd, (HMENU)IDC_BROWSE, inst, NULL);
      ui->desktop_check = CreateWindowExW(0, L"BUTTON", L"Create a Desktop shortcut",
                                          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                                          32, 232, 560, 24, hwnd, (HMENU)IDC_DESKTOP, inst, NULL);
      ui->start_check = CreateWindowExW(0, L"BUTTON", L"Create a Start Menu shortcut",
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                                        32, 260, 560, 24, hwnd, (HMENU)IDC_STARTMENU, inst, NULL);
      ui->launch_check = CreateWindowExW(0, L"BUTTON", L"Launch game after installation",
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                                         32, 292, 560, 26, hwnd, (HMENU)IDC_LAUNCH, inst, NULL);
      ui->open_btn = CreateWindowExW(0, L"BUTTON", L"Open Folder",
                                     WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                                     336, 406, 116, 38, hwnd, (HMENU)IDC_OPEN_FOLDER, inst, NULL);
      ui->install_btn = CreateWindowExW(0, L"BUTTON", L"Install",
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                        464, 406, 144, 38, hwnd, (HMENU)IDOK, inst, NULL);
      ui->cancel_btn = CreateWindowExW(0, L"BUTTON", L"Cancel",
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                       348, 406, 104, 38, hwnd, (HMENU)IDCANCEL, inst, NULL);
      SendMessageW(ui->edit, EM_SETLIMITTEXT, 2047, 0);
      SendMessageW(ui->desktop_check, BM_SETCHECK, (ui->shortcut_mask & SHORTCUT_DESKTOP) ? BST_CHECKED : BST_UNCHECKED, 0);
      SendMessageW(ui->start_check, BM_SETCHECK, (ui->shortcut_mask & SHORTCUT_STARTMENU) ? BST_CHECKED : BST_UNCHECKED, 0);
      SendMessageW(ui->launch_check, BM_SETCHECK, BST_CHECKED, 0);
      HFONT body = ui->font_body;
      HWND controls[] = {ui->edit, ui->browse_btn, ui->desktop_check, ui->start_check, ui->launch_check, ui->open_btn, ui->install_btn, ui->cancel_btn};
      for (int i = 0; i < 8; i++) SendMessageW(controls[i], WM_SETFONT, (WPARAM)body, TRUE);
      /* Give the title text controls the proper font via owner draw/paint. */
      ui->state = STATE_READY;
      ui->progress = 0;
      wcscpy(ui->status_text, L"Ready to install.");
      apply_state_visibility(ui);
      return 0;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
      HDC dc = (HDC)wp;
      SetTextColor(dc, RGB(17, 24, 39));
      SetBkColor(dc, RGB(255, 255, 255));
      return (LRESULT)ui->white_brush;
    }
    case WM_DRAWITEM:
      return draw_owner_button((const DRAWITEMSTRUCT *)lp);
    case WM_COMMAND: {
      if (!ui) return 0;
      int id = LOWORD(wp);
      int code = HIWORD(wp);
      if (id == IDC_BROWSE && code == BN_CLICKED) {
        if (ui->state != STATE_READY) return 0;
        wchar_t picked[2048];
        if (pick_folder(hwnd, picked, 2048)) SetWindowTextW(ui->edit, picked);
        return 0;
      }
      if (id == IDC_OPEN_FOLDER && code == BN_CLICKED) {
        if (ui->state == STATE_DONE) open_folder(ui->installed_dest);
        return 0;
      }
      if (id == IDOK && code == BN_CLICKED) {
        if (ui->state == STATE_READY) {
          ui_begin_install(ui, hwnd);
        } else if (ui->state == STATE_DONE) {
          if (SendMessageW(ui->launch_check, BM_GETCHECK, 0, 0) == BST_CHECKED) {
            launch_game(ui->cfg, ui->installed_dest);
          }
          DestroyWindow(hwnd);
        }
        return 0;
      }
      if (id == IDCANCEL && code == BN_CLICKED) {
        if (ui->state != STATE_INSTALLING) DestroyWindow(hwnd);
        return 0;
      }
      return 0;
    }
    case WM_CLOSE:
      if (ui && ui->state == STATE_INSTALLING) return 0;
      DestroyWindow(hwnd);
      return 0;
    case WM_DESTROY:
      if (ui) {
        if (ui->header_icon) DestroyIcon(ui->header_icon);
        if (ui->white_brush) DeleteObject(ui->white_brush);
        if (ui->track_brush) DeleteObject(ui->track_brush);
        if (ui->font_title) DeleteObject(ui->font_title);
        if (ui->font_sub) DeleteObject(ui->font_sub);
        if (ui->font_section) DeleteObject(ui->font_section);
        if (ui->font_body) DeleteObject(ui->font_body);
        if (ui->font_button) DeleteObject(ui->font_button);
        if (ui->font_done) DeleteObject(ui->font_done);
      }
      PostQuitMessage(0);
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(hwnd, &ps);
      RECT cr;
      GetClientRect(hwnd, &cr);
      int W = cr.right - cr.left, H = cr.bottom - cr.top;
      HDC mem = CreateCompatibleDC(dc);
      HBITMAP bmp = CreateCompatibleBitmap(dc, W, H);
      HGDIOBJ oldbmp = SelectObject(mem, bmp);
      fill_rect(mem, 0, 0, W, H, RGB(255, 255, 255));
      /* Header */
      fill_rect(mem, 0, 0, W, HEADER_H, RGB(21, 23, 28));
      fill_rect(mem, 0, HEADER_H - 4, W, 4, RGB(255, 117, 31));
      if (ui) {
        if (ui->header_icon) {
          DrawIconEx(mem, 32, 30, ui->header_icon, 64, 64, 0, NULL, DI_NORMAL);
        } else {
          draw_round_rect(mem, 32, 30, 64, 64, 18, RGB(255, 117, 31), RGB(255, 117, 31));
          wchar_t letter[2] = { ui->cfg->title[0] ? ui->cfg->title[0] : L'G', 0 };
          draw_text_line(mem, 32, 30, 64, 64, letter, ui->font_done, RGB(255, 255, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        draw_text_line(mem, 116, 24, 500, 42, ui->cfg->title, ui->font_title, RGB(255, 255, 255),
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        wchar_t sub[512];
        if (ui->cfg->version[0]) _snwprintf(sub, 512, L"Version %ls  \x2022  %ls", ui->cfg->version, ui->cfg->studio);
        else _snwprintf(sub, 512, L"%ls", ui->cfg->studio);
        sub[511] = 0;
        draw_text_line(mem, 118, 72, 490, 26, sub, ui->font_sub, RGB(183, 189, 203), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        const wchar_t *badge = L"GAME INSTALLER";
        draw_text_line(mem, 440, 20, 168, 20, badge, ui->font_section, RGB(120, 128, 145), DT_RIGHT | DT_SINGLELINE);

        if (ui->state == STATE_READY || ui->state == STATE_INSTALLING) {
          draw_text_line(mem, 32, 144, 576, 18, L"INSTALL LOCATION", ui->font_section, RGB(107, 114, 128), DT_LEFT | DT_SINGLELINE);
          draw_text_line(mem, 32, 216, 576, 18, L"OPTIONS", ui->font_section, RGB(107, 114, 128), DT_LEFT | DT_SINGLELINE);
          /* Footer separator */
          fill_rect(mem, 32, 388, 576, 1, RGB(229, 231, 235));
          if (ui->state == STATE_READY) {
            draw_text_line(mem, 32, 328, 576, 22,
                           L"Installs for the current user. No administrator rights required.",
                           ui->font_body, RGB(107, 114, 128), DT_LEFT | DT_SINGLELINE);
          } else {
            /* Progress track + fill */
            draw_round_rect(mem, 32, 332, 576, 10, 8, RGB(229, 231, 235), RGB(229, 231, 235));
            int pw = (576 * ui->progress) / 100;
            if (pw > 0) {
              if (pw < 10) pw = 10;
              draw_round_rect(mem, 32, 332, pw, 10, 8, RGB(255, 117, 31), RGB(255, 117, 31));
            }
            wchar_t status[320];
            _snwprintf(status, 320, L"%ls %d%%", ui->status_text, ui->progress);
            status[319] = 0;
            draw_text_line(mem, 32, 350, 576, 22, status, ui->font_body, RGB(55, 65, 81), DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
          }
        } else if (ui->state == STATE_DONE) {
          /* Success mark */
          HBRUSH gb = CreateSolidBrush(RGB(22, 163, 74));
          HPEN gp = CreatePen(PS_SOLID, 1, RGB(22, 163, 74));
          HGDIOBJ ob = SelectObject(mem, gb), op = SelectObject(mem, gp);
          Ellipse(mem, 32, 156, 76, 200);
          SelectObject(mem, ob); SelectObject(mem, op);
          DeleteObject(gb); DeleteObject(gp);
          HPEN checkPen = CreatePen(PS_SOLID, 4, RGB(255, 255, 255));
          HGDIOBJ oldp = SelectObject(mem, checkPen);
          MoveToEx(mem, 43, 179, NULL); LineTo(mem, 52, 188); LineTo(mem, 66, 168);
          SelectObject(mem, oldp); DeleteObject(checkPen);
          draw_text_line(mem, 92, 154, 500, 36, L"Installation complete", ui->font_done, RGB(17, 24, 39), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
          wchar_t line[2300];
          _snwprintf(line, 2300, L"%ls has been installed to:", ui->cfg->title);
          line[2299] = 0;
          draw_text_line(mem, 92, 194, 510, 24, line, ui->font_body, RGB(107, 114, 128), DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
          draw_text_line(mem, 32, 224, 576, 48, ui->installed_dest, ui->font_body, RGB(17, 24, 39), DT_LEFT | DT_WORDBREAK);
          const wchar_t *note = NULL;
          if (ui->shortcut_mask == (SHORTCUT_DESKTOP | SHORTCUT_STARTMENU)) note = L"Desktop and Start Menu shortcuts were created.";
          else if (ui->shortcut_mask == SHORTCUT_DESKTOP) note = L"A Desktop shortcut was created.";
          else if (ui->shortcut_mask == SHORTCUT_STARTMENU) note = L"A Start Menu shortcut was created.";
          else note = L"No shortcuts were created.";
          draw_text_line(mem, 32, 272, 576, 22, note, ui->font_body, RGB(107, 114, 128), DT_LEFT | DT_SINGLELINE);
          fill_rect(mem, 32, 388, 576, 1, RGB(229, 231, 235));
        }
      }
      BitBlt(dc, 0, 0, W, H, mem, 0, 0, SRCCOPY);
      SelectObject(mem, oldbmp);
      DeleteObject(bmp);
      DeleteDC(mem);
      EndPaint(hwnd, &ps);
      return 0;
    }
    default:
      break;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

static void ui_begin_install(SetupUi *ui, HWND hwnd) {
  wchar_t dest[2048];
  GetWindowTextW(ui->edit, dest, 2048);
  if (!dest[0]) {
    MessageBoxW(hwnd, L"Choose an install folder.", L"Game Setup", MB_OK | MB_ICONWARNING);
    return;
  }
  ui->shortcut_mask = shortcuts_mask_from_ui(ui);
  ui->launched_checked = SendMessageW(ui->launch_check, BM_GETCHECK, 0, 0) == BST_CHECKED;
  ui->state = STATE_INSTALLING;
  ui->progress = 0;
  wcscpy(ui->status_text, L"Preparing install folder...");
  apply_state_visibility(ui);
  SetFocus(ui->install_btn);
  UpdateWindow(hwnd);
  (void)ui->launched_checked;
  int ok = install_game(ui->self, ui->cfg, dest, ui->shortcut_mask, install_progress_cb, ui);
  if (!ok) {
    ui->state = STATE_READY;
    apply_state_visibility(ui);
    MessageBoxW(hwnd, L"Could not install the game. Check the install folder and try again.", L"Game Setup", MB_OK | MB_ICONERROR);
    return;
  }
  wcsncpy(ui->installed_dest, dest, 2047);
  ui->installed_dest[2047] = 0;
  ui->state = STATE_DONE;
  ui->progress = 100;
  SendMessageW(ui->launch_check, BM_SETCHECK, ui->launched_checked ? BST_CHECKED : BST_UNCHECKED, 0);
  apply_state_visibility(ui);
  InvalidateRect(hwnd, NULL, FALSE);
  UpdateWindow(hwnd);
  SetFocus(ui->install_btn);
}

static int parse_dir_arg(const wchar_t *arg, wchar_t *out, size_t cap) {
  const wchar_t *p = arg;
  if (_wcsnicmp(p, L"/D=", 3) == 0) p += 3;
  else if (_wcsnicmp(p, L"--dir=", 6) == 0) p += 6;
  else return 0;
  if (*p == L'"') {
    p++;
    size_t i = 0;
    while (*p && *p != L'"' && i + 1 < cap) out[i++] = *p++;
    out[i] = 0;
  } else {
    wcsncpy(out, p, cap - 1);
    out[cap - 1] = 0;
  }
  return out[0] != 0;
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE prev, LPSTR cmdline, int show) {
  (void)prev; (void)cmdline; (void)show;
  SetProcessDPIAware();
  int silent = 0, shortcuts = SHORTCUT_DESKTOP | SHORTCUT_STARTMENU;
  wchar_t silent_dest[2048] = {0};
  int argc = 0;
  LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (argv) {
    for (int i = 1; i < argc; i++) {
      if (_wcsicmp(argv[i], L"/S") == 0 || _wcsicmp(argv[i], L"/silent") == 0 || _wcsicmp(argv[i], L"--silent") == 0) silent = 1;
      else if (_wcsicmp(argv[i], L"/no-shortcuts") == 0 || _wcsicmp(argv[i], L"--no-shortcuts") == 0) shortcuts = 0;
      else if (parse_dir_arg(argv[i], silent_dest, 2048)) { /* /D=path */ }
    }
  }
  wchar_t self[4096];
  if (GetModuleFileNameW(NULL, self, 4096) == 0) { if (argv) LocalFree(argv); return 2; }
  SetupConfig cfg;
  memset(&cfg, 0, sizeof(cfg));
  char *config_text = NULL;
  if (!read_setup_footer(self, &cfg, &config_text)) {
    if (!silent) MessageBoxW(NULL, L"This installer has no embedded game payload.", L"Game Setup", MB_OK | MB_ICONERROR);
    if (argv) LocalFree(argv);
    return 2;
  }
  parse_config(&cfg, config_text);
  free(config_text);
  CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
  if (silent) {
    wchar_t dest[2048];
    if (silent_dest[0]) wcsncpy(dest, silent_dest, 2048);
    else default_install_dir(&cfg, dest, 2048);
    dest[2047] = 0;
    int ok = install_game(self, &cfg, dest, shortcuts, NULL, NULL);
    if (argv) LocalFree(argv);
    CoUninitialize();
    return ok ? 0 : 1;
  }
  SetupUi ui;
  memset(&ui, 0, sizeof(ui));
  ui.self = self;
  ui.cfg = &cfg;
  ui.shortcut_mask = shortcuts;
  default_install_dir(&cfg, ui.default_dest, 2048);
  HICON icon_big = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                     GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);
  HICON icon_small = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                       GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
  if (!icon_big) icon_big = LoadIconW(hInst, MAKEINTRESOURCEW(1));
  if (!icon_small) icon_small = LoadIconW(hInst, MAKEINTRESOURCEW(1));
  if (!icon_small) icon_small = icon_big;
  if (!icon_big) icon_big = icon_small;
  if (!icon_big) icon_big = LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
  if (!icon_small) icon_small = icon_big;
  WNDCLASSEXW wc;
  memset(&wc, 0, sizeof(wc));
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = setup_wnd_proc;
  wc.hInstance = hInst;
  wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
  wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
  wc.lpszClassName = L"TmgGameSetupWindow";
  wc.hIcon = icon_big;
  wc.hIconSm = icon_small;
  RegisterClassExW(&wc);
  wchar_t title[512];
  _snwprintf(title, 512, L"%ls Setup", cfg.title);
  title[511] = 0;
  RECT wr = rect_xywh(0, 0, CLIENT_W, CLIENT_H);
  DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
  AdjustWindowRectEx(&wr, style, FALSE, WS_EX_APPWINDOW);
  int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
  RECT work;
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
  int wx = work.left + ((work.right - work.left) - ww) / 2;
  int wy = work.top + ((work.bottom - work.top) - wh) / 2;
  HWND hwnd = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, title, style,
                              wx, wy, ww, wh, NULL, NULL, hInst, &ui);
  if (!hwnd) { if (argv) LocalFree(argv); CoUninitialize(); return 3; }
  if (icon_big) SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)icon_big);
  if (icon_small) SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)icon_small);
  ShowWindow(hwnd, SW_SHOWNORMAL);
  UpdateWindow(hwnd);
  SetForegroundWindow(hwnd);
  MSG msg;
  while (GetMessageW(&msg, NULL, 0, 0) > 0) {
    if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE && ui.state != STATE_INSTALLING) {
      DestroyWindow(hwnd);
      continue;
    }
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  if (argv) LocalFree(argv);
  CoUninitialize();
  return 0;
}
