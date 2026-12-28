/* SPDX-License-Identifier: GPL-3.0-or-later
 * TMR Windows setup backend: folder picker, shortcuts, launch and dialogs.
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
#include "setup.h"
#include "win32.h"

static void utf8_to_wide(const char *in, wchar_t *out, int count) {
  if (!out || count <= 0) return;
  out[0] = 0;
  if (in) MultiByteToWideChar(CP_UTF8, 0, in, -1, out, count);
}

static void wide_to_utf8(const wchar_t *in, char *out, int count) {
  if (!out || count <= 0) return;
  out[0] = 0;
  if (in) WideCharToMultiByte(CP_UTF8, 0, in, -1, out, count, NULL, NULL);
}

static void join_path(wchar_t *out, size_t cap, const wchar_t *a, const wchar_t *b) {
  if (!out || cap == 0) return;
  if (!a || !*a) { _snwprintf(out, cap, L"%ls", b ? b : L""); out[cap - 1] = 0; return; }
  if (!b || !*b) { _snwprintf(out, cap, L"%ls", a); out[cap - 1] = 0; return; }
  size_t len = wcslen(a);
  if (a[len - 1] == L'\\' || a[len - 1] == L'/') _snwprintf(out, cap, L"%ls%ls", a, b);
  else _snwprintf(out, cap, L"%ls\\%ls", a, b);
  out[cap - 1] = 0;
}

static int ensure_dir(const wchar_t *path) {
  int rc = SHCreateDirectoryExW(NULL, path, NULL);
  return rc == ERROR_SUCCESS || rc == ERROR_ALREADY_EXISTS || rc == ERROR_FILE_EXISTS;
}

static void default_dir_cb(void *ctx, const TmrSetupConfig *cfg, char *out, size_t cap) {
  (void)ctx;
  wchar_t studio[256], name[256], root[2048], profile[2048], dest[4096];
  utf8_to_wide(cfg->studio, studio, 256);
  utf8_to_wide(cfg->name, name, 256);
  DWORD n;
  if (strcmp(cfg->mode, "bundle") == 0) {
    n = GetEnvironmentVariableW(L"TMFORGE_ROOT", root, 2048);
    if (n == 0 || n >= 2048) {
      n = GetEnvironmentVariableW(L"USERPROFILE", profile, 2048);
      if (n == 0 || n >= 2048) profile[0] = 0;
      join_path(root, 2048, profile, L"TM-Forge");
    }
  } else {
    n = GetEnvironmentVariableW(L"TMFORGE_GAMES_ROOT", root, 2048);
    if (n == 0 || n >= 2048) {
      n = GetEnvironmentVariableW(L"USERPROFILE", profile, 2048);
      if (n == 0 || n >= 2048) profile[0] = 0;
      join_path(root, 2048, profile, studio);
    }
  }
  join_path(dest, 4096, root, name);
  wide_to_utf8(dest, out, (int)cap);
}

static const char *browse_folder_cb(void *ctx, const char *current) {
  static char picked_utf8[4096];
  picked_utf8[0] = 0;
  IFileDialog *dlg = NULL;
  HRESULT hr = CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IFileOpenDialog, (void **)&dlg);
  if (FAILED(hr) || !dlg) return picked_utf8;
  DWORD options = 0;
  dlg->lpVtbl->GetOptions(dlg, &options);
  dlg->lpVtbl->SetOptions(dlg, options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
  if (current && *current) {
    wchar_t wcur[4096];
    utf8_to_wide(current, wcur, 4096);
    IShellItem *folder = NULL;
    if (SUCCEEDED(SHCreateItemFromParsingName(wcur, NULL, &IID_IShellItem, (void **)&folder)) && folder) {
      dlg->lpVtbl->SetFolder(dlg, folder);
      folder->lpVtbl->Release(folder);
    }
  }
  HWND owner = (HWND)tmr_win32_hwnd((TmrWin32 *)ctx);
  hr = dlg->lpVtbl->Show(dlg, owner);
  if (SUCCEEDED(hr)) {
    IShellItem *item = NULL;
    if (SUCCEEDED(dlg->lpVtbl->GetResult(dlg, &item)) && item) {
      PWSTR path = NULL;
      if (SUCCEEDED(item->lpVtbl->GetDisplayName(item, SIGDN_FILESYSPATH, &path)) && path) {
        wide_to_utf8(path, picked_utf8, sizeof(picked_utf8));
        CoTaskMemFree(path);
      }
      item->lpVtbl->Release(item);
    }
  }
  dlg->lpVtbl->Release(dlg);
  return picked_utf8;
}

static int create_shortcut_wide(const wchar_t *link_path, const wchar_t *target,
                                const wchar_t *workdir, const wchar_t *description,
                                const wchar_t *icon_path) {
  IShellLinkW *sl = NULL;
  HRESULT hr = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IShellLinkW, (void **)&sl);
  if (FAILED(hr) || !sl) return 0;
  sl->lpVtbl->SetPath(sl, target);
  sl->lpVtbl->SetWorkingDirectory(sl, workdir);
  sl->lpVtbl->SetDescription(sl, description);
  sl->lpVtbl->SetIconLocation(sl, icon_path && *icon_path ? icon_path : target, 0);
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

static void write_uninstall_registry(TmrSetup *s, const wchar_t *dest);
static void create_shortcuts_cb(void *ctx, TmrSetup *s, int desktop, int menu) {
  (void)ctx;
  const TmrSetupConfig *cfg = &s->cfg;
  wchar_t dest[4096], title[256], exe[256], launcher[256], target[4096], icon[4096];
  utf8_to_wide(s->dest, dest, 4096);
  utf8_to_wide(cfg->title, title, 256);
  utf8_to_wide(cfg->exe, exe, 256);
  utf8_to_wide(cfg->launcher, launcher, 256);
  join_path(target, 4096, dest, strcmp(cfg->mode, "bundle") == 0 && launcher[0] ? launcher : exe);
  icon[0] = 0;
  if (strcmp(cfg->mode, "bundle") == 0) {
    wchar_t tma[4096];
    join_path(tma, 4096, dest, L"tma.exe");
    if (GetFileAttributesW(tma) != INVALID_FILE_ATTRIBUTES) wcscpy(icon, tma);
  }
  wchar_t safe[512], link_name[512];
  safe_shortcut_name(title, safe, 512);
  _snwprintf(link_name, 512, L"%ls.lnk", safe);
  link_name[511] = 0;
  const int folders[] = {CSIDL_DESKTOPDIRECTORY, CSIDL_PROGRAMS};
  for (int i = 0; i < 2; i++) {
    if (i == 0 && !desktop) continue;
    if (i == 1 && !menu) continue;
    wchar_t folder[MAX_PATH];
    if (FAILED(SHGetFolderPathW(NULL, folders[i], NULL, SHGFP_TYPE_CURRENT, folder))) continue;
    if (!ensure_dir(folder)) continue;
    wchar_t link_path[4096];
    join_path(link_path, 4096, folder, link_name);
    create_shortcut_wide(link_path, target, dest, title, icon);
  }
  if (strcmp(cfg->mode, "game") == 0) write_uninstall_registry(s, dest);
}

static void launch_cb(void *ctx, TmrSetup *s, const char *dest) {
  (void)ctx;
  const TmrSetupConfig *cfg = &s->cfg;
  char d[4096];
  const char *use_dest = dest && *dest ? dest : s->dest;
  snprintf(d, sizeof(d), "%s", use_dest);
  wchar_t wdest[4096], target[4096], exe[256], launcher[256];
  utf8_to_wide(d, wdest, 4096);
  utf8_to_wide(cfg->exe, exe, 256);
  utf8_to_wide(cfg->launcher, launcher, 256);
  join_path(target, 4096, wdest, strcmp(cfg->mode, "bundle") == 0 && launcher[0] ? launcher : exe);
  ShellExecuteW(NULL, L"open", target, NULL, wdest, SW_SHOWNORMAL);
}

static void open_folder_cb(void *ctx, const char *dest) {
  (void)ctx;
  if (!dest || !*dest) return;
  wchar_t wdest[4096];
  utf8_to_wide(dest, wdest, 4096);
  ShellExecuteW(NULL, L"open", L"explorer.exe", wdest, NULL, SW_SHOWNORMAL);
}

static void window_cb(void *ctx, const char *action) {
  tmr_win32_window_action((TmrWin32 *)ctx, action);
}

static int is_maximized_cb(void *ctx) {
  return tmr_win32_is_maximized((TmrWin32 *)ctx);
}

static const char *take_text_cb(void *ctx) {
  if (!ctx) return "";
  return tmr_win32_take_text((TmrWin32 *)ctx);
}

static void delete_shortcuts_for_cb(void *ctx, TmrSetup *s) {
  (void)ctx;
  wchar_t title[256], safe[512], link_name[512], folder[MAX_PATH], link_path[4096];
  utf8_to_wide(s->cfg.title, title, 256);
  safe_shortcut_name(title, safe, 512);
  _snwprintf(link_name, 512, L"%ls.lnk", safe);
  link_name[511] = 0;
  const int folders[] = {CSIDL_DESKTOPDIRECTORY, CSIDL_PROGRAMS};
  for (int i = 0; i < 2; i++) {
    if (FAILED(SHGetFolderPathW(NULL, folders[i], NULL, SHGFP_TYPE_CURRENT, folder))) continue;
    join_path(link_path, 4096, folder, link_name);
    DeleteFileW(link_path);
  }
}

static void write_uninstall_registry(TmrSetup *s, const wchar_t *dest) {
  const TmrSetupConfig *cfg = &s->cfg;
  wchar_t key_path[1024];
  wchar_t appid[256];
  utf8_to_wide(cfg->app_id[0] ? cfg->app_id : "game", appid, 256);
  _snwprintf(key_path, 1024, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\%ls", appid);
  key_path[1023] = 0;
  HKEY hk = NULL;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, key_path, 0, NULL, 0, KEY_WRITE, NULL, &hk, NULL) != ERROR_SUCCESS) return;
  wchar_t title[256], version[64], studio[256], name[256], setup_name[300], uninstall[4096], display_icon[4096];
  utf8_to_wide(cfg->title, title, 256);
  utf8_to_wide(cfg->version, version, 64);
  utf8_to_wide(cfg->studio, studio, 256);
  utf8_to_wide(cfg->name, name, 256);
  _snwprintf(setup_name, 300, L"%ls-setup.exe", cfg->name[0] ? name : L"game");
  join_path(uninstall, 4096, dest, setup_name);
  wchar_t uninstall_cmd[4600];
  _snwprintf(uninstall_cmd, 4600, L"\"%ls\" -uninstall", uninstall);
  if (cfg->exe[0]) {
    wchar_t exe[256];
    utf8_to_wide(cfg->exe, exe, 256);
    join_path(display_icon, 4096, dest, exe);
  } else {
    join_path(display_icon, 4096, dest, name);
  }
  RegSetValueExW(hk, L"DisplayName", 0, REG_SZ, (const BYTE *)title, (DWORD)((wcslen(title) + 1) * sizeof(wchar_t)));
  RegSetValueExW(hk, L"DisplayVersion", 0, REG_SZ, (const BYTE *)version, (DWORD)((wcslen(version) + 1) * sizeof(wchar_t)));
  RegSetValueExW(hk, L"Publisher", 0, REG_SZ, (const BYTE *)studio, (DWORD)((wcslen(studio) + 1) * sizeof(wchar_t)));
  RegSetValueExW(hk, L"InstallLocation", 0, REG_SZ, (const BYTE *)dest, (DWORD)((wcslen(dest) + 1) * sizeof(wchar_t)));
  RegSetValueExW(hk, L"DisplayIcon", 0, REG_SZ, (const BYTE *)display_icon, (DWORD)((wcslen(display_icon) + 1) * sizeof(wchar_t)));
  RegSetValueExW(hk, L"UninstallString", 0, REG_SZ, (const BYTE *)uninstall_cmd, (DWORD)((wcslen(uninstall_cmd) + 1) * sizeof(wchar_t)));
  wchar_t quiet[4700];
  _snwprintf(quiet, 4700, L"\"%ls\" -uninstall /S", uninstall);
  RegSetValueExW(hk, L"QuietUninstallString", 0, REG_SZ, (const BYTE *)quiet, (DWORD)((wcslen(quiet) + 1) * sizeof(wchar_t)));
  DWORD one = 1;
  RegSetValueExW(hk, L"NoModify", 0, REG_DWORD, (const BYTE *)&one, sizeof(one));
  RegSetValueExW(hk, L"NoRepair", 0, REG_DWORD, (const BYTE *)&one, sizeof(one));
  RegCloseKey(hk);
}

static void delete_uninstall_registry(TmrSetup *s) {
  if (!s->cfg.app_id[0]) return;
  wchar_t appid[256], key_path[1024];
  utf8_to_wide(s->cfg.app_id, appid, 256);
  _snwprintf(key_path, 1024, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\%ls", appid);
  key_path[1023] = 0;
  RegDeleteTreeW(HKEY_CURRENT_USER, key_path);
}

static const char *uninstall_cb(void *ctx, TmrSetup *s, const char *dest) {
  (void)ctx;
  static char result[512];
  result[0] = 0;
  if (!s) return "Uninstall is not available.";
  wchar_t wdest[4096];
  utf8_to_wide(dest && *dest ? dest : s->dest, wdest, 4096);
  size_t wlen = wcslen(wdest);
  while (wlen > 3 && (wdest[wlen - 1] == L'\\' || wdest[wlen - 1] == L'/')) wdest[--wlen] = 0;
  if (!wdest[0] || _wcsicmp(wdest, L"C:\\") == 0 || _wcsicmp(wdest, L"C:") == 0) {
    snprintf(result, sizeof(result), "Refusing to remove an unsafe install folder.");
    return result;
  }
  delete_shortcuts_for_cb(NULL, s);
  delete_uninstall_registry(s);
  wchar_t self[4096];
  GetModuleFileNameW(NULL, self, 4096);
  size_t dlen = wcslen(wdest);
  int self_inside = _wcsnicmp(self, wdest, dlen) == 0 && (self[dlen] == L'\\' || self[dlen] == L'/' || self[dlen] == 0);
  if (self_inside) {
    wchar_t cmdline[8192];
    _snwprintf(cmdline, 8192,
               L"cmd.exe /d /s /c \"ping 127.0.0.1 -n 2 >nul & rmdir /s /q \"%ls\"\"", wdest);
    cmdline[8191] = 0;
    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));
    wchar_t exe_cmd[8192];
    wcscpy(exe_cmd, cmdline);
    if (CreateProcessW(NULL, exe_cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
      CloseHandle(pi.hThread);
      CloseHandle(pi.hProcess);
    } else {
      snprintf(result, sizeof(result), "Could not schedule the uninstall cleanup.");
    }
  } else {
    char dest_utf8[4096];
    wide_to_utf8(wdest, dest_utf8, sizeof(dest_utf8));
    tmr_setup_remove_tree_path(dest_utf8);
  }
  return result;
}

void tmr_win32_setup_backend_init(TmrSetup *s, TmrWin32 *w) {
  if (!s) return;
  s->backend_ctx = w;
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
