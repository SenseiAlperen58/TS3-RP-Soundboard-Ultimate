/*
 * rpsu_plugin_check - a stand-in for the TeamSpeak 3 client.
 *
 * Reproduces, outside of TeamSpeak, the exact sequence the client performs when
 * it loads a plugin:
 *
 *   1. LoadLibraryW("plugins/rp_soundboard_ultimate_win64.dll")
 *   2. GetProcAddress() for every ts3plugin_* entry point
 *   3. ts3plugin_apiVersion() and the metadata getters
 *
 * When step 1 fails, TeamSpeak shows
 *   "Plugin konnte nicht geladen werden: Failed to open plugin.: <garbage>
 *    (minimum: 26, aktuell: 26)"
 * where <garbage> is an uninitialised api-version field, because the client
 * never got far enough to call ts3plugin_apiVersion(). This tool turns that
 * same failure into a build failure with the real Win32 error attached.
 *
 * It additionally loads the Qt runtime (rp_soundboard_ultimate_runtime.bin)
 * directly, because the loader deliberately degrades to "safe mode" when the
 * runtime is broken - silent in TeamSpeak, but a regression we want to catch.
 *
 * Usage: rpsu_plugin_check.exe <install-prefix>
 *        (the directory that contains package.ini and plugins/)
 */

#include <windows.h>

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#include "src/version.h"

#define LOADER_RELPATH  L"plugins\\rp_soundboard_ultimate_win64.dll"
#define RUNTIME_RELDIR  L"plugins\\rp_soundboard_ultimate"
#define RUNTIME_RELPATH RUNTIME_RELDIR L"\\rp_soundboard_ultimate_runtime.bin"

/* Entry points TeamSpeak resolves. A NULL here means the client either refuses
   the plugin outright or silently loses a feature. */
static const char* const kRequiredExports[] = {
  "ts3plugin_name",
  "ts3plugin_version",
  "ts3plugin_apiVersion",
  "ts3plugin_author",
  "ts3plugin_description",
  "ts3plugin_setFunctionPointers",
  "ts3plugin_init",
  "ts3plugin_shutdown",
  "ts3plugin_offersConfigure",
  "ts3plugin_configure",
  "ts3plugin_registerPluginID",
  "ts3plugin_commandKeyword",
  "ts3plugin_processCommand",
  "ts3plugin_freeMemory",
  "ts3plugin_requestAutoload",
  "ts3plugin_initMenus",
  "ts3plugin_initHotkeys",
  "ts3plugin_onMenuItemEvent",
  "ts3plugin_onHotkeyEvent",
  "ts3plugin_currentServerConnectionChanged",
  "ts3plugin_onConnectStatusChangeEvent",
  "ts3plugin_onUpdateClientEvent",
  "ts3plugin_onTalkStatusChangeEvent",
  "ts3plugin_onEditCapturedVoiceDataEvent",
  "ts3plugin_onEditMixedPlaybackVoiceDataEvent",
};

#define REQUIRED_EXPORT_COUNT (sizeof(kRequiredExports) / sizeof(kRequiredExports[0]))

static int g_failures = 0;

static void fail(const char* fmt, ...) {
  va_list args;
  fputs("  [FAIL] ", stdout);
  va_start(args, fmt);
  vprintf(fmt, args);
  va_end(args);
  fputc('\n', stdout);
  ++g_failures;
}

static void pass(const char* fmt, ...) {
  va_list args;
  fputs("  [ ok ] ", stdout);
  va_start(args, fmt);
  vprintf(fmt, args);
  va_end(args);
  fputc('\n', stdout);
}

static void report_last_error(const char* what, DWORD err) {
  char* text = NULL;
  FormatMessageA(
    FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
    NULL, err, 0, (LPSTR)&text, 0, NULL);
  fail("%s: Win32 error %lu (%s)", what, (unsigned long)err, text ? text : "no description");
  if (text) {
    LocalFree(text);
  }

  switch (err) {
    case ERROR_MOD_NOT_FOUND:
      puts("         -> a DLL this module imports could not be found.");
      break;
    case ERROR_PROC_NOT_FOUND:
      puts("         -> an imported symbol is missing: a dependency is present");
      puts("            but too old. This is the classic failure after a client");
      puts("            update replaces a bundled runtime DLL.");
      break;
    case ERROR_BAD_EXE_FORMAT:
      puts("         -> architecture mismatch (32-bit module, 64-bit host).");
      break;
    default:
      break;
  }
}

static HMODULE load_module(const wchar_t* path, const wchar_t* addSearchDir) {
  HMODULE module;
  DWORD err;

  if (addSearchDir) {
    SetDllDirectoryW(addSearchDir);
  }
  module = LoadLibraryW(path);
  err = GetLastError();
  if (addSearchDir) {
    SetDllDirectoryW(NULL);
  }
  if (!module) {
    SetLastError(err);
  }
  return module;
}

static int check_exports(HMODULE module, const char* label) {
  size_t i;
  int missing = 0;

  for (i = 0; i < REQUIRED_EXPORT_COUNT; ++i) {
    if (!GetProcAddress(module, kRequiredExports[i])) {
      fail("%s: export %s is missing", label, kRequiredExports[i]);
      ++missing;
    }
  }
  if (missing == 0) {
    pass("%s: all %u ts3plugin_* exports resolve", label, (unsigned)REQUIRED_EXPORT_COUNT);
  }
  return missing == 0;
}

static void check_api_version(HMODULE module, const char* label) {
  int (*apiVersion)(void);
  int value;

  apiVersion = (int (*)(void))GetProcAddress(module, "ts3plugin_apiVersion");
  if (!apiVersion) {
    return; /* already reported by check_exports */
  }

  value = apiVersion();
  if (value != RPSU_TS3_API_VERSION) {
    fail("%s: ts3plugin_apiVersion() returned %d, expected %d", label, value, RPSU_TS3_API_VERSION);
  } else {
    pass("%s: ts3plugin_apiVersion() == %d", label, value);
  }
}

static void check_string_export(HMODULE module, const char* label, const char* symbol,
                                const char* expected) {
  const char* (*fn)(void);
  const char* value;

  fn = (const char* (*)(void))GetProcAddress(module, symbol);
  if (!fn) {
    return;
  }

  value = fn();
  if (!value || value[0] == '\0') {
    fail("%s: %s() returned an empty string", label, symbol);
    return;
  }
  if (expected && strcmp(value, expected) != 0) {
    fail("%s: %s() returned \"%s\", expected \"%s\"", label, symbol, value, expected);
    return;
  }
  pass("%s: %s() == \"%s\"", label, symbol, value);
}

int main(int argc, char** argv) {
  wchar_t prefix[MAX_PATH];
  wchar_t loaderPath[MAX_PATH];
  wchar_t runtimeDir[MAX_PATH];
  wchar_t runtimePath[MAX_PATH];
  HMODULE loader;
  HMODULE runtime;

  if (argc < 2) {
    fputs("usage: rpsu_plugin_check <install-prefix>\n", stderr);
    return 2;
  }

  /* argv from main() is in the active code page, not UTF-8. */
  if (MultiByteToWideChar(CP_ACP, 0, argv[1], -1, prefix, MAX_PATH) == 0) {
    fputs("rpsu_plugin_check: install prefix path is too long\n", stderr);
    return 2;
  }

  if (_snwprintf(loaderPath, MAX_PATH, L"%ls\\%ls", prefix, LOADER_RELPATH) < 0 ||
      _snwprintf(runtimeDir, MAX_PATH, L"%ls\\%ls", prefix, RUNTIME_RELDIR) < 0 ||
      _snwprintf(runtimePath, MAX_PATH, L"%ls\\%ls", prefix, RUNTIME_RELPATH) < 0) {
    fputs("rpsu_plugin_check: install prefix path is too long\n", stderr);
    return 2;
  }

  printf("rpsu_plugin_check - simulating the TeamSpeak 3 plugin load\n");
  printf("install prefix: %ls\n\n", prefix);

  /* ---- 1. the loader DLL, exactly as TeamSpeak sees it --------------------
     No extra search directory: TeamSpeak does not add one either, so whatever
     the loader imports must resolve from the system alone. */
  printf("loader (%ls)\n", LOADER_RELPATH);
  loader = load_module(loaderPath, NULL);
  if (!loader) {
    report_last_error("LoadLibraryW on the loader failed", GetLastError());
    puts("");
    puts("rpsu_plugin_check: FAILED - TeamSpeak would report \"Failed to open plugin.\"");
    return 1;
  }
  pass("LoadLibraryW succeeded");
  check_exports(loader, "loader");

  /* ---- 2. the Qt runtime the loader pulls in at ts3plugin_init() ----------
     Checked separately because the loader swallows a broken runtime and carries
     on in safe mode, which TeamSpeak reports as a successful load. */
  printf("\nruntime (%ls)\n", RUNTIME_RELPATH);
  runtime = load_module(runtimePath, runtimeDir);
  if (!runtime) {
    report_last_error("LoadLibraryW on the runtime failed", GetLastError());
    puts("         -> the plugin would load but silently run in safe mode.");
  } else {
    pass("LoadLibraryW succeeded");
    check_exports(runtime, "runtime");
    check_api_version(runtime, "runtime");
    check_string_export(runtime, "runtime", "ts3plugin_version", RPSU_VERSION_STRING);
    check_string_export(runtime, "runtime", "ts3plugin_name", NULL);
    check_string_export(runtime, "runtime", "ts3plugin_author", NULL);
    check_string_export(runtime, "runtime", "ts3plugin_description", NULL);
  }

  /* ---- 3. the number TeamSpeak compares against its own supported range ---
     Called last because it makes the loader resolve the runtime, so this is the
     value the client would print in its plugin list. */
  printf("\nloader -> client handshake\n");
  check_api_version(loader, "loader");
  check_string_export(loader, "loader", "ts3plugin_version", RPSU_VERSION_STRING);

  printf("\n");
  if (g_failures > 0) {
    printf("rpsu_plugin_check: FAILED (%d problem%s)\n", g_failures, g_failures == 1 ? "" : "s");
    return 1;
  }
  printf("rpsu_plugin_check: OK\n");
  return 0;
}
