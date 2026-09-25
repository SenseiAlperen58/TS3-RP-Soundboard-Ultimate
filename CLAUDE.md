# Project: TS3 Soundboard Ultimate

## Critical: Do Not Touch
- **Sound routing to microphone logic** — this is fickle. Do NOT change it. If you see a better way or need to modify it, **ask first** before touching anything.

## Critical: Plugin Load Path
- `src/plugin_loader.c` is the only file TeamSpeak `LoadLibrary`s. It must stay free of Qt **and** of the dynamic CRT (`MSVC_RUNTIME_LIBRARY` on the loader target stays `MultiThreaded`). A runtime dependency there lets a TeamSpeak client update break the plugin with the useless error `Failed to open plugin.` — see [docs/plugin-load-failures.md](docs/plugin-load-failures.md).
- Loader and runtime use different CRT heaps. `ts3plugin_freeMemory` must keep delegating to the runtime whenever the runtime is loaded.
- The TS3 API version has one definition: `RPSU_TS3_API_VERSION` in `CMakeLists.txt`. Never hardcode the number again.

## General Rules
- This is a **TeamSpeak 3 plugin**. All code changes must respect TS3 plugin boundaries and constraints (thread safety with TS3 callbacks, no blocking the audio thread, plugin API limitations, etc.).
- After every code change, **recheck the changed code for problems** — logic errors, thread safety issues, TS3-specific pitfalls, regressions.
