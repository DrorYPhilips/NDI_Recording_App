# NDI-Recorder: Copilot instructions

Windows-only (64-bit) C++17 desktop app that records NDI sources to MP4 (H.264/HEVC via Media Foundation), uncompressed AVI, or Lagarith AVI. Built with CMake and MSVC (Visual Studio 2022). The NDI 6 SDK is bundled in `NDI 6 SDK\`. Of `docs\`, only `docs\user-guide` is a build input (copied next to the exe); the other documents and the `lagarith\` folder (setup installer and the `Lagarith_1327\` manual-install package) are not.

## Build

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release                      # app, copies NDI DLL + user-guide
cmake --build build --config Release --target ndi-recorder-tests
cmake --build build --config Release --target guide-screenshots   # EXCLUDE_FROM_ALL dev tool
build\Release\guide-screenshots.exe docs\user-guide\images        # regenerates the guide screenshots
```

Output: `build\Release\NDI-Recorder\NDI-Recorder.exe`. `build\` is generated; do not edit it.

## Tests

Tests are a custom console executable, `tests\recording_test.cpp`, registered with CTest in `CMakeLists.txt` (`if(BUILD_TESTING)`). Each CTest entry runs one mode of the executable:

```powershell
ctest --test-dir build -C Release                          # all 10 tests
ctest --test-dir build -C Release -R "^mp4-bitrate$"       # one test
build\Release\ndi-recorder-tests.exe --bitrate             # same check, run directly
```

Modes: `--frame-rate`, `--monochrome`, `--privacy-masks`, `--bitrate`, `--ndi-settings`, `--ui`, `--lagarith`, `--hevc`, `--user-guide <index.html>`. The `recording-orientation` CTest entry runs the executable with no argument. `--ui` (CTest `user-interface`) creates the real main window and drives it with window messages.

- `--hevc` and `--lagarith` return exit code 77 (CTest `SKIP_RETURN_CODE`) when the HEVC encoder or the 64-bit Lagarith codec is not installed. A skip is not a failure.
- Tests need a real NDI runtime and Media Foundation, so they run on the Windows machine, not in a container or CI sandbox.
- There is no separate linter or formatter configured. Build with the existing warning level (`/W4 /permissive-`, set in `configure_recorder`) and fix any new warnings.

## Architecture

Everything lives in `src\main.cpp` (about 4,700 lines), in one anonymous namespace plus `wWinMain`. This is intentional: `tests\recording_test.cpp` and `tools\guide_screenshots.cpp` both `#include "../src/main.cpp"` to reach internal functions. Do not split `main.cpp` into separate translation units without updating both includes, and do not define a second `main`/`wWinMain` in those files.

Data flow for a recording (`Record`, around line 1161):

1. The UI thread (`WindowProcedure`, `StartRecording`) builds a `RecordingOptions` and starts a worker thread.
2. `Record` creates an NDI receiver, then loops on `NDIlib_recv_capture_v3`. Each video frame is copied into a `CameraFrame` (BGRX, 32-bit) by `CopyCameraFrame` and pushed into a `CameraQueue`.
3. `WriteQueuedFrames` runs on a second thread. It pops frames, creates the writer on the first frame, and writes them through an optional `FrameRateConverter`.
4. Writers implement `VideoWriter` (`Write`, `Finish`): `AviWriter`, `Mp4Writer`, and decorators `GreenToGrayWriter` (monochrome) and `PrivacyMaskWriter`. `CreateWriter` picks them from `RecordingFormat`.
5. Results return to the UI with `PostStatus` (`WM_APP`-based `kStatusMessage`), never by touching controls from a worker thread.

Preview is separate: `Preview` runs on its own thread (`PreviewSession`), downscales each frame to at most 1280x720 (`MakePreviewFrame`), and the GDI paint path reads `g_previewFrame` under `g_previewMutex`.

Main window UI ("Design 6"): an icon rail switches `Page` (Record, Source, Output, Masks, System) with `SetPage`. `LayoutControls` places the controls of the current page and records painted areas in `g_layout`; `PaintMainWindow` draws the header, state badge, cards, splitter and meter bar double-buffered in `WM_PAINT`. All push buttons are `BS_OWNERDRAW`, drawn by `DrawUiButton` with a `ButtonKind`. The option buttons (format, bitrate, FPS, color) and the source list write into hidden combo boxes (`g_formatControl`, `g_bitrateControl`, `g_frameRateControl`, `g_colorControl`, `g_sourceControl`), which stay the single source of truth for `StartRecording` and `RestoreDefaultSettings`. A new control must be added to `g_pageControls` (the `CreateUi*` helpers do this) and placed in `LayoutControls`, or it stays hidden.

Stop and failure paths all go through `StopQueue`, which sets `recording = false` and notifies the writer. Any new error path must call it, or the writer thread waits forever.

Disk space: `kDiskWarnBytes` (20 GB) and `kDiskStopBytes` (15 GB) are fixed in `main.cpp`. The check runs on a timer (every 1.5 s) and stops recording, after saving queued frames.

Settings persist in `settings.ini` next to the exe (`AppSettingsPath`). Keys are `[NDI] DeviceIp` and `[NDI] GroupsUtf16` (hex UTF-16 units). `LegacyAppSettingsPath` is a one-time migration read.

## Conventions

- Control IDs are `constexpr int k...Control = 1001+` and are unique per dialog/window. Check for a clash before adding one. Ranges: rail buttons `kRailControl` (1100+), option buttons `kSegmentControl + group * 10 + index` (1200+), mask delete buttons `kMaskDeleteControl` (1300+).
- Errors: `CheckHResult` / `CheckAviResult` throw `std::runtime_error` with the operation name. Worker threads catch and forward with `StopQueue`. Do not swallow HRESULTs.
- Strings: the code uses `std::wstring` for UI and paths and `std::string` for NDI and internal errors. Convert with `Utf8ToWide` and `NDIlib_source_t`'s `char*` fields. The build defines `UNICODE`.
- The NDI frame format used internally is always `NDIlib_FourCC_video_type_BGRX`, with `NDIlib_recv_color_format_BGRX_BGRA` requested from the receiver.
- Tests use `Require(condition, message)` and `CheckXxx()` functions, called from the `--mode` dispatch in `main()`. Add a new check as a `CheckXxx` function, a `--mode` branch, and a `CMakeLists.txt` `add_test` entry.
- The user guide is `docs\user-guide\index.html`. CMake copies it next to the exe on every build (`ndi-recorder-user-guide`). Update it and `README.md` together when UI behavior changes, and regenerate its screenshots with `guide-screenshots`.
- `build-number.txt` is rewritten by CMake configure when any `src\` file or `CMakeLists.txt` changes (the hash is in `build-number.txt`). Do not edit it by hand. Expect it to change after source edits.
- Version: `APP_VERSION` is in `src\app_version.h.in`. The window title is built from it and the build number.
- This repo has a sibling project, `D:\Projects\Multi_Recording_App`. It started from the same `main.cpp` but includes non-NDI capture code. Shared fixes are ported by hand, not merged. Mention this when a change looks like it applies to both.
