| `vms_engine` | `apps/engine` | console `main.cpp`: `DeviceRegistry` + `RecordManager` | `vms_common`, `vms_record` |
# CLAUDE.md`PlaybackController`, `VideoDecoder` | `vms_device`, Qt Gui, FFmpeg |
| `vms_event` | `libs/event` | `OnvifMetadataParser` (metadata‑track bytes → `CameraEvent`) | `vms_device`, Qt Core |
| `vms_record` | `libs/record` | `RecordManager`, `RecordSession`, `SegmentWriter` | `vms_device`, `vms_event`, Qt Core, FFmpeg (no Qt Gui) |

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

A standalone Windows IP‑camera Video Management System in C++17 / Qt6 / FFmpeg, built with MSYS2 MinGW64 + CMake. Docs and comments are in Korean.

**Product direction (2026‑09): "Intelligent VMS".** The goal is a 16‑channel VMS whose primary feature is VLM‑based semantic search: capture a frame per channel on an interval, send it to a local/remote Analyzer service (Ollama + Gemma first, engine‑agnostic), store fixed‑schema JSON metadata, and let the user search in natural language and click through to playback. `doc/system-overview.md` is the top‑level map of processes (VMS.exe, the planned always‑on `vms_engine.exe`, Analyzer, web), modules, and the open decisions; start there. Read `doc/intelligent-vms-concept.md` (design, schema, Analyzer HTTP contract) and `doc/intelligent-vms-research.md` (engine choices, throughput math, roadmap) before working on anything AI‑related. `doc/known-issues.md` lists the review findings that must be fixed before always‑on 16‑channel sessions are viable; `doc/architecture.md` and `doc/features.md` describe only what the code does today. Loosely modeled on [rapidvms](https://github.com/veyesys/rapidvms) (AGPL), whose source may sit in the git‑ignored `__rapidvms/` folder for reference only; never copy code from it.

There is a second, unrelated program in `Camera/`: a PyQt5 tool that drives a specific camera vendor's HTTP JSON API (`/api/v1/...`, token via `X-Token` header, endpoints listed in `Camera/cgis.py`). Run it with `cam_device_manager.bat`, which uses the git‑ignored embedded `python-3.8.10-embed-amd64/`. `OnViF/discovery.py` is a throwaway WS‑Discovery script. Neither is part of the CMake build.

## Build / run / deploy

All commands run from an **MSYS2 MinGW64** shell (or with `C:\msys64\mingw64\bin` on PATH). Toolchain: GCC 15, Qt 6.10, FFmpeg 8 (`avcodec-62`, `avformat-62`, `avutil-60`). FFmpeg is located via `pkg-config`, so `PKG_CONFIG_PATH` must resolve the MinGW64 `.pc` files.

```bash
pacman -S mingw-w64-x86_64-{gcc,cmake,ninja,qt6-base,qt6-tools,qt6-declarative,qt6-translations,ffmpeg,sqlite3}

# configure + build (the checked‑out build/ was generated with MinGW Makefiles, Debug)
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j4

./build/VMS.exe             # whole program. log: %APPDATA%/VMS/VMS/vms_debug.log
./build/device_manager.exe  # device management module alone. log: device_manager_debug.log (same folder)
./build/system_settings.exe # Sys. Settings tab alone. log: system_settings_debug.log. options: --no-login --page <n>
./build/vms_engine.exe      # headless engine: records every registered camera + stores camera events. log: vms_engine_debug.log
                            #   options: --storage <dir> --segment <sec> --camera <id|name> --duration <sec> --dump-metadata --rescan <sec>
```

`VMS.exe` and `device_manager.exe` both write the camera list in the same `vms.db` and each keeps its own in‑memory copy, so do not run those two at the same time. `vms_engine.exe` is meant to run alongside either: the DB is opened in WAL mode, the engine only writes `recordings` and `camera_events`, and it re‑reads the camera table every 10 s (`DeviceRegistry::reload()`).

`deploy.bat` (cmd.exe, run from repo root) expects a **Release** `build/VMS.exe`, runs `windeployqt`, and copies a hard‑coded FFmpeg/MinGW DLL list into `deploy/`. If FFmpeg is upgraded, update the `FFMPEG_DLLS` version suffixes in that script.

There is no test suite and no linter configured. Verification is manual: build (keep `-Wall -Wextra` at zero warnings), run, and check the log. A public RTSP test stream is listed in `doc/development.md`.

**Adding a source file requires editing that module's `CMakeLists.txt`** (`libs/<module>/` or `apps/<app>/`). Headers are listed explicitly because AUTOMOC needs them. Include paths are flat within what a target links: each library exports its own folder, so `#include "device_registry.h"` works from any target that links `vms_device`.

## Module layout (restructured 2026‑12)

The code is split into static libraries under `libs/` and executables under `apps/`. The plan is one small executable per module so each can be run and debugged alone; executables link the libraries directly (no IPC between them).

| Target | Folder | Contents | Depends on |
|---|---|---|---|
| `vms_common` | `libs/common` | `installAppLog()`, `AppSettings` (settings.ini), `installAppLanguage()` | Qt Core |
| `vms_device` | `libs/device` | `DeviceRegistry`, `Database`, `CameraInfo`, `OnvifClient`, `DeviceDiscovery`, `local_interfaces` | Qt Core/Network/Sql |
| `vms_stream` | `libs/stream` | `StreamManager`, `StreamReceiver`, `StreamHealthChecker`, `PlaybackController`, `Recorder`, `VideoDecoder` | `vms_device`, Qt Gui, FFmpeg |
| `vms_ui_common` | `libs/ui_common` | `VideoWidget`, `applyDarkTheme()` | `vms_stream`, Qt Widgets |
| `vms_device_ui` | `libs/device_ui` | `DeviceManageWidget`, `AddCameraDialog`, `NetworkSettingsDialog` | `vms_device`, `vms_stream` (preview), `vms_ui_common` |
| `VMS` | `apps/vms` | `MainWindow`, `VideoGrid`, `CameraTree`, `PlaybackView`, `TimelineWidget`, `PtzControl` | everything |
| `device_manager` | `apps/device_manager` | one `main.cpp` hosting `DeviceManageWidget` | `vms_common`, `vms_device_ui` |
| `vms_settings_ui` | `libs/settings_ui` | `SystemSettingsWidget` + pages (`General`/`User`/`Storage`/`Protocol` `SettingsPage`), `UserEditDialog`, `LoginDialog` | `vms_common`, `vms_device`, Qt Widgets (no FFmpeg) |
| `system_settings` | `apps/system_settings` | one `main.cpp` hosting `SystemSettingsWidget` | `vms_ui_common`, `vms_settings_ui` |

Rules that keep the split meaningful: **`vms_device` must not include FFmpeg or Qt Widgets headers** (that is why `RecordingInfo` lives in `recording_info.h`, not `recorder.h`). Headers must `#include` the definition of any type used in a signal/slot signature instead of forward‑declaring it, because each library compiles its own moc output.

## Architecture (the parts that span files)

**Ownership chain.** `apps/vms/main.cpp` → `MainWindow` owns `DeviceRegistry`, `StreamManager` and `OnvifClient` via `unique_ptr` (declared in that order; `StreamManager` holds a raw `DeviceRegistry*` and must be destroyed first) and hands raw pointers down to `CameraTree`, `DeviceManageWidget`, `VideoGrid`. `DeviceRegistry` owns `Database` and the in‑memory camera list. `StreamManager` owns one `StreamReceiver` per running camera (`QHash<id, StreamReceiver*>`) and the `StreamHealthChecker`. UI widgets never own receivers; they fetch them with `StreamManager::getStreamReceiver(id)` and connect to signals.

**Registry vs. stream manager.** `DeviceRegistry` does camera CRUD, persists to SQLite, and stores the runtime stream state (`mainStreamState`/`subStreamState`, not persisted) without ever checking it itself. `StreamManager` follows the registry's `cameraAdded`/`cameraUpdated`/`cameraRemoved` signals (health‑check on add/update, close the session on remove), probes both RTSP URLs of every camera every 60 s, and writes results back with `DeviceRegistry::setStreamState`, which emits `cameraStatusChanged`. `device_manager.exe` creates a `StreamManager` only for those health checks.

**Live video path.** `StreamReceiver` *is a* `QThread`. `run()` does `av_read_frame` → `avcodec_send/receive_frame` → `sws_scale` to RGB32 → emits `frameReady(VideoFrame)` (a `QImage` copy) across threads. `VideoWidget::setStreamReceiver` connects that signal and repaints with `QPainter`. There is no separate decoder thread and no OpenGL rendering. RTSP uses the transport from `AppSettings::rtspTransport()` (TCP by default) with low‑latency flags in `StreamReceiver::open`; the demuxer option is `timeout` (µs), not the removed `stimeout`. `stop()` relies on `AVFormatContext::interrupt_callback` plus `wait()`; never reintroduce `QThread::terminate()`. UI code holds receivers only through `QPointer` because `StreamManager` deletes them (`deleteLater`) and announces it via `streamStopped`.

**Main/sub stream switching.** `MainWindow::shouldUseSubStream()` returns true whenever the grid layout is larger than 1×1. `MainWindow::syncLiveStreams()` is the single place that starts/stops live streams: it stops every running receiver whose camera is not on the visible grid page and (re)starts the visible ones with the right URL. It runs after a layout change, a page change (`VideoGrid::visibleSlotsChanged`) and every add/drop. The right‑click menu on a live cell (`MainWindow::onLiveContextMenu`: Play / Stop / Stream Auto·Main·Sub / Playback / Remove from View) only changes state (`VideoGrid::setPaused`, `MainWindow::m_streamChoice`) and then calls `syncLiveStreams()`; add new menu items there. A per‑camera stream choice overrides `shouldUseSubStream()` via `useSubStreamFor(id)`; neither the choice nor the paused flag is persisted.

**Live grid model.** `VideoGrid` has 16 logical channel slots (`MAX_CHANNELS`); a layout (1/4/8/9/16) shows one page of them (`slot = page × cellCount + widgetIndex`). Cameras are *assigned* to slots (`assignCamera`) and only get a receiver while their page is visible (`setReceiver`), so hidden pages do not decode. Paging: overlay arrows that appear when the cursor is near the left/right edge (polled by a 100 ms timer because the cells consume mouse events), PgUp/PgDown, and hovering an edge during a drag. Drag sources are `CameraTree` items and `VideoWidget` cells, both using `VideoWidget::cameraMimeType()`; `VideoGrid` handles the drop and emits `cameraDropped(cameraId, slot)`. `VideoGrid` knows nothing about `StreamManager`.
 `CameraInfo::getRtspUrl(useSub)` falls back to `rtsp://ip:554/stream1|stream2` when the DB has no URL, so a camera with an empty `rtsp_url_sub` will silently try `/stream2`.

**Two discovery mechanisms run in parallel** from `DeviceManageWidget::onStartSearch`: `OnvifClient::discover` (WS‑Discovery on 3702, followed by SOAP `GetDeviceInformation`/`GetCapabilities`/`GetProfiles`/`GetStreamUri`) and `DeviceDiscovery` (mDNS 5353, SSDP 1900). ONVIF hits are shown immediately; mDNS/UPnP hits are buffered in `m_pendingUpnpDevices`/`m_pendingMdnsDevices` and flushed only after both finish, deduplicated by IP against ONVIF results and already‑added cameras. **Multicast probes must go out per interface**: both classes create one socket per local IPv4 interface via `bindDiscoverySocket()` in `local_interfaces.h` (bind to the interface address + `setMulticastInterface`). A socket bound to `0.0.0.0` only reaches the default‑route interface, which on this dev machine is a VPN adapter, not the camera LAN. The Device Manage tab has an interface combo (default: all).

**OnvifClient is stateful and single‑request.** It hand‑builds SOAP with WS‑Security UsernameToken (`createSecurityHeader`), dispatches everything through one `QNetworkAccessManager`, and routes replies in `onHttpFinished` by inspecting the request. Results land in member fields (`m_capabilities`, `m_profiles`, `m_currentStreamUri`) and are also emitted as signals. Because there is one instance shared by `MainWindow`, `DeviceManageWidget`, `AddCameraDialog`, and `NetworkSettingsDialog`, overlapping requests to different cameras will clobber each other's state. `setCredentials` must be called before any SOAP call for that device.

**Persistence.** SQLite at `%APPDATA%/VMS/VMS/vms.db` (`QStandardPaths::AppDataLocation`), tables created in `Database::createTables()`. Window geometry/state go to `QSettings("VMS","VMS")` (registry). Camera passwords are stored in plaintext in the DB.

**System settings.** `AppSettings` (`libs/common`) is a throw‑away value object over `%APPDATA%/VMS/VMS/settings.ini`; construct one wherever a value is needed (also in worker threads) so every process picks up changes on its next read. Add a setting by adding a key + getter/setter there and a control on the matching `SettingsPage` subclass (`load`/`validate`/`save`, emit `changed()`); `SystemSettingsWidget` owns Apply/Reset and emits `settingsApplied()`. Who reads what: discovery protocols/timeout → `DeviceManageWidget::onStartSearch`; default camera username/ONVIF port → `AddCameraDialog`; `rtsp_transport`/timeout → `StreamReceiver::open`, `StreamHealthChecker`, `RecordSession` (default still TCP, 5 s); storage root/segment length → engine command‑line defaults; quota / min free / retention → `StorageCleaner` (`libs/record`, runs in the engine every 60 s, deletes only finished segments and only when retention is set or "delete oldest" is on). VMS login users live in the `users` table (`Database::saveUser` etc., PBKDF2 hash in `user_account.cpp`); login is asked in `apps/vms/main.cpp` only when `requireLogin` is set, and non‑administrators lose the Device Manage / Sys. Settings tabs and camera Edit/Delete (`MainWindow::setCurrentUser`).

**i18n (English / Korean / Simplified Chinese).** Source strings are English `tr()`; translations live in `translations/vms_ko.ts` and `translations/vms_zh_CN.ts` (plain XML, checked in). The top‑level `CMakeLists.txt` wires Qt Linguist: `cmake --build build --target update_translations` runs `lupdate` over every target (new strings appear as `type="unfinished"` and show in English until translated), and the normal build runs `lrelease` into `build/translations/*.qm`. `installAppLanguage()` (`libs/common/app_language.cpp`, called from each GUI `main.cpp` before any window is created) loads `<exe dir>/translations/vms_<ko|zh_CN>.qm` plus Qt's own `qtbase_*.qm` according to `AppSettings::language()` (`system`/`en`/`ko`/`zh`); a language change needs a restart. Needs pacman packages `qt6-tools`, `qt6-declarative` (lupdate links Qt6Qml) and `qt6-translations`; without LinguistTools the build still works, English only. **After adding or changing any `tr()` string, run `update_translations` and fill in both `.ts` files.** Not translated: window titles and `emit error("...")` texts in `libs/device`/`libs/stream` (plain literals, not `tr()`), and everything the engine logs. In `settings.ini` never name a group `general` (Qt writes it as `[%General]`); the app's own keys are under `[app]`.

**Engine / recording path.** `vms_engine.exe` owns a `DeviceRegistry` and a `RecordManager`, which keeps one `RecordSession` (a `QThread`) per camera. A session opens the **main** RTSP stream and never decodes: `av_read_frame` packets are routed by stream index, video/audio to `SegmentWriter` (remux to MKV, `<storage>/<cameraId>/<yyyy-MM-dd>/<HHmmss>.mkv`, split on the first video keyframe after `--segment` seconds, timestamps rebased to 0 per file) and `AVMEDIA_TYPE_DATA` packets to `OnvifMetadataParser`. Sessions never touch the DB; they emit `segmentStarted/segmentFinished/cameraEvent` and `RecordManager` writes on the main thread (a `recordings` row is inserted with NULL `end_time` at segment start and completed at close; leftovers from a crash are repaired at startup). On any read error the session closes the segment and reconnects after 5 s. DB times are UTC; folder/file names are local time. **The test cameras (NS304HD) send a vendor binary metadata track (`vnd.stcam.vca-meta`, payload starts with `" ACV"`), not ONVIF XML, so no `camera_events` rows are produced for them yet**; `--dump-metadata` writes the raw track to `.meta` files for analysis. The old unused `Recorder` class was removed.

**Dead / unwired code, be aware before building on the docs.** `VideoDecoder` compiles but nothing instantiates it; VMS.exe has no UI for recordings yet (`PlaybackView` never queries `Database`, nothing shows `camera_events`). The recording sequence diagram in `doc/architecture.md` describes an older intended design, not current behavior. `PlaybackController` works only on a file chosen directly in `PlaybackView`. The "Record Schedule" tab in `MainWindow` is a placeholder page.

## Conventions (from doc/development.md, followed in the code)

- Files `snake_case`, classes `PascalCase`, members `m_camelCase`, slots `onXxx()`. Classic `#ifndef` header guards, not `#pragma once`.
- FFmpeg headers are always wrapped in `extern "C" { }`. Every FFmpeg context owner has a `cleanup()` that must free in the destructor and on reopen.
- Cross‑thread data flows only through Qt signals carrying value types (`VideoFrame`, `StreamStats`). There is no `qRegisterMetaType`/`Q_DECLARE_METATYPE` anywhere; Qt 6 moc registers signal argument types automatically, so new signal payload structs just need to stay copyable.
- User‑facing strings are wrapped in `tr()`; UI text is English, comments/docs Korean.
- Logging goes through `qDebug/qWarning/qCritical`, which `installAppLog()` (`libs/common`) tees to stderr and a per‑executable log file.
