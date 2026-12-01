# Technologies used in NDI-Recorder

| Name | Description |
|---|---|
| API, Application Programming Interface | A set of rules and specifications that allow different software systems to communicate and exchange data with each other. |
| AVI File Format | Audio Video Interleave - a multimedia container format introduced by Microsoft that stores audio and video data for synchronous playback. |
| BGRX | 32-bit pixel format with blue, green, red and one unused byte per pixel. Internal frame format of the software. |
| C++17 | C++ programming language, ISO standard 2017. The software is written in native C++17. |
| CMake / CTest | Open-source build system generator and test driver used to build the software and run its automated tests. |
| COM | Microsoft Component Object Model. Platform-independent, distributed, object-oriented system for creating binary software components. Used by Media Foundation. |
| DLL, Dynamic Link Library | A binary file that contains reusable code and data, allowing multiple programs to share functionality. |
| Edition | NDI-Recorder, the build that records NDI sources only. |
| GDI | Windows Graphics Device Interface. Used to draw the live preview (StretchDIBits). |
| H.264 / H.265 (HEVC) | Lossy video compression standards. Used for MP4 recordings through Windows Media Foundation encoders. |
| Lagarith | Third-party lossless VFW video codec (FourCC LAGS). Optional AVI compression. |
| Media Foundation | Microsoft Windows multimedia platform. Used to write MP4 files (Sink Writer). |
| MP4 File Format | MPEG-4 Part 14 multimedia container format. |
| NDI | Network Device Interface - royalty-free video-over-IP protocol by Vizrt NDI AB. The app receives NDI sources over the network. |
| NDI 6 SDK | Software Development Kit for NDI (Processing.NDI.Lib.x64.dll). Used to discover and receive NDI sources. |
| PDH | Windows Performance Data Helper API. Used to display system disk and GPU load. |
| SDK | Software Development Kit. Collection of tools, libraries, documentation and code samples. |
| VFW | Microsoft Video for Windows. Used for the AVI file API (AVIFile) and the Lagarith codec (ICOpen). |
| Visual Studio / MSVC | Microsoft Visual Studio 2022 IDE and C++ compiler used to build the software. |
| Win32 API | Native Windows application programming interface used for the user interface. |
