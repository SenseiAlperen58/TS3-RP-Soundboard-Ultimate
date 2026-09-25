# "Failed to open plugin." — why it happens and what keeps it away

## The symptom

TeamSpeak shows, in the plugin list:

```
Plugin konnte nicht geladen werden: Failed to open plugin.: 1655828560 (minimum: 26, aktuell: 26)
```

The big number changes from run to run. That is the tell.

## Reading the message

TeamSpeak prints `<error>: <plugin api version> (minimum: <lowest supported>, aktuell: <current>)`.

`minimum: 26, aktuell: 26` is TeamSpeak describing **itself** — it supports plugin
API 26 and nothing else. It is not complaining about our number.

The plugin's api version reads as garbage because the client never obtained one.
Its sequence is:

1. `LoadLibraryW("plugins/rp_soundboard_ultimate_win64.dll")`
2. `GetProcAddress(..., "ts3plugin_apiVersion")`
3. call it, compare against its supported range

`Failed to open plugin.` is the failure of **step 1**. Step 3 never ran, so the
variable the client formats into the message still holds whatever was on the
stack. So: this message never means "wrong API version". It always means
**the DLL could not be loaded at all**.

## Why it appears "now and then", usually after a TeamSpeak update

`LoadLibrary` fails when a DLL the module imports cannot be resolved, or resolves
to a copy that is missing a symbol the module needs (`ERROR_MOD_NOT_FOUND` /
`ERROR_PROC_NOT_FOUND`).

The Windows DLL search order puts **the directory of the running executable
first** — that is the TeamSpeak install directory, not our plugin directory.
TeamSpeak ships its own copies of Microsoft's C runtime redistributables, and a
client update replaces them. A plugin linked against the dynamic CRT
(`/MD` → `vcruntime140.dll`, `msvcp140.dll`, `api-ms-win-crt-*.dll`) therefore
binds to whatever version the client happens to ship that week. When the client
downgrades or swaps one, our DLL stops loading — with no change on our side, and
no diagnostic beyond this message.

That is the shape of the bug: intermittent, correlated with client updates,
never reproducible right after a fresh local build (where the developer's own
redistributable is current).

## The fix

`rp_soundboard_ultimate_win64.dll` — the loader, `src/plugin_loader.c` — is
~400 lines of plain C with no Qt. It links the CRT **statically**:

```cmake
set_property(TARGET ${PLUGIN_NAME} PROPERTY MSVC_RUNTIME_LIBRARY
             "MultiThreaded$<$<CONFIG:Debug>:Debug>")
```

It then imports nothing but `kernel32` / `user32`, which Windows always
resolves. The file TeamSpeak opens can no longer be broken by what TeamSpeak
ships next to it.

The Qt runtime (`rp_soundboard_ultimate_runtime.bin`) keeps the dynamic CRT — it
must, because it shares heap and locale state with the Qt DLLs it links against.
Its CRT is bundled into the support subdirectory
(`InstallRequiredSystemLibraries` in `CMakeLists.txt`). If that one ever fails to
load, the loader degrades to safe mode and logs to
`%APPDATA%\TS3Client\rpsu_loader.log` — the client still starts, and the plugin
list shows no error.

## What stops it coming back

| Check | Catches |
| --- | --- |
| `scripts/check-imports.ps1` | the loader importing any CRT/Qt/MinGW DLL again |
| `rpsu_plugin_check.exe` (`tools/rpsu_plugin_check.c`) | `LoadLibrary` + every `ts3plugin_*` export + `ts3plugin_apiVersion()`, i.e. the client's own sequence |
| `scripts/check-package.js` | files missing from the package, and `package.ini` disagreeing with the DLL |

All three run in `.github/workflows/build-and-verify.yml` on every push, on every
pull request, and **weekly on a schedule** — the plugin can break without anyone
touching this repository (a new Qt patch, a new yt-dlp release, a new runner
image), and the weekly run is what surfaces that.

Locally: `npm run verify`.

## Invariants — do not undo these

- The loader stays free of Qt and of the dynamic CRT. Anything that needs Qt
  belongs in the runtime `.bin`, behind `load_runtime()`.
- The api version has exactly one definition, `RPSU_TS3_API_VERSION` in
  `CMakeLists.txt`. `src/version.h.in` and `src/package.ini.in` both read it, so
  the DLL and the installer metadata cannot drift apart.
- The runtime is built against **Qt 5.15**, the Qt the TS3 3.6 client ships. A
  Qt 6 runtime loads and initialises fine, then `qFatal`s the whole client the
  moment the window opens ("Must construct a QApplication before a QWidget"),
  because the only QApplication in the process is the client's Qt 5 one.
- `ts3plugin_freeMemory` must keep delegating to the runtime when the runtime is
  loaded. Loader and runtime now use different CRT heaps, so memory allocated by
  one must be freed by the same one.

## What this still does not cover

CI has no TeamSpeak client, so none of it proves in-client behaviour — voice
routing, hotkeys, the dashboard. For that, run
`scripts/test-teamspeak.ps1 -Build -StopTeamSpeak -StartTeamSpeak` on a machine
with TeamSpeak installed. It deploys the build and greps
`%APPDATA%\TS3Client\rpsu_loader.log` for a real, non-safe-mode init.
