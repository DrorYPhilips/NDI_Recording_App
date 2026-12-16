# Lagarith recording retest

## Result: FAIL

- Date: 2026-12-15, approximately 08:11-08:14.
- Application: NDI-Recorder v1.0, Build 56.
- Configuration: 1920 x 1080 NDI source at 60 fps; AVI compressed with Lagarith, same frame rate as source, monochrome, preview open, output on D:.
- Method: repeat the earlier stress recording after other applications were closed, without artificial CPU load. Target duration: 10 minutes.
- Outcome: recording stopped automatically at the displayed time of 00:03:00. Status: "Recording failed: Recording buffer is full; at least one frame was lost." The NDI dropped-frames counter showed zero, but does not include this buffer loss.

## Measurements

- Before starting the first attempt, approximately 14.6 GiB RAM was available. A brief first attempt was stopped when the source image changed; its recording was deleted with the user's approval.
- During this retest, sampled system CPU averaged 38.3% and peaked at 70%; system memory usage peaked at 66.2%, with at least 10.71 GiB available at sample times. Recorder private memory peaked at 3.92 GiB.
- The previous test, with artificial CPU load, stopped at approximately 1 minute 15 seconds. The source content differed, so the two timings do not isolate the effect of closing applications or removing load.
- The partial AVI has 10,079 indexed frames, a reported duration of 167.983 seconds, and a size of exactly 4,294,967,296 bytes (4 GiB). First, middle, and last frame entries were readable by the AVI API; frame decoding and playback were not verified.
- The exact 4-GiB file size warrants investigation, but this test does not establish whether an AVI size limit contributed to the buffer filling.

## Evidence and limitations

- Recording: `Rec_151226_0811.avi` in this folder. It contains the source video and should be handled accordingly.
- Resource samples: `baseline-monitor-20261215-0811.csv` in this folder. Samples are periodic and may miss peaks.
- No source-frame counter was used; not all frame losses can be detected by the app's NDI counter.
- This test does not identify whether encoding, disk writing, scheduling, the AVI container or another cause limited throughput. It does not establish a minimum hardware specification.
