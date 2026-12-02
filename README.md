# NDI-Recorder

A small Windows desktop application that records NDI sources to H.264 or
H.265/HEVC MP4, or uncompressed or Lagarith-compressed AVI files.

## Requirements

- 64-bit Windows
- Visual Studio 2022 with the Desktop development with C++ workload
- CMake 3.20 or newer
- The NDI 6 SDK in the bundled `NDI 6 SDK` folder

The NDI runtime and SDK are subject to the license terms supplied with the
bundled SDK.

## Build

From the project directory, run:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
```

The build creates `build\Release\NDI-Recorder\NDI-Recorder.exe` and copies
the NDI runtime DLL and the user guide beside it. Copy the whole
`NDI-Recorder` folder to install it on another PC.

The app supports NDI sources only; it has no USB, VFW camera or capture-card
(Epiphan, Datapath) code. The Multi-Recorder edition, which adds those, is a
separate project in `D:\Projects\Multi_Recording_App`. Both projects started
from the same `src\main.cpp`, but this copy no longer contains the non-NDI
code, so port shared fixes by hand.

The window title shows the app version and a build number, for example
`NDI-Recorder v1.0 (Build 1)`. The build number increases by one whenever
the app's source files, CMake configuration, or SDK enable/disable options
change and the app is rebuilt; rebuilding unchanged sources keeps the same
number. The current number is stored in `build-number.txt` next to
`CMakeLists.txt`, so keep that file with the sources. It does not identify
installed drivers or SDKs.

## Use

Click **Help** in the icon rail or press
**F1** to open the illustrated HTML user guide in the default browser. The
guide source is in `docs\user-guide`; each build copies it to a `user-guide`
folder next to the exe. Keep the `user-guide` folder with the application when you copy it to
another PC.

The main window uses a dark theme with a Windows dark title bar. An icon rail on
the left switches between five pages:

- **Record**: the live preview, a large recording timer, the round record
  button and a summary of the settings.
- **Source**: the NDI device IP, the NDI groups, the list of discovered
  sources, a small preview and the source status.
- **Output**: the output file, format, bitrate, Lagarith codec options,
  Record FPS, color and **Default settings**.
- **Masks**: a large preview for drawing privacy masks, with a list of the
  masks that can delete them one by one.
- **System**: load graphs, the recording drive with its free-space limits,
  and stream and network details.

The line under the header and its badge show the state: green READY, amber NO
SOURCE, red RECORDING and cyan DRAWING MASK. The status line and a meter bar for
CPU, memory, disk, GPU and free space are shown on every page. On the Record and
Masks pages, drag the splitter between the preview and the side panel to resize
the preview; double-click it to hide or show the panel. The preview keeps up to
1280x720 pixels, so it stays sharp when enlarged. The Source, Output and Masks
pages are locked while recording.

Choose a discovered NDI source, output path, and format, then click the
record button. Click it again to finalize the file. MP4 uses
Windows Media Foundation encoders; HEVC requires a compatible installed
encoder. AVI supports uncompressed video or the separately installed 64-bit
Lagarith VFW codec.

To install Lagarith 1.3.27, run `lagarith\LagarithSetup_1327.exe`. Or, for a
manual install, run `lagarith\Lagarith_1327\install.bat` from an administrator
command prompt. It copies the 64-bit and 32-bit codecs into the Windows system
folders and registers them.

**Default settings** restores the built-in defaults: NDI device IP
`172.22.2.2`, NDI groups `Public,Intrasight_Plus,IntraSight`, format AVI
(Lagarith), bitrate Auto with Variable off, Record FPS 15, color Monochrome
8-bit (green channel). The same values are used on first start. It also writes
the default Lagarith codec options to `HKCU\Software\Lagarith`: Enable Null
Frames off, Always Suggest RGB for Output on, Use Multithreading on, Prevent
Upsampling When Decoding off, Mode RGB. These options are per user and apply
to every program that uses Lagarith. All defaults are defined by the
`kDefault...` constants near the top of
`src\main.cpp`. The save folder and file name are not changed. The button is on
the Output page and asks for confirmation, listing the values it will apply.

If the output file already exists, choose **Overwrite existing file**,
**Use numbered filename** (for example, `video_1.mp4`, skipping names already in
use), **Choose another filename...**, or **Cancel**. Cancel is the default.
Choosing another existing filename shows the same options again. The final
filename is shown in **Save to** before recording starts.

**Color** selects **Source color** or **Monochrome 8-bit (green
channel)** (default). Monochrome uses each pixel's green value as its gray level and
ignores red and blue, which suits sync-on-green (SOG) and other signals that
carry the image only on green. The preview shows the result. **AVI (uncompressed)** is saved as true
8-bit grayscale (a quarter of the color file size). MP4 and Lagarith encoders
don't accept 8-bit grayscale input, so those files store neutral gray in
their normal color format. MP4 encoding uses limited-range luma, and some
Lagarith color modes can also slightly change gray levels.

For MP4, choose **Auto**, **4**, **8**, **16** or **40** Mbps, or **Custom** and
enter a target bitrate in Mbps (a whole number from 1 to 1000). **Auto** keeps
the encoder's automatic selection. The encoder's actual
bitrate can differ from the target. For Lagarith AVI, the Output page shows the
codec's current options from `HKCU\Software\Lagarith`; select **Codec
settings...** to open the codec's own configuration dialog. Settings selected
there are applied to subsequent Lagarith recordings during this app session.
Lagarith compresses losslessly in its chosen color format; choosing a
subsampled color mode can change RGB colors during conversion. Compression
also adds CPU load, so check that the system can keep up with the source.

On the development machine, the generated Lagarith AVI decoded correctly with
FFmpeg and by calling the VFW codec directly, but Windows'
`AVIStreamGetFrame` decoder path crashed. Verify playback with your intended
player; some VFW-based applications may be affected.

To find an NDI device at a different IP address, open the **Source** page, enter
its numeric IPv4 or IPv6 address in **NDI device IP** and click **Apply IP**.
Wait a few seconds and click the source in **Discovered sources** if it is not
selected automatically. Clear the field and apply it to return to default
discovery. To set which NDI groups are searched, enter one or more group names
separated by commas in **NDI groups** and click **Apply**. The default,
`Public,Intrasight_Plus,IntraSight`, is set by `kDefaultNdiGroups` in
`src\main.cpp` and is used until other groups are saved; **Default**, or a blank
field, restores it. Include `Public` if public sources are
needed. The IP and groups do not change the device's network
configuration. RTSP cameras are not currently supported.

### NDI device settings

**Open device web page** on the Source page opens the web settings page of the
selected NDI device (`http://<source IP>/`) in the default browser. If no NDI
source is selected yet, it opens the page for the applied **NDI device IP**
instead. The device's own login, if any, applies.

The applied **NDI device IP** and receive groups are saved in `settings.ini` in
the same folder as the exe, so they travel with the folder when it is
copied. The folder must be writable; otherwise the app warns that the settings
could not be saved. On first start, if there is no `settings.ini` there, the
device IP from an earlier version's `%APPDATA%\NDI-Recorder\settings.ini` is used.

The preview shows the selected source before and during recording. It displays
"Waiting for video" when no recent frames are received. The recording timer
starts when the first frame is written and remains visible after stopping.
The Source page shows the source resolution, frame rate and numeric IP when
available. The meter bar at the bottom of every page shows system-wide CPU,
memory, disk activity and the busiest GPU engine; the System page adds graphs
of the last 90 seconds. Disk activity can exceed 100% across multiple disks.
Unavailable measurements are shown as N/A.

The meter bar and the System page also show the free space on the recording
drive. Below 20 GB it is marked LOW, and below 15 GB it is marked STOP. After 10
seconds of recording, the Record and System pages estimate the time left from
the file's growth.

### Disk space protection

- **Start is blocked** when the recording drive has less than 15 GB free.
- **Recording stops automatically** when free space drops below 15 GB. The
  check runs every 1.5 seconds, and frames already queued are saved.
- **System drive warning:** if the folder is on the Windows system drive, the
  app asks for confirmation before starting, because a full system drive can
  make Windows unstable.

These thresholds are fixed in the source (`kDiskWarnBytes` and `kDiskStopBytes`).
A long recording can still fill a drive faster than the check can react to
very high write rates. Keep the recording drive well clear of full.

This version records video only. AVI files can be large.

### Recording frame rate

**Record FPS** defaults to **15 FPS**. Alternatively, choose **Source**
(same as source), **30**, **7.5**, or **Custom**.
Custom FPS accepts 1 through 85 FPS with up to three decimal places, using a
decimal point (for example, `12.5` or `29.97`). The selection is retained for
subsequent recordings until the app closes and cannot be changed while recording.

The selected FPS applies to every source and output format. It changes the saved
video, not the capture device settings or preview. Frames are intentionally
skipped or repeated using their capture-arrival times to keep real-time playback
duration, rounded up to the next output frame. A rate above the source rate does
not create additional motion detail. Conversion cannot recover frames lost
upstream; existing capture-loss checks and recording-buffer limits still apply.
All received frames pass through the recording queue before conversion.

With **Same as source**, the file uses the source-reported rate.

## Frame buffering and limitations

NDI capture uses a queue of up to 4 GiB of frame data and runs separately
from file encoding. When capture ends, queued frames are written
before the output is finalized; this can take time after clicking Stop.

There is **no disk-backed spool yet**. If the memory queue fills, recording
stops and reports that at least one frame was lost, after attempting to save
the frames already queued. Insufficient memory, an encoder failure or a disk
write failure can also interrupt recording and prevent queued frames from
being saved. NDI receiver-reported video drops stop recording and are reported.
The application cannot reliably detect all losses inside the source device
or the network. A 60 fps source requires a capture path,
encoder, disk and system capable of sustaining its data rate; no finite
buffer guarantees zero frame loss.
