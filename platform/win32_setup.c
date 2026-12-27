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
}
