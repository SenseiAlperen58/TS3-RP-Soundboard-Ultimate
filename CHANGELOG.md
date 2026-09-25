# Changelog

All notable changes to this project will be documented in this file.

## [0.5.2] - 2026-09-25

### Fixed
- TeamSpeak crashed as soon as the soundboard window was opened. The plugin's UI runtime was built against Qt 6, but the TeamSpeak 3.6 client hosts Qt 5.15 — a Qt 6 window has no `QApplication` of its own and aborts the whole client the moment it appears. The runtime, installer package, and CI are now pinned to Qt 5.15.
- TeamSpeak could hang on shutdown or when deactivating the plugin: releasing the plugin's network object during process teardown triggered a COM deadlock in Qt5's network backend. That object is no longer torn down on exit.
- The loader left the process-wide DLL search path pointed at the plugin's support folder after loading the runtime, which could affect how TeamSpeak resolves its own DLLs afterward. It now resets the search path immediately after loading.
- Dark/light mode: toggling could revert to the previous theme on the next action, mix old and new colors between the window chrome and its contents, and stay dark even when a session started in light mode. The toggle now updates state before repainting, and repaints the whole window consistently.
- A stylesheet warning was logged on every theme change from unused format arguments.

### Added
- The playback preview bar now shows the sound's loudness envelope as a voice-memo style waveform (respecting any trim) instead of a plain slider, with a live playhead and elapsed/total time. Click or drag to seek. Falls back to a flat bar if `ffmpeg` is unavailable.
- `scripts/verify.ps1`, `scripts/check-imports.ps1`, and `scripts/check-package.js` — a local + CI verification pipeline that simulates TeamSpeak's own plugin-load sequence and checks the packaged `.ts3_plugin` contents, so a Qt-version or packaging regression fails the build instead of only showing up in a user's client.
- `docs/plugin-load-failures.md` documenting the "Failed to open plugin." failure mode and the invariants that prevent it from coming back.

## [0.5.1] - 2026-05-23

### Added
- Trim feature: right-click a sound in the library and pick **Trim...** to open a timeline-style dialog with two draggable handles for start and end. Includes "Play Selection" audition, numeric `mm:ss.mmm` readouts, and a Reset button. Trim values are non-destructive metadata stored on the sound record and applied at playback time via FFmpeg `-ss` / `-t`.

### Fixed
- TeamSpeak could crash when starting a new sound while another was paused. The synchronous FFmpeg decode now runs outside the Sampler's audio mutex so the TS3 audio callback is no longer blocked long enough to trigger TS3's watchdog.
- Long YouTube downloads (1h+ videos) were aborted after 3 minutes by a fixed wall-clock timeout. Replaced with a stall-based timeout that only kills the download when yt-dlp produces no new output for 2 minutes — so legitimately long downloads finish while hung child processes are still caught.
- Renaming a sound while it was playing or paused left the old name in the preview bar. The active title now updates live.
- Trimming a sound that was already playing let the stale region finish out. Playback now stops on save so the next play decodes a fresh PCM segment with the new trim.

## [0.2.0] - 2026-04-04

### Added
- Native TeamSpeak 3 plugin runtime for Windows.
- CMake-based plugin build and `.ts3_plugin` packaging flow.
- TeamSpeak package installer wizard distribution path.
- JSON state storage and first-run migration from legacy Electron data.
- Direct captured-voice audio injection path.
- TeamSpeak-owned Qt soundboard window and plugin menu entry.

### Changed
- Release metadata now points to the TS3 plugin package instead of Electron.
- Repo documentation now matches the real TeamSpeak installer flow.
- Versioning is aligned across CMake, package metadata, and release validation.

### Removed
- Electron builder release surface from the publish path.
- NSIS installer references from the release story.

## [0.1.0] - 2026-03-14

### Added
- Initial RP soundboard feature set.
