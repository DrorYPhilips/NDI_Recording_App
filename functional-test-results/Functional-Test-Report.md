# NDI-Recorder functional test report

## Summary

- Date: 2026-12-14, approximately 16:15-16:20 local time.
- Application: NDI-Recorder v1.0, Build 56.
- Scope: selected buttons and a short recording, not the complete test plan.
- Result: 14 checks passed, 0 failed. Several checks were not performed; see limitations below.
- Executed by: Copilot-assisted functional testing.

## Environment

- Windows 11 Enterprise, version 10.0.26100.
- Intel Core i7-13850HX, 20 cores / 28 logical processors; approximately 32 GB RAM.
- NDI source: PRO CONVERT, 1920 x 1080 at 60 fps.
- Lagarith codec dialog: version 1.3.27, 64-bit, RGB mode, multithreading enabled.
- Recording drive: D:, approximately 484 GiB free before recording.
- Executable SHA-256: `4577CE71A03F71405C012C8FC672651B3C14D8263DE5B11B748685C61045CAA0`.
- Existing Release binaries were used; no rebuild was performed.

## Results

The test-plan IDs are references to related plan items, not claims that the entire item was completed.

| ID | Related plan item | Check | Result | Evidence |
|---|---|---|---|---|
| F01 | A1/A2 | Launch application | PASS | Build 56 opened and showed the Record page. |
| F02 | A6/A7 | Discover source and refresh | PASS | Refresh completed; one source showed Receiving with 1920 x 1080, 60 fps and a live preview. |
| F03 | A2/A7/C9 | Navigate Record, Settings and Calibrate | PASS | Each page opened; Record preview was available after returning. |
| F04 | A9 | Format, bitrate, frame-rate and color controls | PASS | MP4 exposed bitrate choices and changed the extension to `.mp4`; custom 12 Mbps and custom 12.5 fps accepted input. The 8 Mbps and Source color selections were visibly highlighted. Lagarith, 15 fps and Monochrome were restored for recording. |
| F05 | A10 | Codec settings | PASS | Lagarith 64-bit settings dialog opened; Cancel returned to the app without changing its options. |
| F06 | A11 | Preview zoom | PASS | The plus button changed the preview zoom from 100% to 125%; Fit was clicked afterward. |
| F07 | A11 | Enter and cancel mask drawing | PASS | Draw mask entered drawing mode; Cancel drawing returned to the normal state with zero masks. |
| F08 | A15 | Help button | PASS | Opened a window titled NDI-Recorder User Guide in Microsoft Edge. |
| F09 | A16 | Maximize Record page | PASS | Maximized window showed the preview, recording controls and meters. Other sizes and pages were not systematically checked. |
| F10 | C1/C3 | Read grabber settings | PASS | Entering Calibrate automatically connected; Read settings reported that settings were read. No calibration or device-setting changes were performed. |
| F11 | A12 | Lock and unlock pages while recording | PASS | Settings and Calibrate were disabled during recording and re-enabled after stopping. |
| F12 | A1/A2 | Short recording and stop | PASS | Recording status and timer appeared; Stop returned `Recording saved.` The app showed zero NDI-reported dropped frames. |
| F13 | P1/P3 | Inspect and decode the short recording | PASS | AVI stream was 1920 x 1080, LAGS, 72 frames at 15 fps, 4.8 s; the installed Lagarith decoder decoded all 72 frames without error. |
| F14 | Automated functional checks | Selected CTest tests | PASS | `user-interface`, `grabber-calibration`, `user-guide`, and `lagarith-compression` passed. Calibration used a simulated grabber; the Lagarith test used synthetic frames. |

Recording: `Rec_141226_1620.avi`, 9,299,456 bytes, in the same folder as this report. It contains the live source image; handle it accordingly.

## Code and stability observations

- `git diff --check` returned exit code 0 for tracked changes. This is a whitespace check, not a full code review; it does not cover untracked files.
- The working tree already contained modified and untracked files. No source code was changed as part of this test.
- The status line displayed `Unsupported for mode detection.` during the Settings checks; its cause and impact were not determined. It did not prevent the subsequent short recording.
- These checks do not establish that the code is free of defects or stable under prolonged load.

## Not tested or not fully verified

- Long recordings, sustained-load stability, hardware minimum requirements, stress and slow-disk tests.
- Independent verification of missing or repeated source frames: no burned-in frame counter was used. The NDI dropped-frame counter does not detect every possible loss.
- Visual playback in a media player; decoding all frames verifies codec readability but not appearance or player compatibility.
- All buttons and input boundaries, privacy-mask placement and clearing, file-collision choices, no-source behavior, start/stop edge cases and other window sizes.
- Low-disk thresholds, network-disconnect behavior, installation on a clean PC, changing grabber settings, and physical calibration.
- Full automated test suite and a complete source-code review.

## Test-plan discrepancy

The draft test plan states that an NDI-reported dropped frame stops recording. The current application instead continues recording and reports the drop. Update or approve the acceptance criteria before using the plan for formal validation.
