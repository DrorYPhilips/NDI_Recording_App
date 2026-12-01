# Image Acquisition Processing Structures and Interfaces (NDI-Recorder)

| Name | Description |
|---|---|
| `NDIlib_video_frame_v2_t` structure | NDI SDK video frame (BGRX, size, stride, frame rate). Also used internally as the common frame description passed to the writers. |
| `CameraFrame` structure | Internal frame: width, height, frame rate and a copy of the 32-bit BGRX pixels. Produced by the NDI capture path. |
| `PreviewFrame` structure | Down-scaled copy (maximum 480 x 270) of the latest frame plus source information, shown in the preview window and the information bar. |
| `CameraQueue` structure | Thread-safe FIFO of `CameraFrame`s with arrival time, limited to 4 GiB of pixel data. Signals the writer with a condition variable. |
| `RecordingOptions` structure | Recording parameters selected by the user: source, output path, format, MP4 bitrate, variable-bitrate flag, Lagarith codec state, output frame rate, monochrome flag and privacy masks. |
| `VideoWriter` interface | Abstract writer with `Write(frame)` and `Finish()`. Implemented by `AviWriter`, `Mp4Writer` and the `GreenToGrayWriter` decorator. |
| `BITMAPINFOHEADER` structure | Windows bitmap header used for the AVI stream format. The GDI preview uses `BITMAPINFO`, which contains it. |
| `IMFSample` / `IMFMediaType` | Media Foundation sample and format interfaces used for MP4 encoding. |
| `settings.ini` | File next to the application exe. Stores the NDI discovery IP address (`[NDI] DeviceIp`) and the NDI receive groups (`[NDI] GroupsUtf16`, UTF-16 code units as hex). |
| Device web page | `http://<NDI source IP>/` opened in the default browser by the "NDI settings..." button. |
