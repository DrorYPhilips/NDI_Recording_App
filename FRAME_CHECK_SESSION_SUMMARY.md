# Frame Check session summary (for the recording-app project)

## Problem being investigated
The recording app converts a 60 fps source into a 15 fps clip, and the saved clip is wrong, with frames missing.
Expected result: every 4th source frame, so an on-screen 60 Hz counter should advance by exactly **+4** per saved frame.

## Test evidence from `F:/15fps.avi`
- The clip is 1920x1080, 228 frames, 15 fps, 15.2 s, Lagarith AVI.
- Counter readings: 205 steps of **+4**, 11 of **+5**, and 11 of **+3**. The odd steps come in pairs, for example
  `953, 956, 961, 965` and `969, 972, 977`.
- Meaning: about 1 in 20 saved frames comes from a source frame one position early or late. This is irregular
  sampling, not a clean 4-to-1 decimation.
- Under the rule "any step that is not +4 is a drop", the clip shows 22 drops. The counters reported missing were
  957, 960, 973, 976, 1113, 1116, 1221, 1224, 1289, 1292, 1297, 1300, 1349, 1352, 1365, 1368, 1437, 1440, 1529,
  1536, 1613 and 1616.
- Net effect: the clip is not a stable 4:1 selection of the source, though overall timing stays about right.

## Where to look in the recording app
1. Check whether it picks frames by **time** (nearest source frame to each 1/15 s tick) or by **count** (every 4th
   received frame). Time-based picking with source jitter gives exactly this +/-1 pattern.
2. Log the source frame index or timestamp at the moment each frame is written, and compare it with the saved counter.
3. Check for receive-queue drops before decimation (the NDI performance counters report dropped frames), and for any
   frame duplication or retiming in the writer or encoder.
4. After a fix, record a clip of the counter and run Frame Check on it. A clean result is 0 drops and 0 duplicates
   at +4.

## What Frame Check does
- App in `cpp_qt_app/` (C++17, Qt 6 Widgets, OpenCV, Tesseract). Run `cpp_qt_app/Run FrameCheck.cmd`; the portable
  copy is in `cpp_qt_app/dist/FrameCheck`. Version 1.0, the build number is in `cpp_qt_app/build_number.txt`.
- It reads the on-screen counter from a cropped box on every frame, then reports dropped frames, duplicated frames
  and unresolved readings. A report is saved beside the video as `frame_check_results*.txt`. A stopped scan writes
  no report.
- The counter step comes from the video frame rate, assuming a 60 Hz counter: 60 = +1, 30 = +2, 20 = +3, 15 = +4,
  7.5 = +8. For other frame rates the app asks for the step.
- Drop rule: every expected counter (previous reading plus one step) before the next reading is a dropped frame, and
  a reading that arrives sooner than a full step is one more. A repeated counter is a duplicate. Backwards counters,
  suspect OCR readings and impossible jumps (bigger than the whole video could advance) are listed as unresolved and
  are not counted.
- UI: video info line (resolution, duration, fps, counter step), green/red Dropped and Duplicated windows, a Stop
  button, and live CPU, memory, drive-busy and NVIDIA GPU meters.

## Lessons worth carrying over
- **Counter font matters.** A slashed-zero font was misread by Tesseract (1001 read as 1061, 1013 as 16013), which
  produced thousands of fake drops. The fix groups identical glyph shapes across all frames and lets a majority vote
  decide each digit. Crop boxes that cut off the bottom of the digits make reading harder.
- **GPU/CUDA does not help OCR here.** Decoding the 1080p video dominated the run time, and OCR was already under a
  millisecond per frame.
- **Metering approach:** Windows performance counters (`PhysicalDisk`) for how busy a drive is, and NVIDIA's
  `nvml.dll` for NVIDIA GPU load. Both are reusable in the NDI recording app, which already has a similar
  CPU/memory/disk monitor.

## Reusing the code
Start from `cpp_qt_app/main.cpp`. These pieces are self-contained:
- `analyzeSequence` (drop rule),
- `GlyphClassifier` and `readCounter` (digit voting),
- `PerformanceMonitor` and `NvidiaGpuMonitor` (system meters).
