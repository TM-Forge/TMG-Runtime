/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR Windows game setup installer stub.
 *
 * TMG appends the exported game executable, a UTF-8 key=value config block and
 * a 48-byte footer (magic TMRSU001 + offsets/sizes) to this stub. Running the
 * resulting <name>-setup.exe installs the game under
 * %USERPROFILE%\<Studio Name>\<name>, creates Desktop / Start Menu shortcuts
 * and optionally launches the game. Supports /S [/no-shortcuts] for CI tests.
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
} SetupConfig;

static unsigned __int64 rd64(const unsigned char *p) {
  unsigned __int64 v = 0;
  for (int i = 7; i >= 0; i--) v = (v << 8) | p[i];
  return v;
}

static void utf8_to_wide(const char *in, wchar_t *out, int out_count) {
  if (!in || out_count <= 0) return;
  out[0] = 0;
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

static void parse_config(SetupConfig *cfg, char *text) {
  cfg->studio[0] = cfg->name[0] = cfg->title[0] = cfg->exe[0] = cfg->app_id[0] = 0;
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
    }
    line = nl ? nl + 1 : NULL;
  }
  if (!cfg->studio[0]) wcscpy(cfg->studio, L"Time And Time Studio");
  if (!cfg->title[0]) wcscpy(cfg->title, cfg->name[0] ? cfg->name : L"Game");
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

static int copy_payload(const wchar_t *self, const SetupConfig *cfg, const wchar_t *dest) {
  if (!ensure_dir(dest)) return 0;
  wchar_t target[4096];
  join_path(target, 4096, dest, cfg->exe);
  FILE *in = _wfopen(self, L"rb");
  if (!in) return 0;
  if (_fseeki64(in, (__int64)cfg->payload_offset, SEEK_SET) != 0) { fclose(in); return 0; }
  FILE *out = _wfopen(target, L"wb");
  if (!out) { fclose(in); return 0; }
  unsigned char buffer[65536];
  unsigned __int64 remaining = cfg->payload_size;
  int ok = 1;
  while (remaining > 0) {
    size_t want = remaining > sizeof(buffer) ? sizeof(buffer) : (size_t)remaining;
    size_t got = fread(buffer, 1, want, in);
    if (got != want) { ok = 0; break; }
    if (fwrite(buffer, 1, got, out) != got) { ok = 0; break; }
    remaining -= got;
  }
  fclose(out);
  fclose(in);
  if (!ok) DeleteFileW(target);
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

static int create_shortcuts(const SetupConfig *cfg, const wchar_t *dest) {
  wchar_t target[4096], safe_title[512], link_name[512];
  join_path(target, 4096, dest, cfg->exe);
  safe_shortcut_name(cfg->title, safe_title, 512);
  _snwprintf(link_name, 512, L"%s.lnk", safe_title);
  const int folders[] = {CSIDL_DESKTOPDIRECTORY, CSIDL_PROGRAMS};
  for (int i = 0; i < 2; i++) {
    wchar_t folder[MAX_PATH];
    if (FAILED(SHGetFolderPathW(NULL, folders[i], NULL, SHGFP_TYPE_CURRENT, folder))) continue;
    if (!ensure_dir(folder)) continue;
    wchar_t link_path[4096];
    join_path(link_path, 4096, folder, link_name);
    create_shortcut(link_path, target, dest, cfg->title);
  }
  return 1;
}

static int install_game(const wchar_t *self, const SetupConfig *cfg, const wchar_t *dest, int shortcuts) {
  delete_tree(dest);
  if (!copy_payload(self, cfg, dest)) return 0;
  if (shortcuts) create_shortcuts(cfg, dest);
  return 1;
}

static void launch_game(const SetupConfig *cfg, const wchar_t *dest) {
  wchar_t target[4096];
  join_path(target, 4096, dest, cfg->exe);
  ShellExecuteW(NULL, L"open", target, NULL, dest, SW_SHOWNORMAL);
}

typedef struct {
  const wchar_t *self;
  const SetupConfig *cfg;
  wchar_t default_dest[2048];
  HWND edit, install_btn, cancel_btn, launch_check, status;
  int installed;
} SetupUi;

static LRESULT CALLBACK setup_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  SetupUi *ui = (SetupUi *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
  if (msg == WM_CREATE) {
    CREATESTRUCTW *cs = (CREATESTRUCTW *)lp;
    ui = (SetupUi *)cs->lpCreateParams;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)ui);
    HFONT font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    wchar_t line[1024];
    _snwprintf(line, 1024, L"Install %s to:", ui->cfg->title);
    HWND label = CreateWindowExW(0, L"STATIC", line, WS_CHILD | WS_VISIBLE, 18, 16, 504, 22, hwnd, NULL, cs->hInstance, NULL);
    (void)label;
    ui->edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", ui->default_dest,
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                               18, 44, 504, 24, hwnd, (HMENU)101, cs->hInstance, NULL);
    ui->launch_check = CreateWindowExW(0, L"BUTTON", L"Launch game after install",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                                     18, 82, 240, 22, hwnd, (HMENU)103, cs->hInstance, NULL);
    SendMessageW(ui->launch_check, BM_SETCHECK, BST_CHECKED, 0);
    ui->status = CreateWindowExW(0, L"STATIC", L"Ready to install.", WS_CHILD | WS_VISIBLE, 18, 116, 504, 22, hwnd, (HMENU)104, cs->hInstance, NULL);
    ui->install_btn = CreateWindowExW(0, L"BUTTON", L"Install", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 360, 152, 78, 28, hwnd, (HMENU)IDOK, cs->hInstance, NULL);
    ui->cancel_btn = CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 444, 152, 78, 28, hwnd, (HMENU)IDCANCEL, cs->hInstance, NULL);
    HWND children[] = {label, ui->edit, ui->launch_check, ui->status, ui->install_btn, ui->cancel_btn};
    for (int i = 0; i < 6; i++) SendMessageW(children[i], WM_SETFONT, (WPARAM)font, TRUE);
    return 0;
  }
  if (!ui) return DefWindowProcW(hwnd, msg, wp, lp);
  if (msg == WM_COMMAND) {
    int id = LOWORD(wp);
    if (id == IDOK && !ui->installed) {
      wchar_t dest[2048];
      GetWindowTextW(ui->edit, dest, 2048);
      if (!dest[0]) {
        MessageBoxW(hwnd, L"Choose an install folder.", L"Game Setup", MB_OK | MB_ICONWARNING);
        return 0;
      }
      SetWindowTextW(ui->status, L"Installing…");
      EnableWindow(ui->install_btn, FALSE);
      UpdateWindow(hwnd);
      if (install_game(ui->self, ui->cfg, dest, 1)) {
        ui->installed = 1;
        SetWindowTextW(ui->status, L"Installation complete.");
        if (SendMessageW(ui->launch_check, BM_GETCHECK, 0, 0) == BST_CHECKED) launch_game(ui->cfg, dest);
        wchar_t done[2300];
        _snwprintf(done, 2300, L"Installed %s to:\n%s", ui->cfg->title, dest);
        MessageBoxW(hwnd, done, L"Game Setup", MB_OK | MB_ICONINFORMATION);
        DestroyWindow(hwnd);
      } else {
        SetWindowTextW(ui->status, L"Install failed.");
        EnableWindow(ui->install_btn, TRUE);
        MessageBoxW(hwnd, L"Could not install the game. Check the install folder and try again.", L"Game Setup", MB_OK | MB_ICONERROR);
      }
      return 0;
    }
    if (id == IDCANCEL) { DestroyWindow(hwnd); return 0; }
    return 0;
  }
  if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE prev, LPSTR cmdline, int show) {
  (void)prev; (void)cmdline; (void)show;
  int silent = 0, shortcuts = 1;
  int argc = 0;
  LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (argv) {
    for (int i = 1; i < argc; i++) {
      if (_wcsicmp(argv[i], L"/S") == 0 || _wcsicmp(argv[i], L"/silent") == 0 || _wcsicmp(argv[i], L"--silent") == 0) silent = 1;
      else if (_wcsicmp(argv[i], L"/no-shortcuts") == 0 || _wcsicmp(argv[i], L"--no-shortcuts") == 0) shortcuts = 0;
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
    default_install_dir(&cfg, dest, 2048);
    int ok = install_game(self, &cfg, dest, shortcuts);
    if (argv) LocalFree(argv);
    CoUninitialize();
    return ok ? 0 : 1;
  }
  SetupUi ui;
  memset(&ui, 0, sizeof(ui));
  ui.self = self;
  ui.cfg = &cfg;
  default_install_dir(&cfg, ui.default_dest, 2048);
  WNDCLASSW wc;
  memset(&wc, 0, sizeof(wc));
  wc.lpfnWndProc = setup_wnd_proc;
  wc.hInstance = hInst;
  wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
  wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
  wc.lpszClassName = L"TmrGameSetupWindow";
  RegisterClassW(&wc);
  wchar_t title[512];
  _snwprintf(title, 512, L"%s Setup", cfg.title);
  HWND hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME, wc.lpszClassName, title,
                              WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                              CW_USEDEFAULT, CW_USEDEFAULT, 552, 226, NULL, NULL, hInst, &ui);
  if (!hwnd) { if (argv) LocalFree(argv); CoUninitialize(); return 3; }
  MSG msg;
  while (GetMessageW(&msg, NULL, 0, 0) > 0) {
    if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) { DestroyWindow(msg.hwnd); continue; }
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  if (argv) LocalFree(argv);
  CoUninitialize();
  return 0;
}
