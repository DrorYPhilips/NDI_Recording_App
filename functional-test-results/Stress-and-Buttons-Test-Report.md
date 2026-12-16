# NDI-Recorder stress and buttons test report

## Summary

- Date: 2026-12-15, approximately 07:51-07:58 local time.
- Application: NDI-Recorder v1.0, Build 56.
- Scope: selected non-destructive controls and a CPU-load recording using AVI (compressed Lagarith) only.
- Overall result: FAIL for the requested 10-minute recording. The recorder stopped early because its recording buffer filled.
- This is a supplement to the functional test report dated 2026-12-14.

## Environment and method

- Windows 11 Enterprise; Intel Core i7-13850HX, 20 cores / 28 logical processors; approximately 32 GB RAM.
- NDI source: PRO CONVERT, 1920 x 1080 at 60 fps, with a calibration image.
- Recording: AVI compressed with Lagarith, same frame rate as source (60 fps), Monochrome 8-bit, preview open, output on D:.
- CPU load: eight low-priority worker processes. System CPU and memory were sampled approximately every five seconds.
- Planned recording duration: 10 minutes. The test stopped early on the application's buffer-full error.
- This test differs from test-plan P7, which specifies uncompressed AVI. It does not establish a minimum hardware specification.

## Results

| ID | Check | Result | Evidence |
|---|---|---|---|
| S01 | Sustain the requested 10-minute recording under CPU load | FAIL | The recorder stopped automatically; the displayed timer was 00:01:15 and the status stated: "Recording failed: Recording buffer is full; at least one frame was lost." |
| S02 | Failure handling | PASS | The app remained responsive, showed the error and re-enabled Settings and Calibrate. Its NDI dropped-frames counter showed zero, but the buffer error independently reports at least one lost frame. |
| S03 | Partial output readability | PARTIAL | The AVI opened as LAGS, 1920 x 1080, 3,876 frames and 64.6 seconds. Its first, middle and last frames decoded with the installed Lagarith decoder. Complete decoding and visual playback were not checked. |
| B01 | Browse and cancel | PASS | Browse opened Save As; Cancel returned to Settings without changing the path. |
| B02 | Invalid custom frame rate | PASS | Entering 0 fps and attempting Start displayed "Invalid frame rate" and the allowed 1-85 fps range; recording did not start. |
| B03 | Default settings confirmation | PASS | The confirmation appeared and No returned to Settings without applying defaults. |
| B04 | Preview zoom controls | PASS | Plus changed 100% to 125%; minus returned it to 100%; Fit also restored 100% from 125%. |
| B05 | Privacy-mask drawing | BLOCKED | Drawing mode opened, but the permitted UI automation could not deliver a drag. Drawing and clearing a mask were not verified in the live app. |
| B06 | Automated privacy-mask frame checks | PASS | CTest `recording-privacy-masks` passed using synthetic frame checks. This does not replace the blocked UI drawing check. |

## Measurements and artifacts

- In the first 75 seconds of the load monitor, system CPU averaged 51.3% and peaked at 56.5%; system memory usage peaked at 89%, with a minimum 3.23 GiB available. Sampling does not capture every instantaneous peak.
- The output file is `Rec_151226_0753.avi` in this folder, 211,540,992 bytes. It contains the live source image; handle it accordingly.
- The resource samples are in `stress-monitor-20261215.csv` in this folder. CPU workers were stopped after the failure was observed; samples after the recording stopped are not recording measurements.
- Executable SHA-256: `4577CE71A03F71405C012C8FC672651B3C14D8263DE5B11B748685C61045CAA0`.

## Limitations and observations

- The buffer-full error identifies the immediate failure, but this test alone does not establish whether encoding throughput, scheduling or another bottleneck caused the buffer to fill.
- A static calibration image and this particular PC do not represent every source, image, frame rate or workload. No unloaded baseline or 15-fps stress comparison was performed.
- The Save As dialog initially showed the MP4 file filter while Lagarith was selected. The dialog was cancelled; the effect of saving with that filter was not tested.
- No network interruption, disk-filling, slow-disk, grabber-setting, clean-installation or long-duration test was performed.
