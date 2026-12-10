#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <vfw.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mfobjects.h>
#include <mftransform.h>
#include <strmif.h>
#include <codecapi.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include "app_version.h"

#define APP_NAME_A "NDI-Recorder"
#define APP_NAME_W L"NDI-Recorder"
#include <Processing.NDI.Lib.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <deque>
#include <exception>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

// GDI+ headers use unqualified min and max, which NOMINMAX removes.
using std::max;
using std::min;
#include <gdiplus.h>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "mf.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "vfw32.lib")

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kWindowClass[] = L"NdiRecorderWindow";
constexpr wchar_t kPreviewClass[] = L"NdiRecorderPreview";
constexpr wchar_t kAppName[] = APP_NAME_W;
constexpr wchar_t kWindowTitle[] = APP_NAME_W L" v" APP_VERSION L" (Build " APP_BUILD_NUMBER L")";
constexpr UINT kStatusMessage = WM_APP + 1;
constexpr int kSourceControl = 1001;
constexpr int kRefreshControl = 1002;
constexpr int kPathControl = 1003;
constexpr int kBrowseControl = 1004;
constexpr int kFormatControl = 1005;
constexpr int kRecordControl = 1006;
constexpr int kStatusControl = 1007;
constexpr int kTimerControl = 1008;
constexpr int kStreamInfoControl = 1009;
constexpr int kAddressInfoControl = 1010;
constexpr int kDiscoveryIpControl = 1012;
constexpr int kApplyIpControl = 1013;
constexpr int kCodecSettingsControl = 1014;
constexpr int kBitrateControl = 1015;
constexpr int kVariableBitrateControl = 1016;
constexpr int kFrameRateControl = 1017;
constexpr int kCustomFrameRate = 4;
constexpr int kColorControl = 1018;
constexpr int kColorMonochrome = 1;
constexpr int kHelpControl = 1019;
constexpr int kDevicePageControl = 1020;
constexpr int kPrivacyMaskControl = 1021;
constexpr int kClearPrivacyMasksControl = 1022;
constexpr int kZoomInPreviewControl = 1023;
constexpr int kZoomOutPreviewControl = 1024;
constexpr int kZoomFitPreviewControl = 1025;
constexpr int kGroupsControl = 1026;
constexpr int kApplyGroupsControl = 1027;
constexpr int kDefaultSettingsControl = 1028;
constexpr int kDefaultGroupsControl = 1029;
constexpr int kSourceListControl = 1030;
constexpr int kCustomFrameRateControl = 1031;
constexpr int kCustomBitrateControl = 1032;
constexpr int kOpenFolderControl = 1033;
// Icon rail buttons: Record and Settings (one per page).
constexpr int kRailControl = 1100;
constexpr int kRailPages = 2;
// Option buttons: group * 10 + index (see SegmentGroup).
constexpr int kSegmentControl = 1200;
// Used when no groups are saved, so devices in these groups are found on first start.
constexpr wchar_t kDefaultNdiGroups[] = L"Public,Intrasight_Plus,IntraSight";
constexpr int kFormatAvi = 1;
constexpr int kFormatHevc = 2;
constexpr int kFormatLagarith = 3;

// Default settings, used at startup and by the "Default settings" button.
// Combo box values are list positions:
//   format:     0 = MP4 (H.264), 1 = AVI (uncompressed), 2 = MP4 (HEVC), 3 = AVI (compressed Lagarith)
//   bitrate:    0 = Auto, 1 = 4 Mbps, 2 = 8 Mbps, 3 = 16 Mbps, 4 = 40 Mbps
//   frame rate: 0 = Same as source, 1 = 30 FPS, 2 = 15 FPS, 3 = 7.5 FPS, 4 = Custom
//   color:      0 = Source color, 1 = Monochrome
// kDefaultNdiGroups (above) is the default groups list.
constexpr wchar_t kDefaultDeviceIp[] = L"172.22.2.2";
constexpr int kDefaultFormat = kFormatLagarith;
constexpr int kDefaultBitrate = 0;
constexpr bool kDefaultVariableBitrate = false;
constexpr int kDefaultFrameRate = 2;
constexpr wchar_t kDefaultCustomFrameRate[] = L"";
constexpr int kDefaultColor = 1;
// Default Lagarith codec options, written to HKCU\Software\Lagarith by "Default settings".
// The codec keeps its options there per user, shared by every program that uses it.
constexpr bool kDefaultLagarithNullFrames = false;
constexpr bool kDefaultLagarithSuggestRgb = true;
constexpr bool kDefaultLagarithMultithread = true;
constexpr bool kDefaultLagarithNoUpsample = false;
constexpr wchar_t kDefaultLagarithMode[] = L"RGB";  // RGBA, RGB, YUY2 or YV12
constexpr DWORD kLagarithFourCC = mmioFOURCC('L', 'A', 'G', 'S');

enum class RecordingFormat {
    H264Mp4,
    UncompressedAvi,
    HevcMp4,
    LagarithAvi
};

struct NdiSource {
    std::wstring name;
    std::string ndiName;
    std::string address;
};

class ComApartment {
public:
    ComApartment() {
        const HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(result)) {
            throw std::runtime_error("Initializing recording thread COM failed with HRESULT " +
                                     std::to_string(static_cast<unsigned int>(result)));
        }
        initialized_ = true;
    }

    ~ComApartment() {
        if (initialized_) {
            CoUninitialize();
        }
    }

private:
    bool initialized_ = false;
};

struct FrameRate {
    int numerator;
    int denominator;
};

struct PrivacyMask {
    double left = 0;
    double top = 0;
    double right = 0;
    double bottom = 0;
};

int64_t FrameTime(int64_t index, int64_t numerator, int64_t denominator,
                  int64_t ticksPerSecond) {
    // Split the calculation to avoid overflow in long, fractional-rate recordings.
    const int64_t scale = ticksPerSecond * denominator;
    return (index / numerator) * scale + (index % numerator) * scale / numerator;
}

struct RecordingOptions {
    NdiSource source;
    std::wstring path;
    RecordingFormat format = RecordingFormat::H264Mp4;
    std::optional<UINT32> bitrate;
    bool variableBitrate = false;
    std::vector<uint8_t> codecState;
    std::optional<FrameRate> frameRate;
    bool monochrome = false;
    std::vector<PrivacyMask> privacyMasks;
};

HWND g_window = nullptr;
HWND g_sourceControl = nullptr;
HWND g_pathControl = nullptr;
HWND g_formatControl = nullptr;
HWND g_recordControl = nullptr;
HWND g_statusControl = nullptr;
HWND g_timerControl = nullptr;
HWND g_previewControl = nullptr;
HWND g_streamInfoControl = nullptr;
HWND g_addressInfoControl = nullptr;
HWND g_discoveryIpControl = nullptr;
HWND g_groupsControl = nullptr;
HWND g_sourceListControl = nullptr;
HWND g_bitrateControl = nullptr;
HWND g_customBitrateControl = nullptr;
HWND g_variableBitrateControl = nullptr;
HWND g_codecSettingsControl = nullptr;
HWND g_frameRateControl = nullptr;
HWND g_customFrameRateControl = nullptr;
HWND g_colorControl = nullptr;
HWND g_privacyMaskControl = nullptr;
HWND g_clearPrivacyMasksControl = nullptr;
// The MP4 bitrate is a custom value typed by the user rather than a preset.
bool g_customBitrate = false;
bool g_monochromePreview = kDefaultColor == kColorMonochrome;
constexpr size_t kMaxPrivacyMasks = 5;
std::vector<PrivacyMask> g_privacyMasks;
std::optional<PrivacyMask> g_dragPrivacyMask;
std::optional<NdiSource> g_privacyMaskSource;
bool g_drawingPrivacyMask = false;
double g_dragPrivacyStartX = 0;
double g_dragPrivacyStartY = 0;
constexpr double kMaxPreviewZoom = 8.0;
constexpr double kPreviewZoomStep = 1.25;
struct PreviewView {
    double zoom = 1.0;
    double panX = 0;
    double panY = 0;
};
PreviewView g_recordView;
bool g_panningRecordPreview = false;
POINT g_panStartPoint{};
PreviewView g_panStartView;
std::vector<uint8_t> g_lagarithState;
void UpdatePrivacyMaskControls();
void ClearPrivacyMasks();
void SyncSourceList();
void InvalidateZoomLabel();
void InvalidateChrome();
void InvalidateSegments();
void RefreshLagarithOptions();
void LayoutControls(HWND window);
std::vector<NdiSource> g_sources;
bool SamePrivacyMaskSource(const NdiSource& left, const NdiSource& right) {
    return left.ndiName == right.ndiName;
}
NDIlib_find_instance_t g_finder = nullptr;

struct NdiSettings {
    std::wstring deviceIp = kDefaultDeviceIp;
    std::wstring groups = kDefaultNdiGroups;
};

NdiSettings g_ndiSettings;
// Network state for the header badge. g_lastVideo is when the preview last had a fresh frame;
// g_connectionLost is set when a source that was sending video disappears from discovery.
std::chrono::steady_clock::time_point g_lastVideo{};
bool g_connectionLost = false;
bool g_networkUp = true;
std::thread g_worker;
std::atomic<bool> g_stopRequested{false};
std::atomic<int64_t> g_requestedStopTime{0};
std::atomic<bool> g_closing{false};
std::atomic<ULONGLONG> g_recordStart{0};
std::atomic<ULONGLONG> g_recordEnd{0};
bool g_recording = false;

struct PreviewFrame {
    int width = 0;
    int height = 0;
    int sourceWidth = 0;
    int sourceHeight = 0;
    int frameRateN = 0;
    int frameRateD = 0;
    std::vector<uint8_t> pixels;
    std::chrono::steady_clock::time_point received;
};

std::string g_previewName;
std::string g_previewAddress;

struct CameraFrame {
    int width = 0;
    int height = 0;
    int rateN = 0;
    int rateD = 0;
    std::vector<uint8_t> pixels;

    NDIlib_video_frame_v2_t VideoFrame() {
        NDIlib_video_frame_v2_t frame{};
        frame.xres = width;
        frame.yres = height;
        frame.frame_rate_N = rateN;
        frame.frame_rate_D = rateD;
        frame.FourCC = NDIlib_FourCC_video_type_BGRX;
        frame.line_stride_in_bytes = width * 4;
        frame.p_data = pixels.data();
        return frame;
    }
};

struct QueuedCameraFrame {
    std::shared_ptr<CameraFrame> frame;
    std::chrono::steady_clock::time_point received;
};

struct CameraQueue {
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<QueuedCameraFrame> frames;
    size_t bytes = 0;
    size_t maxBytes = size_t{4} * 1024 * 1024 * 1024;
    bool recording = false;
    std::optional<std::chrono::steady_clock::time_point> stopped;
    std::string error;
};

struct PreviewSession {
    std::atomic<bool> stop{false};
    std::thread worker;
    std::mutex mutex;
    std::shared_ptr<const PreviewFrame> frame;
    std::wstring error;
};

PreviewSession g_recordPreview;
std::atomic<bool>& g_stopPreview = g_recordPreview.stop;
std::thread& g_previewWorker = g_recordPreview.worker;
std::mutex& g_previewMutex = g_recordPreview.mutex;
std::shared_ptr<const PreviewFrame>& g_previewFrame = g_recordPreview.frame;
std::wstring& g_previewError = g_recordPreview.error;

struct SystemLoad {
    std::optional<double> cpu;
    std::optional<double> memory;
    std::optional<double> disk;
    std::optional<double> gpu;
};

class PerformanceMonitor {
public:
    PerformanceMonitor() {
        if (PdhOpenQueryW(nullptr, 0, &query_) != ERROR_SUCCESS) {
            return;
        }
        PdhAddEnglishCounterW(query_, L"\\PhysicalDisk(_Total)\\% Disk Time", 0, &disk_);
        PdhAddEnglishCounterW(query_, L"\\GPU Engine(*)\\Utilization Percentage", 0, &gpu_);
        PdhCollectQueryData(query_);
    }

    ~PerformanceMonitor() {
        if (query_) PdhCloseQuery(query_);
    }

    SystemLoad Sample() {
        SystemLoad load;
        FILETIME idle{}, kernel{}, user{};
        if (GetSystemTimes(&idle, &kernel, &user)) {
            const auto value = [](const FILETIME& time) {
                return (static_cast<uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
            };
            const uint64_t idleTime = value(idle);
            const uint64_t totalTime = value(kernel) + value(user);
            if (previousTotal_ && totalTime > previousTotal_ && idleTime >= previousIdle_) {
                const uint64_t totalDelta = totalTime - previousTotal_;
                const uint64_t idleDelta = idleTime - previousIdle_;
                if (idleDelta <= totalDelta) {
                    load.cpu = 100.0 * static_cast<double>(totalDelta - idleDelta) /
                        static_cast<double>(totalDelta);
                }
            }
            previousIdle_ = idleTime;
            previousTotal_ = totalTime;
        }

        MEMORYSTATUSEX memory{sizeof(memory)};
        if (GlobalMemoryStatusEx(&memory)) load.memory = memory.dwMemoryLoad;
        if (query_ && PdhCollectQueryData(query_) == ERROR_SUCCESS) {
            PDH_FMT_COUNTERVALUE value{};
            if (disk_ && PdhGetFormattedCounterValue(disk_, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100,
                                                     nullptr, &value) == ERROR_SUCCESS &&
                (value.CStatus == PDH_CSTATUS_VALID_DATA || value.CStatus == PDH_CSTATUS_NEW_DATA)) {
                load.disk = value.doubleValue;
            }
            load.gpu = GpuUtilization();
        }
        return load;
    }

private:
    std::optional<double> GpuUtilization() {
        if (!gpu_) return std::nullopt;
        DWORD bytes = 0;
        DWORD count = 0;
        if (PdhGetFormattedCounterArrayW(gpu_, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100,
                                         &bytes, &count, nullptr) != PDH_MORE_DATA || !bytes) {
            return std::nullopt;
        }
        std::vector<uint8_t> buffer(bytes);
        auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer.data());
        if (PdhGetFormattedCounterArrayW(gpu_, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100,
                                         &bytes, &count, items) != ERROR_SUCCESS) {
            return std::nullopt;
        }
        std::unordered_map<std::wstring, double> engines;
        for (DWORD i = 0; i < count; ++i) {
            if (!items[i].szName ||
                (items[i].FmtValue.CStatus != PDH_CSTATUS_VALID_DATA &&
                 items[i].FmtValue.CStatus != PDH_CSTATUS_NEW_DATA)) continue;
            const std::wstring name(items[i].szName);
            const auto luid = name.find(L"luid_");
            if (luid == std::wstring::npos) continue;
            engines[name.substr(luid)] += std::max(0.0, items[i].FmtValue.doubleValue);
        }
        if (engines.empty()) return std::nullopt;
        double busiest = 0;
        for (const auto& engine : engines) busiest = std::max(busiest, engine.second);
        return std::min(busiest, 100.0);
    }

    PDH_HQUERY query_ = nullptr;
    PDH_HCOUNTER disk_ = nullptr;
    PDH_HCOUNTER gpu_ = nullptr;
    uint64_t previousIdle_ = 0;
    uint64_t previousTotal_ = 0;
};

std::unique_ptr<PerformanceMonitor> g_performanceMonitor;

std::wstring Utf8ToWide(const char* value) {
    if (!value || !*value) {
        return {};
    }

    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value, -1, nullptr, 0);
    if (size <= 0) {
        return L"(unreadable source name)";
    }

    std::wstring result(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value, -1, result.data(), size);
    result.pop_back();
    return result;
}

std::wstring NumericSourceAddress(const std::string& address) {
    std::wstring value = Utf8ToWide(address.c_str());
    const auto scheme = value.find(L"://");
    if (scheme != std::wstring::npos) value.erase(0, scheme + 3);
    const auto end = value.find_first_of(L"/?#");
    if (end != std::wstring::npos) value.resize(end);
    if (!value.empty() && value.front() == L'[') {
        const auto close = value.find(L']');
        if (close == std::wstring::npos ||
            (close + 1 < value.size() && value[close + 1] != L':')) return {};
        value = value.substr(1, close - 1);
    } else {
        const auto firstColon = value.find(L':');
        if (firstColon != std::wstring::npos && firstColon == value.rfind(L':')) {
            value.resize(firstColon);
        }
    }
    IN_ADDR ipv4{};
    IN6_ADDR ipv6{};
    return InetPtonW(AF_INET, value.c_str(), &ipv4) == 1 ||
           InetPtonW(AF_INET6, value.c_str(), &ipv6) == 1 ? value : std::wstring{};
}

bool IsNumericIp(const std::wstring& address) {
    IN_ADDR ipv4{};
    IN6_ADDR ipv6{};
    return InetPtonW(AF_INET, address.c_str(), &ipv4) == 1 ||
           InetPtonW(AF_INET6, address.c_str(), &ipv6) == 1;
}

std::wstring HResultMessage(const wchar_t* operation, HRESULT result) {
    wchar_t message[96]{};
    swprintf_s(message, L"%s failed (0x%08X).", operation, static_cast<unsigned int>(result));
    return message;
}

void CheckHResult(HRESULT result, const wchar_t* operation) {
    if (FAILED(result)) {
        std::string operationText;
        while (*operation) {
            operationText.push_back(static_cast<char>(*operation++));
        }
        throw std::runtime_error(operationText + " failed with HRESULT " +
                                 std::to_string(static_cast<unsigned int>(result)));
    }
}

void CheckAviResult(HRESULT result, const wchar_t* operation) {
    if (result != AVIERR_OK) {
        std::string operationText;
        while (*operation) {
            operationText.push_back(static_cast<char>(*operation++));
        }
        throw std::runtime_error(operationText + " failed with AVI error " +
                                 std::to_string(static_cast<unsigned int>(result)));
    }
}

void SetStatus(const std::wstring& text) {
    if (g_statusControl) {
        SetWindowTextW(g_statusControl, text.c_str());
    }
}

void PostStatus(std::wstring text) {
    if (g_closing.load()) {
        return;
    }
    auto* message = new std::wstring(std::move(text));
    if (!PostMessageW(g_window, kStatusMessage, 0, reinterpret_cast<LPARAM>(message))) {
        delete message;
    }
}

struct ReceiverDeleter {
    void operator()(NDIlib_recv_instance_t receiver) const {
        if (receiver) {
            NDIlib_recv_destroy(receiver);
        }
    }
};

struct VideoFrameGuard {
    NDIlib_recv_instance_t receiver;
    NDIlib_video_frame_v2_t* frame;

    ~VideoFrameGuard() {
        NDIlib_recv_free_video_v2(receiver, frame);
    }
};

class VideoWriter {
public:
    virtual ~VideoWriter() = default;
    virtual void Write(const NDIlib_video_frame_v2_t& frame) = 0;
    virtual void Finish() = 0;
};

int VideoStride(const NDIlib_video_frame_v2_t& frame) {
    return frame.line_stride_in_bytes == 0 ? frame.xres * 4 : frame.line_stride_in_bytes;
}

size_t ValidateFrame(const NDIlib_video_frame_v2_t& frame) {
    if (frame.xres <= 0 || frame.yres <= 0 || frame.xres > 16384 || frame.yres > 16384) {
        throw std::runtime_error("The NDI source reported an invalid video size.");
    }
    if (!frame.p_data ||
        (frame.FourCC != NDIlib_FourCC_video_type_BGRX &&
         frame.FourCC != NDIlib_FourCC_video_type_BGRA)) {
        throw std::runtime_error("The NDI receiver did not provide BGRX video.");
    }

    const auto rowBytes = static_cast<size_t>(frame.xres) * 4;
    const int stride = VideoStride(frame);
    if (stride < 0 || static_cast<size_t>(stride) < rowBytes) {
        throw std::runtime_error("The NDI video frame has an unsupported row stride.");
    }
    return rowBytes;
}

void CopyBottomUp(const NDIlib_video_frame_v2_t& frame, uint8_t* destination,
                  size_t rowBytes) {
    for (int y = 0; y < frame.yres; ++y) {
        const auto* source = frame.p_data +
            static_cast<size_t>(frame.yres - 1 - y) * VideoStride(frame);
        std::copy_n(source, rowBytes, destination + static_cast<size_t>(y) * rowBytes);
    }
}

class AviWriter final : public VideoWriter {
public:
    AviWriter(const std::wstring& path, const NDIlib_video_frame_v2_t& frame,
              bool lagarith = false, const std::vector<uint8_t>& codecState = {},
              bool monochrome = false)
        : width_(frame.xres), height_(frame.yres), rowBytes_(ValidateFrame(frame)),
          codecState_(codecState), monochrome_(monochrome && !lagarith) {
        if (width_ > LONG_MAX / 4 ||
            static_cast<size_t>(height_) > std::numeric_limits<size_t>::max() / rowBytes_) {
            throw std::runtime_error("The video frame is too large to write.");
        }
        // 8-bit DIB rows are padded to a multiple of four bytes.
        outputRowBytes_ = monochrome_ ? (static_cast<size_t>(width_) + 3) / 4 * 4 : rowBytes_;
        const size_t frameBytes = outputRowBytes_ * height_;
        if (frameBytes > static_cast<size_t>(LONG_MAX) ||
            frameBytes > std::numeric_limits<DWORD>::max()) {
            throw std::runtime_error("The video frame is too large for AVI.");
        }
        buffer_.resize(frameBytes);

        if (lagarith) {
            HIC codec = ICOpen(ICTYPE_VIDEO, kLagarithFourCC, ICMODE_COMPRESS);
            if (!codec) {
                throw std::runtime_error(
                    "Lagarith encoder is unavailable. Install the 64-bit Lagarith VFW codec.");
            }
            ICClose(codec);
        }
        AVIFileInit();
        initialized_ = true;

        const HRESULT openResult = AVIFileOpen(&file_, path.c_str(),
                                               OF_CREATE | OF_WRITE | OF_SHARE_DENY_NONE, nullptr);
        if (openResult != AVIERR_OK) {
            FinishResources();
            CheckAviResult(openResult, L"Opening AVI file");
        }

        AVISTREAMINFO streamInfo{};
        streamInfo.fccType = streamtypeVIDEO;
        streamInfo.fccHandler = lagarith ? kLagarithFourCC : BI_RGB;
        streamInfo.dwScale = static_cast<DWORD>(std::max(frame.frame_rate_D, 1));
        streamInfo.dwRate = static_cast<DWORD>(std::max(frame.frame_rate_N, 1));
        streamInfo.dwSuggestedBufferSize = static_cast<DWORD>(frameBytes);
        SetRect(&streamInfo.rcFrame, 0, 0, width_, height_);

        const HRESULT streamResult = AVIFileCreateStream(file_, &stream_, &streamInfo);
        if (streamResult != AVIERR_OK) {
            FinishResources();
            CheckAviResult(streamResult, L"Creating AVI video stream");
        }
        if (lagarith) {
            AVICOMPRESSOPTIONS compression{};
            compression.fccType = streamtypeVIDEO;
            compression.fccHandler = kLagarithFourCC;
            compression.dwQuality = static_cast<DWORD>(ICQUALITY_DEFAULT);
            compression.lpParms = codecState_.empty() ? nullptr : codecState_.data();
            compression.cbParms = static_cast<DWORD>(codecState_.size());
            const HRESULT result = AVIMakeCompressedStream(&compressedStream_, stream_, &compression, nullptr);
            if (result != AVIERR_OK) {
                FinishResources();
                CheckAviResult(result, L"Creating Lagarith AVI stream");
            }
        }

        bitmap_ = {};
        bitmap_.biSize = sizeof(bitmap_);
        bitmap_.biWidth = width_;
        bitmap_.biHeight = height_;
        bitmap_.biPlanes = 1;
        bitmap_.biBitCount = monochrome_ ? 8 : 32;
        bitmap_.biCompression = BI_RGB;
        bitmap_.biSizeImage = static_cast<DWORD>(frameBytes);

        struct {
            BITMAPINFOHEADER header;
            RGBQUAD colors[256];
        } grayFormat{};
        if (monochrome_) {
            bitmap_.biClrUsed = 256;
            grayFormat.header = bitmap_;
            for (int level = 0; level < 256; ++level) {
                const auto value = static_cast<BYTE>(level);
                grayFormat.colors[level] = {value, value, value, 0};
            }
        }
        const HRESULT formatResult = monochrome_
            ? AVIStreamSetFormat(stream_, 0, &grayFormat, sizeof(grayFormat))
            : AVIStreamSetFormat(compressedStream_ ? compressedStream_ : stream_, 0,
                                 &bitmap_, sizeof(bitmap_));
        if (formatResult != AVIERR_OK) {
            FinishResources();
            CheckAviResult(formatResult, L"Setting AVI video format");
        }
    }

    ~AviWriter() override {
        FinishResources();
    }

    void Write(const NDIlib_video_frame_v2_t& frame) override {
        EnsureMatchingFrame(frame);
        if (monochrome_) {
            for (int y = 0; y < height_; ++y) {
                const auto* source = frame.p_data +
                    static_cast<size_t>(height_ - 1 - y) * VideoStride(frame);
                auto* destination = buffer_.data() + static_cast<size_t>(y) * outputRowBytes_;
                for (int x = 0; x < width_; ++x) destination[x] = source[x * 4 + 1];
            }
        } else {
            CopyBottomUp(frame, buffer_.data(), rowBytes_);
        }

        if (frameIndex_ == LONG_MAX) {
            throw std::runtime_error("The AVI recording reached its frame limit.");
        }
        const HRESULT result = AVIStreamWrite(
            compressedStream_ ? compressedStream_ : stream_, frameIndex_, 1, buffer_.data(),
            static_cast<LONG>(buffer_.size()), AVIIF_KEYFRAME, nullptr, nullptr);
        CheckAviResult(result, L"Writing AVI video frame");
        ++frameIndex_;
    }

    void Finish() override {
        FinishResources();
    }

private:
    void EnsureMatchingFrame(const NDIlib_video_frame_v2_t& frame) const {
        ValidateFrame(frame);
        if (frame.xres != width_ || frame.yres != height_) {
            throw std::runtime_error("The NDI video size changed during recording.");
        }
    }

    void FinishResources() {
        if (compressedStream_) {
            AVIStreamRelease(compressedStream_);
            compressedStream_ = nullptr;
        }
        if (stream_) {
            AVIStreamRelease(stream_);
            stream_ = nullptr;
        }
        if (file_) {
            AVIFileRelease(file_);
            file_ = nullptr;
        }
        if (initialized_) {
            AVIFileExit();
            initialized_ = false;
        }
    }

    int width_;
    int height_;
    size_t rowBytes_;
    size_t outputRowBytes_ = 0;
    PAVIFILE file_ = nullptr;
    PAVISTREAM stream_ = nullptr;
    PAVISTREAM compressedStream_ = nullptr;
    BITMAPINFOHEADER bitmap_{};
    std::vector<uint8_t> buffer_;
    std::vector<uint8_t> codecState_;
    bool monochrome_ = false;
    LONG frameIndex_ = 0;
    bool initialized_ = false;
};

void ApplyRateControl(IMFSinkWriter* writer, DWORD streamIndex, UINT32 bitrate, bool variable) {
    ComPtr<ICodecAPI> codec;
    if (FAILED(writer->GetServiceForStream(streamIndex, GUID_NULL, IID_PPV_ARGS(&codec)))) return;
    VARIANT mode;
    VariantInit(&mode);
    mode.vt = VT_UI4;
    mode.ulVal = variable ? eAVEncCommonRateControlMode_PeakConstrainedVBR
                          : eAVEncCommonRateControlMode_CBR;
    codec->SetValue(&CODECAPI_AVEncCommonRateControlMode, &mode);
    if (variable) {
        VARIANT maxRate;
        VariantInit(&maxRate);
        maxRate.vt = VT_UI4;
        maxRate.ulVal = bitrate * 2;
        codec->SetValue(&CODECAPI_AVEncCommonMaxBitRate, &maxRate);
    }
}

class Mp4Writer final : public VideoWriter {
public:
    Mp4Writer(const std::wstring& path, const NDIlib_video_frame_v2_t& frame, bool hevc = false,
              std::optional<UINT32> bitrate = std::nullopt, bool variableBitrate = false)
        : width_(frame.xres), height_(frame.yres), rowBytes_(ValidateFrame(frame)) {
        if (static_cast<size_t>(height_) > std::numeric_limits<DWORD>::max() / rowBytes_) {
            throw std::runtime_error("The video frame is too large to write.");
        }

        frameRateN_ = static_cast<UINT32>(std::max(frame.frame_rate_N, 1));
        frameRateD_ = static_cast<UINT32>(std::max(frame.frame_rate_D, 1));

        CheckHResult(MFStartup(MF_VERSION), L"Starting Media Foundation");
        mfStarted_ = true;
        try {
            ComPtr<IMFAttributes> writerAttributes;
            if (hevc) {
                CheckHResult(MFCreateAttributes(&writerAttributes, 1),
                             L"Creating HEVC encoder settings");
                CheckHResult(writerAttributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE),
                             L"Enabling hardware encoding");
            }
            CheckHResult(MFCreateSinkWriterFromURL(path.c_str(), nullptr, writerAttributes.Get(), &sinkWriter_),
                         L"Creating MP4 writer");

            ComPtr<IMFMediaType> outputType;
            CheckHResult(MFCreateMediaType(&outputType), L"Creating MP4 output type");
            CheckHResult(outputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video),
                         L"Setting MP4 media type");
            CheckHResult(outputType->SetGUID(MF_MT_SUBTYPE,
                                              hevc ? MFVideoFormat_HEVC : MFVideoFormat_H264),
                         L"Selecting MP4 compression");
            CheckHResult(outputType->SetUINT32(MF_MT_AVG_BITRATE, bitrate.value_or(Bitrate())),
                         L"Setting MP4 bitrate");
            CheckHResult(outputType->SetUINT32(MF_MT_INTERLACE_MODE,
                                               MFVideoInterlace_Progressive),
                         L"Setting MP4 scan mode");
            CheckHResult(MFSetAttributeSize(outputType.Get(), MF_MT_FRAME_SIZE,
                                            static_cast<UINT32>(width_),
                                            static_cast<UINT32>(height_)),
                         L"Setting MP4 frame size");
            CheckHResult(MFSetAttributeRatio(outputType.Get(), MF_MT_FRAME_RATE,
                                             frameRateN_, frameRateD_),
                         L"Setting MP4 frame rate");
            CheckHResult(MFSetAttributeRatio(outputType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1),
                         L"Setting MP4 pixel aspect ratio");
            CheckHResult(sinkWriter_->AddStream(outputType.Get(), &streamIndex_),
                         L"Adding MP4 video stream");

            ComPtr<IMFMediaType> inputType;
            CheckHResult(MFCreateMediaType(&inputType), L"Creating MP4 input type");
            CheckHResult(inputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video),
                         L"Setting MP4 input type");
            CheckHResult(inputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32),
                         L"Selecting RGB video input");
            CheckHResult(inputType->SetUINT32(MF_MT_INTERLACE_MODE,
                                              MFVideoInterlace_Progressive),
                         L"Setting MP4 input scan mode");
            CheckHResult(MFSetAttributeSize(inputType.Get(), MF_MT_FRAME_SIZE,
                                            static_cast<UINT32>(width_),
                                            static_cast<UINT32>(height_)),
                         L"Setting MP4 input frame size");
            CheckHResult(MFSetAttributeRatio(inputType.Get(), MF_MT_FRAME_RATE,
                                             frameRateN_, frameRateD_),
                         L"Setting MP4 input frame rate");
            CheckHResult(MFSetAttributeRatio(inputType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1),
                         L"Setting MP4 input pixel aspect ratio");
            const HRESULT inputResult = sinkWriter_->SetInputMediaType(streamIndex_, inputType.Get(), nullptr);
            if (FAILED(inputResult) && hevc) {
                throw std::runtime_error(
                    "Could not configure H.265/HEVC encoding (HRESULT " +
                    std::to_string(static_cast<unsigned int>(inputResult)) +
                    "). Check that a compatible Windows HEVC encoder is installed.");
            }
            CheckHResult(inputResult, L"Configuring MP4 video input");
            if (bitrate.has_value()) {
                ApplyRateControl(sinkWriter_.Get(), streamIndex_, *bitrate, variableBitrate);
            }
            const HRESULT beginResult = sinkWriter_->BeginWriting();
            if (FAILED(beginResult) && hevc) {
                throw std::runtime_error(
                    "Could not start H.265/HEVC encoding (HRESULT " +
                    std::to_string(static_cast<unsigned int>(beginResult)) +
                    "). Check that a compatible Windows HEVC encoder is installed.");
            }
            CheckHResult(beginResult, L"Starting MP4 recording");
            buffer_.resize(rowBytes_ * height_);
        } catch (...) {
            if (sinkWriter_) {
                sinkWriter_->Finalize();
            }
            sinkWriter_.Reset();
            MFShutdown();
            mfStarted_ = false;
            throw;
        }
    }

    ~Mp4Writer() override {
        if (sinkWriter_ && !finished_) {
            sinkWriter_->Finalize();
        }
        sinkWriter_.Reset();
        if (mfStarted_) {
            MFShutdown();
        }
    }

    void Write(const NDIlib_video_frame_v2_t& frame) override {
        ValidateFrame(frame);
        if (frame.xres != width_ || frame.yres != height_) {
            throw std::runtime_error("The NDI video size changed during recording.");
        }
        CopyBottomUp(frame, buffer_.data(), rowBytes_);

        ComPtr<IMFMediaBuffer> mediaBuffer;
        CheckHResult(MFCreateMemoryBuffer(static_cast<DWORD>(buffer_.size()), &mediaBuffer),
                     L"Allocating MP4 frame");
        BYTE* destination = nullptr;
        DWORD maxLength = 0;
        DWORD currentLength = 0;
        CheckHResult(mediaBuffer->Lock(&destination, &maxLength, &currentLength),
                     L"Locking MP4 frame");
        std::copy(buffer_.begin(), buffer_.end(), destination);
        const HRESULT unlockResult = mediaBuffer->Unlock();
        CheckHResult(unlockResult, L"Unlocking MP4 frame");
        CheckHResult(mediaBuffer->SetCurrentLength(static_cast<DWORD>(buffer_.size())),
                     L"Setting MP4 frame size");

        ComPtr<IMFSample> sample;
        CheckHResult(MFCreateSample(&sample), L"Creating MP4 sample");
        CheckHResult(sample->AddBuffer(mediaBuffer.Get()), L"Adding MP4 frame");
        const auto time = FrameTime(frameIndex_, frameRateN_, frameRateD_, 10'000'000);
        const auto nextTime = FrameTime(frameIndex_ + 1, frameRateN_, frameRateD_, 10'000'000);
        CheckHResult(sample->SetSampleTime(time),
                     L"Setting MP4 frame time");
        CheckHResult(sample->SetSampleDuration(nextTime - time), L"Setting MP4 frame duration");
        CheckHResult(sinkWriter_->WriteSample(streamIndex_, sample.Get()),
                     L"Writing MP4 video frame");
        ++frameIndex_;
    }

    void Finish() override {
        if (sinkWriter_ && !finished_) {
            CheckHResult(sinkWriter_->Finalize(), L"Finalizing MP4 file");
            finished_ = true;
        }
    }

private:
    UINT32 Bitrate() const {
        const uint64_t pixels = static_cast<uint64_t>(width_) * height_;
        const uint64_t fps = std::max<uint32_t>(frameRateN_ / frameRateD_, 1);
        const uint64_t suggested = pixels * fps / 5;
        return static_cast<UINT32>(std::clamp<uint64_t>(suggested, 2'000'000, 20'000'000));
    }

    int width_;
    int height_;
    size_t rowBytes_;
    UINT32 frameRateN_ = 30;
    UINT32 frameRateD_ = 1;
    DWORD streamIndex_ = 0;
    LONGLONG frameIndex_ = 0;
    bool mfStarted_ = false;
    bool finished_ = false;
    ComPtr<IMFSinkWriter> sinkWriter_;
    std::vector<uint8_t> buffer_;
};

// Encoders without 8-bit grayscale input receive neutral gray (B = G = R) frames.
class GreenToGrayWriter final : public VideoWriter {
public:
    explicit GreenToGrayWriter(std::unique_ptr<VideoWriter> writer) : writer_(std::move(writer)) {}

    void Write(const NDIlib_video_frame_v2_t& frame) override {
        const size_t rowBytes = ValidateFrame(frame);
        pixels_.resize(rowBytes * frame.yres);
        for (int y = 0; y < frame.yres; ++y) {
            const auto* source = frame.p_data + static_cast<size_t>(y) * VideoStride(frame);
            auto* destination = pixels_.data() + static_cast<size_t>(y) * rowBytes;
            for (int x = 0; x < frame.xres; ++x) {
                const uint8_t level = source[x * 4 + 1];
                destination[x * 4] = destination[x * 4 + 1] = destination[x * 4 + 2] = level;
                destination[x * 4 + 3] = 255;
            }
        }
        auto gray = frame;
        gray.FourCC = NDIlib_FourCC_video_type_BGRX;
        gray.line_stride_in_bytes = static_cast<int>(rowBytes);
        gray.p_data = pixels_.data();
        writer_->Write(gray);
    }

    void Finish() override {
        writer_->Finish();
    }

private:
    std::unique_ptr<VideoWriter> writer_;
    std::vector<uint8_t> pixels_;
};

class PrivacyMaskWriter final : public VideoWriter {
public:
    PrivacyMaskWriter(std::unique_ptr<VideoWriter> writer, std::vector<PrivacyMask> masks)
        : writer_(std::move(writer)), masks_(std::move(masks)) {}

    void Write(const NDIlib_video_frame_v2_t& frame) override {
        const size_t rowBytes = ValidateFrame(frame);
        if (static_cast<size_t>(frame.yres) >
            std::numeric_limits<size_t>::max() / rowBytes) {
            throw std::runtime_error("The video frame is too large to mask.");
        }
        pixels_.resize(rowBytes * static_cast<size_t>(frame.yres));
        for (int y = 0; y < frame.yres; ++y) {
            std::copy_n(frame.p_data + static_cast<size_t>(y) * VideoStride(frame),
                        rowBytes, pixels_.data() + static_cast<size_t>(y) * rowBytes);
        }

        for (const auto& mask : masks_) {
            const int left = std::clamp(static_cast<int>(std::floor(
                std::clamp(mask.left, 0.0, 1.0) * frame.xres)), 0, frame.xres);
            const int top = std::clamp(static_cast<int>(std::floor(
                std::clamp(mask.top, 0.0, 1.0) * frame.yres)), 0, frame.yres);
            const int right = std::clamp(static_cast<int>(std::ceil(
                std::clamp(mask.right, 0.0, 1.0) * frame.xres)), 0, frame.xres);
            const int bottom = std::clamp(static_cast<int>(std::ceil(
                std::clamp(mask.bottom, 0.0, 1.0) * frame.yres)), 0, frame.yres);
            for (int y = top; y < bottom; ++y) {
                for (int x = left; x < right; ++x) {
                    auto* pixel = pixels_.data() +
                        (static_cast<size_t>(y) * frame.xres + x) * 4;
                    pixel[0] = pixel[1] = pixel[2] = 128;
                    pixel[3] = 255;
                }
            }
        }

        auto masked = frame;
        masked.line_stride_in_bytes = static_cast<int>(rowBytes);
        masked.p_data = pixels_.data();
        writer_->Write(masked);
    }

    void Finish() override {
        writer_->Finish();
    }

private:
    std::unique_ptr<VideoWriter> writer_;
    std::vector<PrivacyMask> masks_;
    std::vector<uint8_t> pixels_;
};

std::unique_ptr<VideoWriter> CreateWriter(const RecordingOptions& options,
                                         const NDIlib_video_frame_v2_t& firstFrame) {
    auto outputFrame = firstFrame;
    if (options.frameRate) {
        outputFrame.frame_rate_N = options.frameRate->numerator;
        outputFrame.frame_rate_D = options.frameRate->denominator;
    }
    std::unique_ptr<VideoWriter> writer;
    if (options.format == RecordingFormat::UncompressedAvi) {
        writer = std::make_unique<AviWriter>(options.path, outputFrame, false,
                                             options.codecState, options.monochrome);
    } else if (options.format == RecordingFormat::LagarithAvi) {
        writer = std::make_unique<AviWriter>(options.path, outputFrame, true, options.codecState);
    } else {
        writer = std::make_unique<Mp4Writer>(
            options.path, outputFrame, options.format == RecordingFormat::HevcMp4, options.bitrate,
            options.variableBitrate);
    }
    if (options.monochrome && options.format != RecordingFormat::UncompressedAvi) {
        writer = std::make_unique<GreenToGrayWriter>(std::move(writer));
    }
    if (!options.privacyMasks.empty()) {
        writer = std::make_unique<PrivacyMaskWriter>(std::move(writer), options.privacyMasks);
    }
    return writer;
}

class FrameRateConverter {
public:
    FrameRateConverter(VideoWriter& writer, FrameRate rate) : writer_(writer), rate_(rate) {
        if (rate.numerator <= 0 || rate.denominator <= 0) {
            throw std::runtime_error("The recording frame rate must be positive.");
        }
    }

    void Write(std::shared_ptr<CameraFrame> frame,
               std::chrono::steady_clock::time_point received) {
        ValidateFrame(frame->VideoFrame());
        if (!previous_) {
            first_ = received;
            previous_ = std::move(frame);
            WritePrevious();
        } else {
            if (frame->width != previous_->width || frame->height != previous_->height) {
                throw std::runtime_error("The video size changed during recording.");
            }
            if (received < last_) {
                throw std::runtime_error("Video capture timestamps moved backwards.");
            }
            Finish(received);
            previous_ = std::move(frame);
        }
        last_ = received;
    }

    void Finish(std::chrono::steady_clock::time_point end) {
        if (!previous_) return;
        const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(end - first_).count();
        while (NextFrameTime() < elapsed) WritePrevious();
    }

private:
    int64_t NextFrameTime() const {
        return FrameTime(frameIndex_, rate_.numerator, rate_.denominator, 1'000'000'000);
    }

    void WritePrevious() {
        auto frame = previous_->VideoFrame();
        frame.frame_rate_N = rate_.numerator;
        frame.frame_rate_D = rate_.denominator;
        writer_.Write(frame);
        ++frameIndex_;
    }

    VideoWriter& writer_;
    FrameRate rate_;
    std::shared_ptr<CameraFrame> previous_;
    std::chrono::steady_clock::time_point first_{};
    std::chrono::steady_clock::time_point last_{};
    int64_t frameIndex_ = 0;
};

std::shared_ptr<CameraFrame> CopyCameraFrame(const BYTE* top, ptrdiff_t stride,
                                             int width, int height, int bits,
                                             int rateN, int rateD);

void StopQueue(CameraQueue& queue, const std::string& error = {},
               std::chrono::steady_clock::time_point stopped = std::chrono::steady_clock::now()) {
    {
        std::lock_guard<std::mutex> lock(queue.mutex);
        if (queue.error.empty()) queue.error = error;
        if (!queue.stopped) queue.stopped = stopped;
        queue.recording = false;
    }
    queue.changed.notify_all();
}

bool QueueFrame(CameraQueue& queue, std::shared_ptr<CameraFrame> frame) {
    std::lock_guard<std::mutex> lock(queue.mutex);
    if (!queue.recording) return false;
    if (frame->pixels.size() > queue.maxBytes - queue.bytes) {
        queue.error = "Recording buffer is full; at least one frame was lost.";
        queue.stopped = std::chrono::steady_clock::now();
        queue.recording = false;
        queue.changed.notify_all();
        return false;
    }
    queue.frames.push_back({std::move(frame), std::chrono::steady_clock::now()});
    queue.bytes += queue.frames.back().frame->pixels.size();
    queue.changed.notify_one();
    return true;
}

bool QueueIsRecording(CameraQueue& queue) {
    std::lock_guard<std::mutex> lock(queue.mutex);
    return queue.recording;
}

bool WriteQueuedFrames(CameraQueue& queue, const RecordingOptions& options) {
    ComApartment apartment;
    std::unique_ptr<VideoWriter> writer;
    std::optional<FrameRateConverter> converter;
    std::chrono::steady_clock::time_point stopped;
    std::string captureError;
    for (;;) {
        QueuedCameraFrame queued;
        {
            std::unique_lock<std::mutex> lock(queue.mutex);
            queue.changed.wait(lock, [&queue] {
                return !queue.frames.empty() || !queue.recording;
            });
            if (queue.frames.empty()) {
                captureError = queue.error;
                stopped = queue.stopped.value_or(std::chrono::steady_clock::now());
                break;
            }
            queued = std::move(queue.frames.front());
            queue.frames.pop_front();
            queue.bytes -= queued.frame->pixels.size();
        }
        const auto& cameraFrame = queued.frame;
        if (cameraFrame->rateN <= 0 || cameraFrame->rateD <= 0) {
            throw std::runtime_error("The source did not report a valid frame rate.");
        }
        auto frame = cameraFrame->VideoFrame();
        if (!writer) {
            writer = CreateWriter(options, frame);
            if (options.frameRate) converter.emplace(*writer, *options.frameRate);
            PostStatus(L"Recording video...");
        }
        if (converter) converter->Write(cameraFrame, queued.received);
        else writer->Write(frame);
        if (!g_recordStart.load()) g_recordStart.store(GetTickCount64());
    }
    if (g_recordStart.load() && !g_recordEnd.load()) g_recordEnd.store(GetTickCount64());
    if (converter) converter->Finish(stopped);
    if (writer) writer->Finish();
    if (!captureError.empty()) throw std::runtime_error(captureError);
    return writer != nullptr;
}

void PostRecordingResult(const std::string& error, bool wroteFrames) {
    if (!error.empty()) {
        PostStatus(L"Recording failed: " + std::wstring(error.begin(), error.end()));
    } else if (wroteFrames) {
        PostStatus(L"Recording saved.");
    } else {
        PostStatus(L"Stopped before video arrived; no file was created.");
    }
}

void Record(RecordingOptions options) {
    CameraQueue queue;
    std::thread writerThread;
    std::string writerError;
    bool wroteFrames = false;
    try {
        NDIlib_recv_create_v3_t settings;
        settings.source_to_connect_to = NDIlib_source_t(
            options.source.ndiName.c_str(), options.source.address.c_str());
        settings.color_format = NDIlib_recv_color_format_BGRX_BGRA;
        settings.bandwidth = NDIlib_recv_bandwidth_highest;
        settings.allow_video_fields = false;
        settings.p_ndi_recv_name = APP_NAME_A;

        std::unique_ptr<NDIlib_recv_instance_type, ReceiverDeleter> receiver(
            NDIlib_recv_create_v3(&settings));
        if (!receiver) {
            throw std::runtime_error("Could not create the NDI receiver.");
        }

        NDIlib_recv_connect(receiver.get(), &settings.source_to_connect_to);
        queue.recording = true;
        writerThread = std::thread([&] {
            try {
                wroteFrames = WriteQueuedFrames(queue, options);
            } catch (const std::exception& error) {
                writerError = error.what();
                StopQueue(queue, writerError);
            } catch (...) {
                writerError = "Unexpected recording writer error.";
                StopQueue(queue, writerError);
            }
        });

        while (!g_stopRequested.load() && QueueIsRecording(queue)) {
            NDIlib_video_frame_v2_t frame{};
            const auto frameType = NDIlib_recv_capture_v3(
                receiver.get(), &frame, nullptr, nullptr, 250);
            if (frameType == NDIlib_frame_type_video) {
                VideoFrameGuard frameGuard{receiver.get(), &frame};
                if (g_stopRequested.load()) break;
                ValidateFrame(frame);
                QueueFrame(queue, CopyCameraFrame(frame.p_data, VideoStride(frame),
                    frame.xres, frame.yres, 32, frame.frame_rate_N, frame.frame_rate_D));
            } else if (frameType == NDIlib_frame_type_error) {
                throw std::runtime_error("The NDI connection was lost.");
            }
            NDIlib_recv_performance_t dropped{};
            NDIlib_recv_get_performance(receiver.get(), nullptr, &dropped);
            if (dropped.video_frames > 0) {
                throw std::runtime_error("NDI receiver dropped " +
                    std::to_string(dropped.video_frames) + " video frame(s).");
            }
        }
    } catch (const std::exception& error) {
        StopQueue(queue, error.what());
    } catch (...) {
        StopQueue(queue, "Unexpected NDI capture error.");
    }
    const int64_t requestedStop = g_requestedStopTime.load();
    StopQueue(queue, {}, g_stopRequested.load() && requestedStop
        ? std::chrono::steady_clock::time_point(std::chrono::nanoseconds(requestedStop))
        : std::chrono::steady_clock::now());
    if (writerThread.joinable()) writerThread.join();
    if (g_recordStart.load() && !g_recordEnd.load()) g_recordEnd.store(GetTickCount64());
    if (writerError.empty()) {
        std::lock_guard<std::mutex> lock(queue.mutex);
        writerError = queue.error;
    }
    PostRecordingResult(writerError, wroteFrames);
}

// The preview can fill most of the window, so it keeps up to 1280x720 pixels to stay sharp.
constexpr double kMaxPreviewWidth = 1280.0;
constexpr double kMaxPreviewHeight = 720.0;

std::shared_ptr<PreviewFrame> MakePreviewFrame(const NDIlib_video_frame_v2_t& frame) {
    ValidateFrame(frame);
    const double scale = std::min({1.0, kMaxPreviewWidth / frame.xres, kMaxPreviewHeight / frame.yres});
    auto preview = std::make_shared<PreviewFrame>();
    preview->width = std::max(1, static_cast<int>(frame.xres * scale));
    preview->height = std::max(1, static_cast<int>(frame.yres * scale));
    preview->sourceWidth = frame.xres;
    preview->sourceHeight = frame.yres;
    preview->frameRateN = frame.frame_rate_N;
    preview->frameRateD = frame.frame_rate_D;
    preview->pixels.resize(static_cast<size_t>(preview->width) * preview->height * 4);
    preview->received = std::chrono::steady_clock::now();
    for (int y = 0; y < preview->height; ++y) {
        const int sourceY = static_cast<int>(
            static_cast<int64_t>(y) * frame.yres / preview->height);
        const auto* row = frame.p_data + static_cast<size_t>(sourceY) * VideoStride(frame);
        for (int x = 0; x < preview->width; ++x) {
            const int sourceX = static_cast<int>(
                static_cast<int64_t>(x) * frame.xres / preview->width);
            std::copy_n(row + static_cast<size_t>(sourceX) * 4, 4,
                        preview->pixels.data() +
                            (static_cast<size_t>(y) * preview->width + x) * 4);
        }
    }
    return preview;
}

std::shared_ptr<CameraFrame> CopyCameraFrame(const BYTE* top, ptrdiff_t stride,
                                             int width, int height, int bits,
                                             int rateN, int rateD) {
    if (!top || width <= 0 || height <= 0 || width > INT_MAX / 4 ||
        (bits != 24 && bits != 32) || stride == PTRDIFF_MIN ||
        static_cast<uint64_t>(width) * height * 4 > 128ULL * 1024 * 1024 ||
        static_cast<uint64_t>(stride < 0 ? -stride : stride) <
            static_cast<uint64_t>(width) * (bits / 8)) {
        throw std::runtime_error("The source returned an unsupported video frame.");
    }
    auto result = std::make_shared<CameraFrame>();
    result->width = width;
    result->height = height;
    result->rateN = rateN;
    result->rateD = rateD;
    result->pixels.resize(static_cast<size_t>(width) * height * 4);
    for (int y = 0; y < height; ++y) {
        const BYTE* row = top + static_cast<ptrdiff_t>(y) * stride;
        BYTE* output = result->pixels.data() + static_cast<size_t>(y) * width * 4;
        if (bits == 32) {
            std::copy_n(row, static_cast<size_t>(width) * 4, output);
        } else {
            for (int x = 0; x < width; ++x) {
                std::copy_n(row + static_cast<size_t>(x) * 3, 3, output + static_cast<size_t>(x) * 4);
                output[static_cast<size_t>(x) * 4 + 3] = 255;
            }
        }
    }
    return result;
}

void Preview(NdiSource source, PreviewSession* session) {
    try {
        NDIlib_recv_create_v3_t settings;
        settings.source_to_connect_to = NDIlib_source_t(
            source.ndiName.c_str(), source.address.c_str());
        settings.color_format = NDIlib_recv_color_format_BGRX_BGRA;
        settings.bandwidth = NDIlib_recv_bandwidth_highest;
        settings.allow_video_fields = false;
        settings.p_ndi_recv_name = APP_NAME_A " Preview";

        std::unique_ptr<NDIlib_recv_instance_type, ReceiverDeleter> receiver(
            NDIlib_recv_create_v3(&settings));
        if (!receiver) {
            throw std::runtime_error("Could not create the preview receiver.");
        }

        auto lastUpdate = std::chrono::steady_clock::time_point{};
        while (!session->stop.load()) {
            NDIlib_video_frame_v2_t frame{};
            const auto frameType = NDIlib_recv_capture_v3(
                receiver.get(), &frame, nullptr, nullptr, 250);
            if (frameType == NDIlib_frame_type_video) {
                VideoFrameGuard frameGuard{receiver.get(), &frame};
                const auto now = std::chrono::steady_clock::now();
                if (now - lastUpdate < std::chrono::milliseconds(100)) {
                    continue;
                }
                auto preview = MakePreviewFrame(frame);
                {
                    std::lock_guard<std::mutex> lock(session->mutex);
                    session->frame = std::move(preview);
                    session->error.clear();
                }
                lastUpdate = now;
            } else if (frameType == NDIlib_frame_type_error) {
                throw std::runtime_error("The preview connection was lost.");
            }
        }
    } catch (const std::exception& error) {
        const std::string message = error.what();
        std::lock_guard<std::mutex> lock(session->mutex);
        session->frame.reset();
        session->error = std::wstring(message.begin(), message.end());
    } catch (...) {
        std::lock_guard<std::mutex> lock(session->mutex);
        session->frame.reset();
        session->error = L"Preview failed with an unexpected error.";
    }
}

void StopPreviewSession(PreviewSession& session) {
    session.stop.store(true);
    if (session.worker.joinable()) {
        session.worker.join();
    }
    {
        std::lock_guard<std::mutex> lock(session.mutex);
        session.frame.reset();
        session.error.clear();
    }
}

void StartPreviewSession(PreviewSession& session, const NdiSource& source) {
    session.stop.store(false);
    try {
        session.worker = std::thread(Preview, source, &session);
    } catch (const std::exception& error) {
        const std::string message = error.what();
        std::lock_guard<std::mutex> lock(session.mutex);
        session.error = L"Could not start preview: " + std::wstring(message.begin(), message.end());
    }
}

void StopPreview() {
    StopPreviewSession(g_recordPreview);
    g_previewName.clear();
    g_previewAddress.clear();
    if (g_previewControl) {
        InvalidateRect(g_previewControl, nullptr, FALSE);
    }
}

void UpdatePreviewSource(bool force = false) {
    const LRESULT selection = SendMessageW(g_sourceControl, CB_GETCURSEL, 0, 0);
    if (selection == CB_ERR || static_cast<size_t>(selection) >= g_sources.size()) {
        const bool hadMasks = !g_privacyMasks.empty() || g_drawingPrivacyMask;
        ClearPrivacyMasks();
        if (hadMasks) SetStatus(L"Privacy masks cleared because no video source is selected.");
        StopPreview();
        return;
    }
    const NdiSource source = g_sources[static_cast<size_t>(selection)];
    if ((!g_privacyMasks.empty() || g_drawingPrivacyMask) &&
        (!g_privacyMaskSource || !SamePrivacyMaskSource(*g_privacyMaskSource, source))) {
        ClearPrivacyMasks();
        SetStatus(L"Video source changed; privacy masks were cleared.");
    }
    if (!force && g_previewName == source.ndiName &&
        g_previewAddress == source.address &&
        g_previewWorker.joinable()) {
        return;
    }
    StopPreview();
    g_recordView = {};
    g_previewName = source.ndiName;
    g_previewAddress = source.address;
    StartPreviewSession(g_recordPreview, source);
    InvalidateChrome();
}

std::wstring FormatRecordingTime(ULONGLONG start, ULONGLONG end, ULONGLONG now) {
    const ULONGLONG seconds = start == 0 ? 0 : ((end ? end : now) - start) / 1000;
    wchar_t text[64]{};
    swprintf_s(text, L"Recording time: %02llu:%02llu:%02llu",
               seconds / 3600, (seconds / 60) % 60, seconds % 60);
    return text;
}

void UpdateRecordingTimer() {
    const std::wstring text = FormatRecordingTime(
        g_recordStart.load(), g_recordEnd.load(), GetTickCount64());
    // The large timer shows only the time; the label is implied by the page.
    const auto colon = text.find(L": ");
    const std::wstring time = colon == std::wstring::npos ? text : text.substr(colon + 2);
    static std::wstring shown;
    if (time != shown) {
        shown = time;
        SetWindowTextW(g_timerControl, time.c_str());
    }
}

void UpdateStreamInformation() {
    std::shared_ptr<const PreviewFrame> frame;
    {
        std::lock_guard<std::mutex> lock(g_previewMutex);
        frame = g_previewFrame;
    }
    std::wstring stream = L"Video: unavailable";
    if (frame && std::chrono::steady_clock::now() - frame->received < std::chrono::seconds(3)) {
        stream = L"Video: " + std::to_wstring(frame->sourceWidth) + L" x " +
            std::to_wstring(frame->sourceHeight) + L" | Frame rate: ";
        if (frame->frameRateN > 0 && frame->frameRateD > 0) {
            wchar_t rate[32]{};
            swprintf_s(rate, L"%.2f fps",
                       static_cast<double>(frame->frameRateN) / frame->frameRateD);
            stream += rate;
        } else {
            stream += L"N/A";
        }
    }
    SetWindowTextW(g_streamInfoControl, stream.c_str());
    const std::wstring address = NumericSourceAddress(g_previewAddress);
    SetWindowTextW(g_addressInfoControl,
                   (L"Source IP: " + (address.empty() ? std::wstring(L"unavailable") : address)).c_str());
}

void UpdatePrivacyMaskControls() {
    if (!g_privacyMaskControl) return;
    const std::wstring drawLabel = L"Draw mask (" + std::to_wstring(g_privacyMasks.size()) + L"/" +
        std::to_wstring(kMaxPrivacyMasks) + L")";
    SetWindowTextW(g_privacyMaskControl, g_drawingPrivacyMask ? L"Cancel drawing" : drawLabel.c_str());
    EnableWindow(g_privacyMaskControl, !g_recording &&
        (g_drawingPrivacyMask || g_privacyMasks.size() < kMaxPrivacyMasks));
    EnableWindow(g_clearPrivacyMasksControl, !g_recording && !g_privacyMasks.empty());
    InvalidateRect(g_privacyMaskControl, nullptr, FALSE);
    if (g_window) LayoutControls(g_window);
    InvalidateChrome();
}

void ClearPrivacyMasks() {
    g_privacyMasks.clear();
    g_privacyMaskSource.reset();
    g_dragPrivacyMask.reset();
    g_drawingPrivacyMask = false;
    UpdatePrivacyMaskControls();
    if (g_previewControl) InvalidateRect(g_previewControl, nullptr, FALSE);
}

RECT FitPreviewImage(const RECT& area, int frameWidth, int frameHeight) {
    if (frameWidth <= 0 || frameHeight <= 0) return {};
    const double scale = std::min(static_cast<double>(area.right) / frameWidth,
                                  static_cast<double>(area.bottom) / frameHeight);
    const int width = std::max(1, static_cast<int>(frameWidth * scale));
    const int height = std::max(1, static_cast<int>(frameHeight * scale));
    const int x = (area.right - width) / 2;
    const int y = (area.bottom - height) / 2;
    return {x, y, x + width, y + height};
}

PreviewView ClampPreviewView(PreviewView view, const RECT& area, int frameWidth, int frameHeight) {
    view.zoom = std::clamp(view.zoom, 1.0, kMaxPreviewZoom);
    const RECT fit = FitPreviewImage(area, frameWidth, frameHeight);
    const double maxPanX = std::max(0.0, ((fit.right - fit.left) * view.zoom - area.right) / 2.0);
    const double maxPanY = std::max(0.0, ((fit.bottom - fit.top) * view.zoom - area.bottom) / 2.0);
    view.panX = std::clamp(view.panX, -maxPanX, maxPanX);
    view.panY = std::clamp(view.panY, -maxPanY, maxPanY);
    return view;
}

RECT PreviewImageRect(const RECT& area, int frameWidth, int frameHeight,
                      const PreviewView& view = {}) {
    if (frameWidth <= 0 || frameHeight <= 0) return {};
    const PreviewView clamped = ClampPreviewView(view, area, frameWidth, frameHeight);
    const RECT fit = FitPreviewImage(area, frameWidth, frameHeight);
    const int width = std::max(1, static_cast<int>((fit.right - fit.left) * clamped.zoom));
    const int height = std::max(1, static_cast<int>((fit.bottom - fit.top) * clamped.zoom));
    const int x = static_cast<int>(std::lround((area.right - width) / 2.0 + clamped.panX));
    const int y = static_cast<int>(std::lround((area.bottom - height) / 2.0 + clamped.panY));
    return {x, y, x + width, y + height};
}

std::optional<std::pair<double, double>> PreviewCoordinates(
    const RECT& image, POINT point, bool clampToImage) {
    if (image.right <= image.left || image.bottom <= image.top) return std::nullopt;
    if (!clampToImage &&
        (point.x < image.left || point.x >= image.right ||
         point.y < image.top || point.y >= image.bottom)) {
        return std::nullopt;
    }
    const double x = std::clamp(static_cast<double>(point.x - image.left) /
                                (image.right - image.left), 0.0, 1.0);
    const double y = std::clamp(static_cast<double>(point.y - image.top) /
                                (image.bottom - image.top), 0.0, 1.0);
    return std::make_pair(x, y);
}

RECT PrivacyMaskRect(const PrivacyMask& mask, const RECT& image) {
    const int width = image.right - image.left;
    const int height = image.bottom - image.top;
    return {
        image.left + static_cast<int>(std::floor(mask.left * width)),
        image.top + static_cast<int>(std::floor(mask.top * height)),
        image.left + static_cast<int>(std::ceil(mask.right * width)),
        image.top + static_cast<int>(std::ceil(mask.bottom * height))
    };
}

void ZoomRecordPreview(double factor, POINT anchor) {
    if (!g_previewControl) return;
    std::shared_ptr<const PreviewFrame> frame;
    {
        std::lock_guard<std::mutex> lock(g_recordPreview.mutex);
        frame = g_recordPreview.frame;
    }
    if (!frame) return;
    RECT area{};
    GetClientRect(g_previewControl, &area);
    const RECT current = PreviewImageRect(area, frame->width, frame->height, g_recordView);
    const double anchorX = std::clamp(static_cast<double>(anchor.x - current.left) /
                                      (current.right - current.left), 0.0, 1.0);
    const double anchorY = std::clamp(static_cast<double>(anchor.y - current.top) /
                                      (current.bottom - current.top), 0.0, 1.0);
    const RECT fit = FitPreviewImage(area, frame->width, frame->height);
    PreviewView next = g_recordView;
    next.zoom = std::clamp(g_recordView.zoom * factor, 1.0, kMaxPreviewZoom);
    const double width = (fit.right - fit.left) * next.zoom;
    const double height = (fit.bottom - fit.top) * next.zoom;
    next.panX = anchor.x - anchorX * width - (area.right - width) / 2.0;
    next.panY = anchor.y - anchorY * height - (area.bottom - height) / 2.0;
    g_recordView = ClampPreviewView(next, area, frame->width, frame->height);
    InvalidateRect(g_previewControl, nullptr, FALSE);
    InvalidateZoomLabel();
}

LRESULT CALLBACK PreviewProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    PreviewSession* session = &g_recordPreview;
    if (message == WM_ERASEBKGND) {
        return 1;
    }
    if (message == WM_SETCURSOR && LOWORD(lParam) == HTCLIENT && g_drawingPrivacyMask) {
        SetCursor(LoadCursorW(nullptr, IDC_CROSS));
        return TRUE;
    }
    if (message == WM_MOUSEWHEEL) {
        POINT point{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
        ScreenToClient(window, &point);
        const bool zoomIn = GET_WHEEL_DELTA_WPARAM(wParam) > 0;
        ZoomRecordPreview(zoomIn ? kPreviewZoomStep : 1.0 / kPreviewZoomStep, point);
        return 0;
    }
    if (message == WM_RBUTTONDOWN) {
        g_panningRecordPreview = true;
        g_panStartPoint = POINT{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
        g_panStartView = g_recordView;
        SetCapture(window);
        return 0;
    }
    if (message == WM_MOUSEMOVE && g_panningRecordPreview) {
        std::shared_ptr<const PreviewFrame> frame;
        {
            std::lock_guard<std::mutex> lock(session->mutex);
            frame = session->frame;
        }
        if (frame) {
            RECT area{};
            GetClientRect(window, &area);
            const POINT point{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            PreviewView next = g_panStartView;
            next.panX += point.x - g_panStartPoint.x;
            next.panY += point.y - g_panStartPoint.y;
            g_recordView = ClampPreviewView(next, area, frame->width, frame->height);
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;
    }
    if (message == WM_RBUTTONUP && g_panningRecordPreview) {
        g_panningRecordPreview = false;
        if (GetCapture() == window) ReleaseCapture();
        return 0;
    }
    if (message == WM_LBUTTONDOWN &&
        g_drawingPrivacyMask && !g_recording &&
        g_privacyMasks.size() < kMaxPrivacyMasks) {
        std::shared_ptr<const PreviewFrame> frame;
        {
            std::lock_guard<std::mutex> lock(session->mutex);
            frame = session->frame;
        }
        RECT area{};
        GetClientRect(window, &area);
        const RECT image = frame ? PreviewImageRect(area, frame->width, frame->height, g_recordView) : RECT{};
        POINT point{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
        const auto coordinates = frame &&
            std::chrono::steady_clock::now() - frame->received < std::chrono::seconds(3)
            ? PreviewCoordinates(image, point, false) : std::nullopt;
        if (!coordinates) {
            SetStatus(L"Wait for a live preview, then drag inside the video to draw a mask.");
            return 0;
        }
        g_dragPrivacyStartX = coordinates->first;
        g_dragPrivacyStartY = coordinates->second;
        g_dragPrivacyMask = PrivacyMask{
            g_dragPrivacyStartX, g_dragPrivacyStartY,
            g_dragPrivacyStartX, g_dragPrivacyStartY
        };
        SetCapture(window);
        return 0;
    }
    if (message == WM_MOUSEMOVE &&
        g_dragPrivacyMask && GetCapture() == window) {
        std::shared_ptr<const PreviewFrame> frame;
        {
            std::lock_guard<std::mutex> lock(session->mutex);
            frame = session->frame;
        }
        if (frame) {
            RECT area{};
            GetClientRect(window, &area);
            const RECT image = PreviewImageRect(area, frame->width, frame->height, g_recordView);
            POINT point{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            const auto coordinates = PreviewCoordinates(image, point, true);
            if (coordinates) {
                g_dragPrivacyMask = PrivacyMask{
                    std::min(g_dragPrivacyStartX, coordinates->first),
                    std::min(g_dragPrivacyStartY, coordinates->second),
                    std::max(g_dragPrivacyStartX, coordinates->first),
                    std::max(g_dragPrivacyStartY, coordinates->second)
                };
                InvalidateRect(window, nullptr, FALSE);
            }
        }
        return 0;
    }
    if (message == WM_LBUTTONUP &&
        g_dragPrivacyMask && GetCapture() == window) {
        std::shared_ptr<const PreviewFrame> frame;
        {
            std::lock_guard<std::mutex> lock(session->mutex);
            frame = session->frame;
        }
        if (frame) {
            RECT area{};
            GetClientRect(window, &area);
            const RECT image = PreviewImageRect(area, frame->width, frame->height, g_recordView);
            POINT point{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            const auto coordinates = PreviewCoordinates(image, point, true);
            if (coordinates) {
                const PrivacyMask mask{
                    std::min(g_dragPrivacyStartX, coordinates->first),
                    std::min(g_dragPrivacyStartY, coordinates->second),
                    std::max(g_dragPrivacyStartX, coordinates->first),
                    std::max(g_dragPrivacyStartY, coordinates->second)
                };
                if ((mask.right - mask.left) * frame->width >= 4 &&
                    (mask.bottom - mask.top) * frame->height >= 4) {
                    g_privacyMasks.push_back(mask);
                    g_drawingPrivacyMask = g_privacyMasks.size() < kMaxPrivacyMasks;
                    SetStatus(L"Gray mask added. It will cover the full recording.");
                } else {
                    SetStatus(L"Mask is too small. Drag a larger rectangle over the private area.");
                }
            }
        }
        g_dragPrivacyMask.reset();
        ReleaseCapture();
        UpdatePrivacyMaskControls();
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    }
    if (message == WM_CAPTURECHANGED) {
        g_panningRecordPreview = false;
    }
    if (message == WM_CAPTURECHANGED && g_dragPrivacyMask) {
        g_dragPrivacyMask.reset();
        InvalidateRect(window, nullptr, FALSE);
    }
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(window, &paint);
        RECT area{};
        GetClientRect(window, &area);

        std::shared_ptr<const PreviewFrame> frame;
        std::wstring error;
        {
            std::lock_guard<std::mutex> lock(session->mutex);
            frame = session->frame;
            error = session->error;
        }
        const bool fresh = frame &&
            std::chrono::steady_clock::now() - frame->received < std::chrono::seconds(3);
        if (fresh && area.right > 0 && area.bottom > 0) {
            const RECT image = PreviewImageRect(area, frame->width, frame->height,
                                                g_recordView);
            // Clear only the letterbox bars so a black frame is never painted over live video.
            const RECT bars[] = {
                {0, 0, area.right, image.top},
                {0, image.bottom, area.right, area.bottom},
                {0, image.top, image.left, image.bottom},
                {image.right, image.top, area.right, image.bottom}
            };
            for (const auto& bar : bars)
                FillRect(dc, &bar, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            BITMAPINFO bitmap{};
            bitmap.bmiHeader.biSize = sizeof(bitmap.bmiHeader);
            bitmap.bmiHeader.biWidth = frame->width;
            bitmap.bmiHeader.biHeight = -frame->height;
            bitmap.bmiHeader.biPlanes = 1;
            bitmap.bmiHeader.biBitCount = 32;
            bitmap.bmiHeader.biCompression = BI_RGB;
            const uint8_t* pixels = frame->pixels.data();
            std::vector<uint8_t> gray;
            if (g_monochromePreview) {
                gray.resize(frame->pixels.size());
                for (size_t i = 0; i + 3 < gray.size(); i += 4)
                    gray[i] = gray[i + 1] = gray[i + 2] = frame->pixels[i + 1];
                pixels = gray.data();
            }
            SetStretchBltMode(dc, COLORONCOLOR);
            StretchDIBits(dc, image.left, image.top,
                          image.right - image.left, image.bottom - image.top,
                          0, 0, frame->width, frame->height,
                          pixels, &bitmap, DIB_RGB_COLORS, SRCCOPY);
            const HBRUSH maskBrush = CreateSolidBrush(RGB(128, 128, 128));
            if (maskBrush) {
                SetBkMode(dc, TRANSPARENT);
                SetTextColor(dc, RGB(34, 34, 34));
                for (size_t i = 0; i < g_privacyMasks.size(); ++i) {
                    const RECT rectangle = PrivacyMaskRect(g_privacyMasks[i], image);
                    FillRect(dc, &rectangle, maskBrush);
                    RECT number{rectangle.left + 5, rectangle.top + 2, rectangle.right, rectangle.bottom};
                    const std::wstring label = std::to_wstring(i + 1);
                    DrawTextW(dc, label.c_str(), -1, &number, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOCLIP);
                }
                if (g_dragPrivacyMask) {
                    const RECT rectangle = PrivacyMaskRect(*g_dragPrivacyMask, image);
                    const HPEN dash = CreatePen(PS_DASH, 1, RGB(79, 195, 247));
                    const HGDIOBJ oldPen = SelectObject(dc, dash);
                    const HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
                    SetBkMode(dc, TRANSPARENT);
                    Rectangle(dc, rectangle.left, rectangle.top, rectangle.right, rectangle.bottom);
                    SelectObject(dc, oldBrush);
                    SelectObject(dc, oldPen);
                    DeleteObject(dash);
                }
                DeleteObject(maskBrush);
            }
        } else {
            FillRect(dc, &area, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            const wchar_t* text = !error.empty() ? error.c_str() :
                (g_previewName.empty() ? L"Select a video source" : L"Waiting for video...");
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(255, 255, 255));
            DrawTextW(dc, text, -1, &area, DT_CENTER | DT_VCENTER | DT_WORDBREAK);
        }
        EndPaint(window, &paint);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void EnableRecordingControls(bool enabled);

struct alignas(DWORD) DialogTemplate {
    DLGTEMPLATE base{};
    WORD menu = 0;
    WORD windowClass = 0;
    WORD title = 0;

    DialogTemplate() {
        base.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
        base.cx = 280;
        base.cy = 200;
    }
};
static_assert(offsetof(DialogTemplate, menu) == sizeof(DLGTEMPLATE), "Unexpected dialog layout.");

// The folder of the running exe, with a trailing backslash.
std::wstring AppFolder() {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0) return {};
        if (length < path.size()) {
            path.resize(length);
            break;
        }
        path.resize(path.size() * 2);
    }
    const auto slash = path.find_last_of(L"\\/");
    path.resize(slash == std::wstring::npos ? 0 : slash + 1);
    return path;
}

std::wstring UserGuidePath() {
    const std::wstring folder = AppFolder();
    return folder.empty() ? std::wstring{} : folder + L"user-guide\\index.html";
}

void OpenUserGuide() {
    const HWND owner = g_window;
    const std::wstring path = UserGuidePath();
    if (path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(owner, (L"The user guide was not found:\n" + path +
                            L"\n\nKeep the user-guide folder next to the application.").c_str(),
                    kAppName, MB_OK | MB_ICONERROR);
        return;
    }
    const auto result = reinterpret_cast<INT_PTR>(
        ShellExecuteW(owner, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    if (result <= 32) {
        MessageBoxW(owner, (L"Could not open the user guide in a web browser:\n" + path).c_str(),
                    kAppName, MB_OK | MB_ICONERROR);
    }
}

std::string WideToUtf8(const std::wstring& value) {
    if (value.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()),
                                         nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string result(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()),
                        result.data(), size, nullptr, nullptr);
    return result;
}

std::wstring TrimText(std::wstring text) {
    while (!text.empty() && iswspace(text.back())) text.pop_back();
    size_t first = 0;
    while (first < text.size() && iswspace(text[first])) ++first;
    return text.substr(first);
}

std::wstring ControlText(HWND control) {
    const int length = GetWindowTextLengthW(control);
    std::wstring text(static_cast<size_t>(length) + 1, L'\0');
    GetWindowTextW(control, text.data(), length + 1);
    text.resize(static_cast<size_t>(length));
    return text;
}

// Settings travel with the app folder, so a copied edition keeps its NDI setup.
std::wstring AppSettingsPath() {
    const std::wstring folder = AppFolder();
    return folder.empty() ? std::wstring{} : folder + L"settings.ini";
}

// Earlier versions saved settings per user; used once to carry over the device IP.
std::wstring LegacyAppSettingsPath() {
    wchar_t appData[MAX_PATH]{};
    const DWORD length = GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return {};
    return std::wstring(appData) + L"\\" APP_NAME_W L"\\settings.ini";
}

std::wstring EncodeNdiGroups(const std::wstring& groups) {
    constexpr wchar_t hex[] = L"0123456789ABCDEF";
    std::wstring encoded;
    encoded.reserve(groups.size() * 4);
    for (wchar_t character : groups) {
        const unsigned int value = static_cast<unsigned int>(character);
        for (int shift = 12; shift >= 0; shift -= 4)
            encoded.push_back(hex[(value >> shift) & 0xF]);
    }
    return encoded;
}

std::wstring DecodeNdiGroups(const std::wstring& encoded) {
    if (encoded.size() % 4 != 0 || encoded.size() > 4092)
        throw std::runtime_error("The saved NDI receive groups are invalid.");
    std::wstring groups;
    groups.reserve(encoded.size() / 4);
    for (size_t i = 0; i < encoded.size(); i += 4) {
        unsigned int value = 0;
        for (size_t j = 0; j < 4; ++j) {
            const wchar_t digit = encoded[i + j];
            value <<= 4;
            if (digit >= L'0' && digit <= L'9') value |= digit - L'0';
            else if (digit >= L'A' && digit <= L'F') value |= digit - L'A' + 10;
            else throw std::runtime_error("The saved NDI receive groups are invalid.");
        }
        if (value == 0) throw std::runtime_error("The saved NDI receive groups are invalid.");
        groups.push_back(static_cast<wchar_t>(value));
    }
    if (!groups.empty() && !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
            groups.c_str(), static_cast<int>(groups.size()), nullptr, 0, nullptr, nullptr))
        throw std::runtime_error("The saved NDI receive groups are invalid.");
    return groups;
}

void LoadAppSettings(const std::wstring& path, NdiSettings& settings) {
    settings = {};
    if (path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    wchar_t buffer[128]{};
    // A missing key keeps the default IP; a blank one means automatic discovery only.
    constexpr wchar_t kMissing[] = L"\x01";
    GetPrivateProfileStringW(L"NDI", L"DeviceIp", kMissing, buffer, 128, path.c_str());
    if (buffer[0] == L'\0') {
        settings.deviceIp.clear();
    } else if (wcscmp(buffer, kMissing) != 0 && IsNumericIp(buffer)) {
        settings.deviceIp = buffer;
    }
    wchar_t groups[4096]{};
    GetPrivateProfileStringW(L"NDI", L"GroupsUtf16", L"", groups, 4096, path.c_str());
    const std::wstring savedGroups = DecodeNdiGroups(groups);
    if (!savedGroups.empty()) settings.groups = savedGroups;
}

void SaveAppSettings(const std::wstring& path, const NdiSettings& settings) {
    if (path.empty()) throw std::runtime_error("Could not find the user's application data folder.");
    const size_t slash = path.find_last_of(L'\\');
    if (slash != std::wstring::npos && !CreateDirectoryW(path.substr(0, slash).c_str(), nullptr) &&
        GetLastError() != ERROR_ALREADY_EXISTS) {
        throw std::runtime_error("Could not create the settings folder.");
    }
    if (!WritePrivateProfileStringW(L"NDI", L"DeviceIp", settings.deviceIp.c_str(), path.c_str()))
        throw std::runtime_error("Could not save the settings file.");
    const std::wstring encodedGroups = EncodeNdiGroups(settings.groups);
    if (!WritePrivateProfileStringW(L"NDI", L"GroupsUtf16", encodedGroups.c_str(), path.c_str()))
        throw std::runtime_error("Could not save the NDI groups.");
}

NDIlib_find_instance_t CreateNdiFinder(const std::wstring& extraIps, const std::wstring& groups) {
    const std::string ips = WideToUtf8(extraIps);
    const std::string groupNames = WideToUtf8(groups);
    NDIlib_find_create_t settings;
    settings.p_extra_ips = ips.empty() ? nullptr : ips.c_str();
    settings.p_groups = groupNames.empty() ? nullptr : groupNames.c_str();
    return NDIlib_find_create_v2(&settings);
}

bool RestartNdiDiscovery(const std::wstring& deviceIp, const std::wstring& groups) {
    NDIlib_find_instance_t finder = CreateNdiFinder(deviceIp, groups);
    if (!finder) {
        MessageBoxW(g_window, L"Could not update NDI discovery. The previous settings are still active.",
                    kAppName, MB_OK | MB_ICONERROR);
        return false;
    }
    NDIlib_find_destroy(g_finder);
    g_finder = finder;
    StopPreview();
    g_connectionLost = false;
    g_lastVideo = {};
    g_sources.clear();
    SendMessageW(g_sourceControl, CB_RESETCONTENT, 0, 0);
    SyncSourceList();
    SetStatus(L"Searching for NDI sources. Discovery may take a few seconds.");
    return true;
}

void ApplyDiscoveryIp() {
    const std::wstring address = TrimText(ControlText(g_discoveryIpControl));
    if (!address.empty() && !IsNumericIp(address)) {
        MessageBoxW(g_window, L"Enter a numeric IPv4 or IPv6 address, or leave it blank.",
                    kAppName, MB_OK | MB_ICONERROR);
        return;
    }
    if (!RestartNdiDiscovery(address, g_ndiSettings.groups)) return;
    g_ndiSettings.deviceIp = address;
    try {
        SaveAppSettings(AppSettingsPath(), g_ndiSettings);
    } catch (const std::exception& error) {
        const std::string message = error.what();
        MessageBoxW(g_window, (L"The IP is active but could not be saved for next time:\n" +
                               std::wstring(message.begin(), message.end())).c_str(),
                    kAppName, MB_OK | MB_ICONWARNING);
    }
}

void ApplyNdiGroups() {
    std::wstring groups = TrimText(ControlText(g_groupsControl));
    if (!groups.empty() && !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
            groups.c_str(), static_cast<int>(groups.size()), nullptr, 0, nullptr, nullptr)) {
        MessageBoxW(g_window, L"The group names contain invalid Unicode text.", kAppName, MB_OK | MB_ICONERROR);
        return;
    }
    if (groups.empty()) groups = kDefaultNdiGroups;
    SetWindowTextW(g_groupsControl, groups.c_str());
    if (groups == g_ndiSettings.groups) {
        SetStatus(L"These NDI groups are already active.");
        return;
    }
    if (!RestartNdiDiscovery(g_ndiSettings.deviceIp, groups)) return;
    g_ndiSettings.groups = groups;
    try {
        SaveAppSettings(AppSettingsPath(), g_ndiSettings);
    } catch (const std::exception& error) {
        const std::string message = error.what();
        MessageBoxW(g_window, (L"The groups are active but could not be saved for next time:\n" +
                               std::wstring(message.begin(), message.end())).c_str(),
                    kAppName, MB_OK | MB_ICONWARNING);
    }
}

// NDI devices such as converters serve their settings on their own web page.
std::wstring DeviceWebPageUrl(const std::string& sourceAddress) {
    const std::wstring ip = NumericSourceAddress(sourceAddress);
    if (ip.empty()) return {};
    return ip.find(L':') != std::wstring::npos ? L"http://[" + ip + L"]/" : L"http://" + ip + L"/";
}

const NdiSource* SelectedSource() {
    const LRESULT selection = SendMessageW(g_sourceControl, CB_GETCURSEL, 0, 0);
    if (selection == CB_ERR || static_cast<size_t>(selection) >= g_sources.size()) return nullptr;
    return &g_sources[static_cast<size_t>(selection)];
}

void OpenNdiDeviceWebPage() {
    const NdiSource* source = SelectedSource();
    std::string address;
    if (source) {
        address = source->address;
    } else if (!g_ndiSettings.deviceIp.empty()) {
        // The device's web page is reachable even before its NDI source is discovered.
        address = WideToUtf8(g_ndiSettings.deviceIp);
    } else {
        MessageBoxW(g_window, L"Select an NDI source or apply an NDI device IP first.",
                    kAppName, MB_OK | MB_ICONINFORMATION);
        return;
    }
    const std::wstring url = DeviceWebPageUrl(address);
    if (url.empty()) {
        MessageBoxW(g_window, L"The IP address of this NDI source is not known yet. Wait for the preview "
                              L"to start and try again.", kAppName, MB_OK | MB_ICONINFORMATION);
        return;
    }
    const auto result = reinterpret_cast<INT_PTR>(
        ShellExecuteW(g_window, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    if (result <= 32) {
        MessageBoxW(g_window, (L"Could not open the device settings page in a web browser:\n" + url).c_str(),
                    kAppName, MB_OK | MB_ICONERROR);
    }
}

void RefreshSources() {
    if (!g_finder || g_recording) {
        return;
    }

    const LRESULT oldSelection = SendMessageW(g_sourceControl, CB_GETCURSEL, 0, 0);
    std::optional<NdiSource> selected;
    if (oldSelection != CB_ERR && static_cast<size_t>(oldSelection) < g_sources.size()) {
        selected = g_sources[static_cast<size_t>(oldSelection)];
    }

    uint32_t count = 0;
    const NDIlib_source_t* sources = NDIlib_find_get_current_sources(g_finder, &count);
    if (!sources) {
        count = 0;
    }
    std::vector<NdiSource> currentSources;
    currentSources.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        NdiSource source;
        source.ndiName = sources[i].p_ndi_name ? sources[i].p_ndi_name : "";
        source.address = sources[i].p_url_address ? sources[i].p_url_address : "";
        source.name = Utf8ToWide(source.ndiName.c_str());
        currentSources.push_back(std::move(source));
    }

    bool changed = currentSources.size() != g_sources.size();
    if (!changed) {
        for (size_t i = 0; i < currentSources.size(); ++i) {
            if (currentSources[i].ndiName != g_sources[i].ndiName ||
                currentSources[i].address != g_sources[i].address ||
                currentSources[i].name != g_sources[i].name) {
                changed = true;
                break;
            }
        }
    }
    if (!changed) {
        return;
    }
    if (selected && std::chrono::steady_clock::now() - g_lastVideo < std::chrono::seconds(5) &&
        std::none_of(currentSources.begin(), currentSources.end(),
                     [&](const NdiSource& source) { return source.ndiName == selected->ndiName; })) {
        g_connectionLost = true;
    }

    g_sources = std::move(currentSources);
    SendMessageW(g_sourceControl, CB_RESETCONTENT, 0, 0);
    LRESULT restoredSelection = CB_ERR;
    for (size_t i = 0; i < g_sources.size(); ++i) {
        const LRESULT item = SendMessageW(
            g_sourceControl, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(g_sources[i].name.c_str()));
        if (selected && g_sources[i].ndiName == selected->ndiName) {
            restoredSelection = item;
        }
    }
    if (!g_sources.empty()) {
        if (restoredSelection == CB_ERR && !g_ndiSettings.deviceIp.empty()) {
            for (size_t i = 0; i < g_sources.size(); ++i) {
                if (NumericSourceAddress(g_sources[i].address) == g_ndiSettings.deviceIp) {
                    restoredSelection = static_cast<LRESULT>(i);
                    break;
                }
            }
        }
        if (restoredSelection == CB_ERR) restoredSelection = 0;
        SendMessageW(g_sourceControl, CB_SETCURSEL, restoredSelection, 0);
        SetStatus(L"Press Start recording. Video only.");
    } else {
        SetStatus(L"No NDI sources found. Check the network or enter an NDI device IP, then refresh.");
    }
    SyncSourceList();
    UpdatePreviewSource();
}

bool IsAviFormatIndex(LRESULT format) {
    return format == kFormatAvi || format == kFormatLagarith;
}

std::optional<UINT32> ParseBitrate(const std::wstring& text) {
    if (text.empty()) return std::nullopt;
    if (text.size() > 4) {
        throw std::runtime_error("Enter an MP4 bitrate from 1 to 1000 Mbps, or leave it blank for Auto.");
    }
    UINT32 value = 0;
    for (wchar_t character : text) {
        if (character < L'0' || character > L'9' || value > 1000) {
            throw std::runtime_error("Enter an MP4 bitrate from 1 to 1000 Mbps, or leave it blank for Auto.");
        }
        value = value * 10 + static_cast<UINT32>(character - L'0');
    }
    if (value == 0 || value > 1000) {
        throw std::runtime_error("Enter an MP4 bitrate from 1 to 1000 Mbps, or leave it blank for Auto.");
    }
    return value * 1'000'000;
}

struct BitratePreset {
    const wchar_t* label;
    UINT32 mbps;
};

constexpr wchar_t kAutoBitrateLabel[] = L"Auto";
constexpr std::array<BitratePreset, 4> kBitratePresets{{
    {L"Low (4 Mbps)", 4},
    {L"Medium (8 Mbps)", 8},
    {L"High (16 Mbps)", 16},
    {L"Very high (40 Mbps)", 40},
}};
constexpr int kBitratePresetCount = static_cast<int>(kBitratePresets.size()) + 1;

std::optional<UINT32> ReadBitrateSelection(const std::wstring& text) {
    if (text.empty() || text == kAutoBitrateLabel) return std::nullopt;
    for (const auto& preset : kBitratePresets) {
        if (text == preset.label) return preset.mbps * 1'000'000;
    }
    return ParseBitrate(text);
}

void UpdateCompressionControls() {
    const LRESULT format = SendMessageW(g_formatControl, CB_GETCURSEL, 0, 0);
    const bool mp4 = !IsAviFormatIndex(format);
    if (SendMessageW(g_bitrateControl, CB_GETCURSEL, 0, 0) != CB_ERR) g_customBitrate = false;
    for (int index = 0; index <= kBitratePresetCount; ++index) {
        EnableWindow(GetDlgItem(g_window, kSegmentControl + 20 + index), mp4 && !g_recording);
    }
    EnableWindow(g_customBitrateControl, mp4 && g_customBitrate && !g_recording);
    EnableWindow(g_variableBitrateControl, mp4 && !g_recording);
    EnableWindow(g_codecSettingsControl, format == kFormatLagarith && !g_recording);
    InvalidateSegments();
}

FrameRate ParseFrameRate(const std::wstring& text) {
    const char* error = "Enter a recording frame rate from 1 to 85 FPS, with up to 3 decimal places.";
    int numerator = 0;
    int denominator = 1;
    bool decimal = false;
    bool digit = false;
    for (const wchar_t character : text) {
        if (character == L'.' && !decimal && digit) {
            decimal = true;
            digit = false;
        } else {
            if (character < L'0' || character > L'9' || numerator > 85'000 ||
                (decimal && denominator == 1000)) {
                throw std::runtime_error(error);
            }
            numerator = numerator * 10 + static_cast<int>(character - L'0');
            if (decimal) denominator *= 10;
            digit = true;
        }
    }
    if (!digit || numerator < denominator || numerator > 85 * denominator) {
        throw std::runtime_error(error);
    }
    return {numerator, denominator};
}

void UpdateFrameRateControls() {
    const bool custom = SendMessageW(g_frameRateControl, CB_GETCURSEL, 0, 0) == kCustomFrameRate;
    EnableWindow(g_customFrameRateControl, custom && !g_recording);
    InvalidateSegments();
}

std::optional<FrameRate> SelectedFrameRate() {
    switch (SendMessageW(g_frameRateControl, CB_GETCURSEL, 0, 0)) {
    case 0: return std::nullopt;
    case 1: return FrameRate{30, 1};
    case 2: return FrameRate{15, 1};
    case 3: return FrameRate{15, 2};
    case kCustomFrameRate: {
        const int length = GetWindowTextLengthW(g_customFrameRateControl);
        std::wstring text(static_cast<size_t>(length) + 1, L'\0');
        GetWindowTextW(g_customFrameRateControl, text.data(), length + 1);
        text.resize(static_cast<size_t>(length));
        return ParseFrameRate(text);
    }
    default: throw std::runtime_error("Choose a recording frame rate.");
    }
}

void ConfigureLagarith() {
    HIC codec = ICOpen(ICTYPE_VIDEO, kLagarithFourCC, ICMODE_COMPRESS);
    if (!codec) {
        MessageBoxW(g_window, L"Install the 64-bit Lagarith VFW codec to configure it.",
                    L"Lagarith unavailable", MB_OK | MB_ICONERROR);
        return;
    }
    struct CodecHandle {
        HIC value;
        ~CodecHandle() { ICClose(value); }
    } handle{codec};
    try {
        if (!g_lagarithState.empty()) {
            const LRESULT result = ICSetState(
                codec, g_lagarithState.data(), static_cast<DWORD>(g_lagarithState.size()));
            std::vector<uint8_t> restored(g_lagarithState.size());
            if (result < 0 ||
                ICGetState(codec, restored.data(), static_cast<DWORD>(restored.size())) < 0 ||
                restored != g_lagarithState) {
                throw std::runtime_error("Could not restore the Lagarith settings.");
            }
        }
        if (!ICQueryConfigure(codec)) {
            throw std::runtime_error("The Lagarith codec does not provide a settings dialog.");
        }
        const LRESULT result = ICConfigure(codec, g_window);
        if (result != ICERR_OK) {
            if (result == ICERR_ABORT) return;
            throw std::runtime_error("Could not open the Lagarith settings dialog.");
        }
        const LRESULT size = ICGetStateSize(codec);
        if (size <= 0 || size > 1024 * 1024) {
            throw std::runtime_error("Could not read the Lagarith settings size.");
        }
        std::vector<uint8_t> state(static_cast<size_t>(size));
        if (ICGetState(codec, state.data(), static_cast<DWORD>(state.size())) < 0) {
            throw std::runtime_error("Could not read the Lagarith settings.");
        }
        g_lagarithState = std::move(state);
        RefreshLagarithOptions();
    } catch (const std::exception& error) {
        const std::string message = error.what();
        MessageBoxW(g_window, std::wstring(message.begin(), message.end()).c_str(),
                    L"Lagarith settings", MB_OK | MB_ICONERROR);
    }
}

void UpdatePathExtension() {
    const int format = static_cast<int>(SendMessageW(g_formatControl, CB_GETCURSEL, 0, 0));
    const bool mp4 = !IsAviFormatIndex(format);
    const int length = GetWindowTextLengthW(g_pathControl);
    if (length <= 0) {
        return;
    }

    std::wstring path(static_cast<size_t>(length) + 1, L'\0');
    GetWindowTextW(g_pathControl, path.data(), length + 1);
    path.resize(static_cast<size_t>(length));
    const auto dot = path.find_last_of(L'.');
    const auto slash = path.find_last_of(L"\\/");
    if (dot != std::wstring::npos &&
        (slash == std::wstring::npos || dot > slash) &&
        (path.substr(dot) == L".mp4" || path.substr(dot) == L".avi")) {
        path.resize(dot);
    }
    path += mp4 ? L".mp4" : L".avi";
    SetWindowTextW(g_pathControl, path.c_str());
}

bool BrowseForOutputPath() {
    wchar_t path[MAX_PATH]{};
    GetWindowTextW(g_pathControl, path, MAX_PATH);

    const bool mp4 = !IsAviFormatIndex(SendMessageW(g_formatControl, CB_GETCURSEL, 0, 0));
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = g_window;
    dialog.lpstrFilter = L"MP4 video (*.mp4)\0*.mp4\0AVI video (*.avi)\0*.avi\0All files (*.*)\0*.*\0";
    dialog.lpstrFile = path;
    dialog.nMaxFile = MAX_PATH;
    dialog.lpstrDefExt = mp4 ? L"mp4" : L"avi";
    dialog.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&dialog)) {
        const DWORD error = CommDlgExtendedError();
        if (error) {
            const auto message = L"Could not open the output file dialog (Windows error " +
                std::to_wstring(error) + L").";
            MessageBoxW(g_window, message.c_str(), L"Output file", MB_OK | MB_ICONERROR);
        }
        return false;
    }

    const std::wstring expectedExtension = mp4 ? L".mp4" : L".avi";
    const auto dot = std::wstring(path).find_last_of(L'.');
    const auto slash = std::wstring(path).find_last_of(L"\\/");
    if (dot == std::wstring::npos || (slash != std::wstring::npos && dot < slash)) {
        wcscat_s(path, expectedExtension.c_str());
    } else {
        wcscpy_s(path + dot, MAX_PATH - dot, expectedExtension.c_str());
    }
    SetWindowTextW(g_pathControl, path);
    return true;
}

std::wstring GenerateRecordingFileName() {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t name[32]{};
    swprintf_s(name, L"Rec_%02u%02u%02u_%02u%02u", static_cast<unsigned>(now.wDay),
               static_cast<unsigned>(now.wMonth), static_cast<unsigned>(now.wYear % 100),
               static_cast<unsigned>(now.wHour), static_cast<unsigned>(now.wMinute));
    return name;
}

constexpr int kOverwriteOutput = 2301;
constexpr int kNumberedOutput = 2302;
constexpr int kChooseOutput = 2303;

std::optional<DWORD> OutputPathAttributes(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES) return attributes;
    const DWORD error = GetLastError();
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return std::nullopt;
    throw std::runtime_error("Could not check the output path (Windows error " +
                             std::to_string(error) + ").");
}

std::wstring NumberedOutputPath(const std::wstring& path) {
    const auto dot = path.find_last_of(L'.');
    const auto slash = path.find_last_of(L"\\/");
    const bool hasExtension = dot != std::wstring::npos &&
        (slash == std::wstring::npos || dot > slash);
    const std::wstring stem = hasExtension ? path.substr(0, dot) : path;
    const std::wstring extension = hasExtension ? path.substr(dot) : L"";
    for (unsigned int suffix = 1; suffix != 0; ++suffix) {
        const auto candidate = stem + L"_" + std::to_wstring(suffix) + extension;
        if (!OutputPathAttributes(candidate)) return candidate;
    }
    throw std::runtime_error("No unused numbered output filename is available.");
}

INT_PTR CALLBACK ExistingOutputDialogProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INITDIALOG) {
        const auto& path = *reinterpret_cast<const std::wstring*>(lParam);
        SetWindowTextW(dialog, L"Output file already exists");
        const auto control = [&](const wchar_t* type, const wchar_t* text, DWORD style,
                                 int y, int height, int id) {
            return CreateWindowW(type, text, WS_CHILD | WS_VISIBLE | style, 15, y, 470, height,
                dialog, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        };
        if (!control(L"STATIC", L"A recording already exists at this path:", 0, 15, 22, 0) ||
            !control(L"STATIC", path.c_str(), SS_PATHELLIPSIS, 42, 24, 0) ||
            !control(L"BUTTON", L"Overwrite existing file (replace its contents)",
                     WS_TABSTOP | BS_PUSHBUTTON, 82, 34, kOverwriteOutput) ||
            !control(L"BUTTON", L"Use numbered filename (keep existing file)",
                     WS_TABSTOP | BS_PUSHBUTTON, 124, 34, kNumberedOutput) ||
            !control(L"BUTTON", L"Choose another filename...",
                     WS_TABSTOP | BS_PUSHBUTTON, 166, 34, kChooseOutput) ||
            !control(L"BUTTON", L"Cancel",
                     WS_TABSTOP | BS_DEFPUSHBUTTON, 208, 34, IDCANCEL)) {
            EndDialog(dialog, -1);
            return TRUE;
        }
        SetWindowPos(dialog, nullptr, 0, 0, 520, 300, SWP_NOMOVE | SWP_NOZORDER);
        SendMessageW(dialog, DM_SETDEFID, IDCANCEL, 0);
        SetFocus(GetDlgItem(dialog, IDCANCEL));
        return FALSE;
    }
    if (message == WM_CLOSE) {
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    if (message == WM_COMMAND) {
        switch (LOWORD(wParam)) {
        case kOverwriteOutput:
        case kNumberedOutput:
        case kChooseOutput:
        case IDCANCEL:
            EndDialog(dialog, LOWORD(wParam));
            return TRUE;
        }
    }
    return FALSE;
}

INT_PTR ChooseExistingOutputAction(const std::wstring& path) {
    DialogTemplate definition;
    definition.base.style |= DS_CENTER;
    const INT_PTR result = DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &definition.base,
        g_window, ExistingOutputDialogProc, reinterpret_cast<LPARAM>(&path));
    if (result == -1) throw std::runtime_error("Could not open the existing-file options dialog.");
    return result;
}

constexpr ULONGLONG kGigabyte = 1024ULL * 1024 * 1024;
constexpr ULONGLONG kDiskWarnBytes = 20 * kGigabyte;
constexpr ULONGLONG kDiskStopBytes = 15 * kGigabyte;
std::wstring g_recordingPath;

enum class DiskSpaceLevel { Unknown, Ok, Low, Critical };

DiskSpaceLevel ClassifyDiskSpace(std::optional<ULONGLONG> freeBytes) {
    if (!freeBytes) return DiskSpaceLevel::Unknown;
    if (*freeBytes < kDiskStopBytes) return DiskSpaceLevel::Critical;
    if (*freeBytes < kDiskWarnBytes) return DiskSpaceLevel::Low;
    return DiskSpaceLevel::Ok;
}

// Returns the folder part of a path, or "." when the path has no folder part.
std::wstring FolderOfPath(const std::wstring& path) {
    const auto end = path.find_last_of(L"\\/");
    return end == std::wstring::npos ? L"." : path.substr(0, end + 1);
}

std::optional<ULONGLONG> FreeBytesOnVolume(const std::wstring& folder) {
    ULARGE_INTEGER freeBytes{};
    if (!GetDiskFreeSpaceExW(folder.c_str(), &freeBytes, nullptr, nullptr)) return std::nullopt;
    return freeBytes.QuadPart;
}

std::wstring VolumeRoot(const std::wstring& folder) {
    wchar_t root[MAX_PATH]{};
    if (!GetVolumePathNameW(folder.c_str(), root, MAX_PATH)) return {};
    return root;
}

bool IsSystemVolume(const std::wstring& folder) {
    wchar_t systemDirectory[MAX_PATH]{};
    if (!GetSystemDirectoryW(systemDirectory, MAX_PATH)) return false;
    const std::wstring volume = VolumeRoot(folder);
    return !volume.empty() && lstrcmpiW(volume.c_str(), VolumeRoot(systemDirectory).c_str()) == 0;
}

std::wstring CurrentOutputFolder() {
    const int length = GetWindowTextLengthW(g_pathControl);
    std::wstring path(static_cast<size_t>(length) + 1, L'\0');
    GetWindowTextW(g_pathControl, path.data(), length + 1);
    path.resize(static_cast<size_t>(length));
    return FolderOfPath(path);
}

// Estimated write rate from the file's growth, available after 10 seconds of recording.
std::optional<double> RecordingBytesPerSecond() {
    const ULONGLONG start = g_recordStart.load();
    if (!g_recording || g_stopRequested.load() || start == 0) return std::nullopt;
    const ULONGLONG elapsedMs = GetTickCount64() - start;
    if (elapsedMs < 10000) return std::nullopt;
    WIN32_FIND_DATAW data{};
    const HANDLE find = FindFirstFileW(g_recordingPath.c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return std::nullopt;
    FindClose(find);
    const ULONGLONG size = (static_cast<ULONGLONG>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
    return static_cast<double>(size) / (static_cast<double>(elapsedMs) / 1000.0);
}

struct DiskStatus {
    std::wstring root;
    std::optional<ULONGLONG> freeBytes;
    std::optional<ULONGLONG> totalBytes;
    DiskSpaceLevel level = DiskSpaceLevel::Unknown;
    std::optional<double> bytesPerSecond;
};

DiskStatus CurrentDiskStatus() {
    DiskStatus status;
    const std::wstring folder = g_recording ? FolderOfPath(g_recordingPath) : CurrentOutputFolder();
    status.root = VolumeRoot(folder);
    ULARGE_INTEGER freeBytes{}, totalBytes{};
    if (GetDiskFreeSpaceExW(folder.c_str(), &freeBytes, &totalBytes, nullptr)) {
        status.freeBytes = freeBytes.QuadPart;
        status.totalBytes = totalBytes.QuadPart;
    }
    status.level = ClassifyDiskSpace(status.freeBytes);
    status.bytesPerSecond = RecordingBytesPerSecond();
    return status;
}

void StartRecording() {
    if (g_drawingPrivacyMask) {
        g_drawingPrivacyMask = false;
        g_dragPrivacyMask.reset();
        if (GetCapture() == g_previewControl) ReleaseCapture();
        UpdatePrivacyMaskControls();
        InvalidateRect(g_previewControl, nullptr, FALSE);
    }
    const LRESULT selection = SendMessageW(g_sourceControl, CB_GETCURSEL, 0, 0);
    if (selection == CB_ERR || static_cast<size_t>(selection) >= g_sources.size()) {
        MessageBoxW(g_window, L"Choose an available video source first.", kAppName,
                    MB_OK | MB_ICONINFORMATION);
        return;
    }

    const int pathLength = GetWindowTextLengthW(g_pathControl);
    if (pathLength <= 0) {
        MessageBoxW(g_window, L"Choose an output file first.", kAppName,
                    MB_OK | MB_ICONINFORMATION);
        return;
    }
    std::wstring path(static_cast<size_t>(pathLength) + 1, L'\0');
    GetWindowTextW(g_pathControl, path.data(), pathLength + 1);
    path.resize(static_cast<size_t>(pathLength));
    const auto folderEnd = path.find_last_of(L"\\/");
    const std::wstring outputFolder = FolderOfPath(path);
    path = (folderEnd == std::wstring::npos ? std::wstring() : path.substr(0, folderEnd + 1)) +
        GenerateRecordingFileName();
    if (ClassifyDiskSpace(FreeBytesOnVolume(outputFolder)) == DiskSpaceLevel::Critical) {
        MessageBoxW(g_window, L"Not enough free space on the recording drive. Free up space or choose another folder.",
                    L"Not enough disk space", MB_OK | MB_ICONWARNING);
        return;
    }
    if (IsSystemVolume(outputFolder) &&
        MessageBoxW(g_window,
                    L"The recording folder is on the Windows system drive. A long recording can fill it "
                    L"and make Windows unstable. Continue?",
                    L"System drive", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
        return;
    }

    RecordingOptions options;
    options.source = g_sources[static_cast<size_t>(selection)];
    options.privacyMasks = g_privacyMasks;
    try {
        options.frameRate = SelectedFrameRate();
    } catch (const std::exception& error) {
        const std::string message = error.what();
        MessageBoxW(g_window, std::wstring(message.begin(), message.end()).c_str(),
                    L"Invalid frame rate", MB_OK | MB_ICONERROR);
        return;
    }
    options.monochrome = SendMessageW(g_colorControl, CB_GETCURSEL, 0, 0) == kColorMonochrome;
    const LRESULT selectedFormat = SendMessageW(g_formatControl, CB_GETCURSEL, 0, 0);
    options.format = selectedFormat == kFormatAvi ? RecordingFormat::UncompressedAvi :
        (selectedFormat == kFormatHevc ? RecordingFormat::HevcMp4 :
        (selectedFormat == kFormatLagarith ? RecordingFormat::LagarithAvi : RecordingFormat::H264Mp4));
    if (selectedFormat == kFormatLagarith) {
        HIC codec = ICOpen(ICTYPE_VIDEO, kLagarithFourCC, ICMODE_COMPRESS);
        if (!codec) {
            MessageBoxW(g_window, L"Install the 64-bit Lagarith VFW codec before recording.",
                        L"Lagarith unavailable", MB_OK | MB_ICONERROR);
            return;
        }
        ICClose(codec);
        options.codecState = g_lagarithState;
    } else if (!IsAviFormatIndex(selectedFormat)) {
        const int length = GetWindowTextLengthW(g_bitrateControl);
        std::wstring bitrate(static_cast<size_t>(length) + 1, L'\0');
        GetWindowTextW(g_bitrateControl, bitrate.data(), length + 1);
        bitrate.resize(static_cast<size_t>(length));
        try {
                options.bitrate = ReadBitrateSelection(bitrate);
        } catch (const std::exception& error) {
            const std::string message = error.what();
            MessageBoxW(g_window, std::wstring(message.begin(), message.end()).c_str(),
                        L"Invalid bitrate", MB_OK | MB_ICONERROR);
            return;
        }
            options.variableBitrate = SendMessageW(g_variableBitrateControl, BM_GETCHECK, 0, 0) == BST_CHECKED;
    }
    const std::wstring extension = IsAviFormatIndex(selectedFormat) ? L".avi" : L".mp4";
    const auto dot = path.find_last_of(L'.');
    const auto slash = path.find_last_of(L"\\/");
    if (dot == std::wstring::npos || (slash != std::wstring::npos && dot < slash)) {
        path += extension;
    } else {
        path.resize(dot);
        path += extension;
    }
    options.path = std::move(path);
    SetWindowTextW(g_pathControl, options.path.c_str());

    try {
        while (const auto attributes = OutputPathAttributes(options.path)) {
            if (*attributes & FILE_ATTRIBUTE_DIRECTORY) {
                throw std::runtime_error("The output path is a directory.");
            }
            const INT_PTR action = ChooseExistingOutputAction(options.path);
            if (action == IDCANCEL) return;
            if (action == kOverwriteOutput) break;
            if (action == kNumberedOutput) {
                options.path = NumberedOutputPath(options.path);
                break;
            }
            if (action != kChooseOutput) {
                throw std::runtime_error("No valid existing-file action was selected.");
            }
            if (!BrowseForOutputPath()) return;
            const int length = GetWindowTextLengthW(g_pathControl);
            options.path.resize(static_cast<size_t>(length) + 1);
            GetWindowTextW(g_pathControl, options.path.data(), length + 1);
            options.path.resize(static_cast<size_t>(length));
        }
        SetWindowTextW(g_pathControl, options.path.c_str());
    } catch (const std::exception& error) {
        const std::string message = error.what();
        MessageBoxW(g_window, std::wstring(message.begin(), message.end()).c_str(),
                    L"Output file", MB_OK | MB_ICONERROR);
        return;
    }

    if (g_worker.joinable()) {
        g_worker.join();
    }
    g_stopRequested.store(false);
    g_requestedStopTime.store(0);
    g_recordStart.store(0);
    g_recordEnd.store(0);
    UpdateRecordingTimer();
    g_recordingPath = options.path;
    g_recording = true;
    EnableRecordingControls(false);
    SetWindowTextW(g_recordControl, L"Stop recording");
    SetStatus(L"Connecting to NDI source...");
    try {
        g_worker = std::thread(Record, std::move(options));
    } catch (const std::exception& error) {
        g_recording = false;
        UpdateRecordingTimer();
        EnableRecordingControls(true);
        SetWindowTextW(g_recordControl, L"Start recording");
        const std::string message = error.what();
        const std::wstring wide(message.begin(), message.end());
        SetStatus(L"Could not start recording: " + wide);
    }
}

void StopRecording() {
    if (!g_recording) {
        return;
    }
    g_requestedStopTime.store(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
    g_stopRequested.store(true);
    if (g_recordStart.load()) g_recordEnd.store(GetTickCount64());
    SetStatus(L"Finalizing buffered frames...");
    EnableWindow(g_recordControl, FALSE);
    if (g_closing.load() && g_worker.joinable()) {
        g_worker.join();
    }
}

void WriteLagarithDefaults() {
    HKEY key = nullptr;
    LSTATUS status = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Lagarith", 0, nullptr, 0,
                                     KEY_SET_VALUE, nullptr, &key, nullptr);
    if (status != ERROR_SUCCESS) {
        throw std::runtime_error("Could not open the Lagarith settings in the registry.");
    }
    struct KeyHandle {
        HKEY value;
        ~KeyHandle() { RegCloseKey(value); }
    } handle{key};
    const auto setFlag = [&](const wchar_t* name, bool enabled) {
        const DWORD value = enabled ? 1 : 0;
        if (status == ERROR_SUCCESS) {
            status = RegSetValueExW(key, name, 0, REG_DWORD,
                                    reinterpret_cast<const BYTE*>(&value), sizeof(value));
        }
    };
    setFlag(L"NullFrames", kDefaultLagarithNullFrames);
    setFlag(L"SuggestRGB", kDefaultLagarithSuggestRgb);
    setFlag(L"Multithread", kDefaultLagarithMultithread);
    setFlag(L"NoUpsample", kDefaultLagarithNoUpsample);
    if (status == ERROR_SUCCESS) {
        status = RegSetValueExW(key, L"Mode", 0, REG_SZ,
                                reinterpret_cast<const BYTE*>(kDefaultLagarithMode),
                                sizeof(kDefaultLagarithMode));
    }
    if (status != ERROR_SUCCESS) {
        throw std::runtime_error("Could not save the Lagarith settings in the registry.");
    }
}

void RestoreDefaultSettings() {
    if (g_recording) return;
    const std::wstring question = std::wstring(
        L"Restore the default settings?\n\n"
        L"NDI device IP:\t") + kDefaultDeviceIp + L"\n"
        L"NDI groups:\t" + kDefaultNdiGroups + L"\n"
        L"Format:\t\tAVI (compressed Lagarith)\n"
        L"Bitrate:\t\tAuto, variable off\n"
        L"Record FPS:\t15 FPS\n"
        L"Color:\t\tMonochrome 8-bit (green channel)\n"
        L"Lagarith:\t\tMultithreading and Suggest RGB on, mode RGB\n\n"
        L"The save folder and file name are not changed.";
    if (MessageBoxW(g_window, question.c_str(), kAppName, MB_YESNO | MB_ICONQUESTION) != IDYES) {
        return;
    }
    if (!RestartNdiDiscovery(kDefaultDeviceIp, kDefaultNdiGroups)) return;
    SetWindowTextW(g_discoveryIpControl, kDefaultDeviceIp);
    SetWindowTextW(g_groupsControl, kDefaultNdiGroups);
    g_ndiSettings.deviceIp = kDefaultDeviceIp;
    g_ndiSettings.groups = kDefaultNdiGroups;
    try {
        SaveAppSettings(AppSettingsPath(), g_ndiSettings);
    } catch (const std::exception& error) {
        const std::string message = error.what();
        MessageBoxW(g_window, (L"The defaults are active but could not be saved for next time:\n" +
                               std::wstring(message.begin(), message.end())).c_str(),
                    kAppName, MB_OK | MB_ICONWARNING);
    }

    SendMessageW(g_formatControl, CB_SETCURSEL, kDefaultFormat, 0);
    UpdatePathExtension();
    g_customBitrate = false;
    SetWindowTextW(g_customBitrateControl, L"");
    SendMessageW(g_bitrateControl, CB_SETCURSEL, kDefaultBitrate, 0);
    SendMessageW(g_variableBitrateControl, BM_SETCHECK,
                 kDefaultVariableBitrate ? BST_CHECKED : BST_UNCHECKED, 0);
    UpdateCompressionControls();
    SendMessageW(g_frameRateControl, CB_SETCURSEL, kDefaultFrameRate, 0);
    SetWindowTextW(g_customFrameRateControl, kDefaultCustomFrameRate);
    UpdateFrameRateControls();
    SendMessageW(g_colorControl, CB_SETCURSEL, kDefaultColor, 0);
    g_monochromePreview = kDefaultColor == kColorMonochrome;
    InvalidateRect(g_previewControl, nullptr, FALSE);
    g_lagarithState.clear();
    try {
        WriteLagarithDefaults();
    } catch (const std::exception& error) {
        const std::string message = error.what();
        MessageBoxW(g_window, std::wstring(message.begin(), message.end()).c_str(),
                    L"Lagarith settings", MB_OK | MB_ICONWARNING);
    }
    RefreshLagarithOptions();
    InvalidateChrome();
    SetStatus(L"Default settings restored.");
}

// ---------------------------------------------------------------------------
// Main window. An icon rail switches between pages; the header line and badge show
// the state. Buttons and cards are drawn by the application in a dark theme.

enum class Page { Record, Settings };
Page g_page = Page::Record;

// Option button groups. Each group writes the selection into a hidden combo box,
// which stays the single source of truth for the recording settings.
enum SegmentGroup { kSegmentFormat = 1, kSegmentBitrate = 2, kSegmentFrameRate = 3, kSegmentColor = 4 };

constexpr COLORREF kWindowColor = RGB(10, 10, 10);
constexpr COLORREF kRailColor = RGB(46, 46, 46);
constexpr COLORREF kRailSelectedColor = RGB(26, 26, 26);
constexpr COLORREF kHeaderColor = RGB(58, 58, 58);
constexpr COLORREF kCardColor = RGB(28, 28, 28);
constexpr COLORREF kFieldColor = RGB(17, 17, 17);
constexpr COLORREF kFieldBorderColor = RGB(51, 51, 51);
constexpr COLORREF kTextColor = RGB(230, 230, 230);
constexpr COLORREF kMutedColor = RGB(153, 153, 153);
constexpr COLORREF kDimColor = RGB(102, 102, 102);
constexpr COLORREF kGreenColor = RGB(30, 200, 90);
constexpr COLORREF kRedColor = RGB(198, 40, 40);
constexpr COLORREF kCyanColor = RGB(79, 195, 247);
constexpr COLORREF kAmberColor = RGB(255, 179, 0);
constexpr COLORREF kOrangeColor = RGB(230, 81, 0);
constexpr COLORREF kButtonColor = RGB(58, 58, 58);
constexpr COLORREF kSelectedColor = RGB(15, 58, 71);
constexpr COLORREF kSelectedTextColor = RGB(159, 220, 240);
constexpr COLORREF kBarsColor = RGB(20, 20, 20);
constexpr COLORREF kStatusColor = RGB(18, 18, 18);
constexpr COLORREF kMaskColor = RGB(123, 123, 123);

constexpr int kRailWidth = 92;
constexpr int kRailButtonWidth = 80;
constexpr int kRailButtonHeight = 78;
constexpr double kRailIconScale = 1.6;
constexpr int kHeaderHeight = 40;
constexpr int kAccentHeight = 2;
constexpr int kStatusHeight = 30;
constexpr int kBarsHeight = 46;
constexpr int kMargin = 22;
constexpr int kSplitterWidth = 10;
constexpr int kMinSideWidth = 220;
constexpr int kMaxSideWidth = 560;

struct UiFonts {
    HFONT normal = nullptr;
    HFONT note = nullptr;
    HFONT bold = nullptr;
    HFONT caption = nullptr;
    HFONT title = nullptr;
    HFONT timer = nullptr;
    HFONT rail = nullptr;
    HFONT railIcon = nullptr;
    HFONT value = nullptr;
};
UiFonts g_fonts;

HFONT MakeFont(int height, int weight) {
    return CreateFontW(-height, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
}

void CreateUiFonts() {
    if (g_fonts.normal) return;
    g_fonts.normal = MakeFont(14, FW_NORMAL);
    g_fonts.note = MakeFont(12, FW_NORMAL);
    g_fonts.bold = MakeFont(14, FW_SEMIBOLD);
    g_fonts.caption = MakeFont(12, FW_SEMIBOLD);
    g_fonts.title = MakeFont(19, FW_SEMIBOLD);
    g_fonts.timer = MakeFont(52, FW_LIGHT);
    g_fonts.rail = MakeFont(14, FW_SEMIBOLD);
    g_fonts.railIcon = MakeFont(22, FW_SEMIBOLD);
    g_fonts.value = MakeFont(24, FW_LIGHT);
}

HBRUSH SolidBrush(COLORREF color) {
    static std::unordered_map<COLORREF, HBRUSH> brushes;
    HBRUSH& brush = brushes[color];
    if (!brush) brush = CreateSolidBrush(color);
    return brush;
}

void FillColor(HDC dc, const RECT& rect, COLORREF color) {
    FillRect(dc, &rect, SolidBrush(color));
}

void FrameColor(HDC dc, const RECT& rect, COLORREF color, int width = 1) {
    for (int i = 0; i < width; ++i) {
        const RECT inner{rect.left + i, rect.top + i, rect.right - i, rect.bottom - i};
        FrameRect(dc, &inner, SolidBrush(color));
    }
}

void DrawTextIn(HDC dc, const std::wstring& text, RECT rect, HFONT font, COLORREF color, UINT format) {
    const HGDIOBJ oldFont = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &rect, format | DT_NOPREFIX);
    SelectObject(dc, oldFont);
}

int TextWidth(HFONT font, const std::wstring& text) {
    HDC dc = GetDC(nullptr);
    const HGDIOBJ oldFont = SelectObject(dc, font);
    SIZE size{};
    GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
    SelectObject(dc, oldFont);
    ReleaseDC(nullptr, dc);
    return size.cx;
}

void FillEllipse(HDC dc, int left, int top, int right, int bottom, COLORREF color) {
    const HGDIOBJ oldBrush = SelectObject(dc, SolidBrush(color));
    const HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
    Ellipse(dc, left, top, right + 1, bottom + 1);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
}

enum class ButtonKind { Normal, Primary, Ghost, Danger, Rail, Segment, Record, Check, SourcePicker };

struct ButtonStyle {
    ButtonKind kind = ButtonKind::Normal;
    int group = 0;
    int index = 0;
};

struct UiCard {
    RECT rect{};
    std::wstring title;
    std::wstring hint;
};

struct UiLabel {
    RECT rect{};
    std::wstring text;
    HFONT font = nullptr;
    COLORREF color = 0;
    UINT format = 0;
};

// Areas computed by LayoutControls and drawn by PaintMainWindow.
struct UiLayout {
    RECT rail{};
    RECT header{};
    RECT status{};
    RECT bars{};
    std::vector<UiCard> cards;
    std::vector<UiLabel> labels;
    std::vector<std::pair<HWND, RECT>> fields;
    RECT previewFrame{};
    RECT splitter{};
    bool splitterVisible = false;
    RECT fileLabel{};
    RECT summary{};
    RECT zoomLabel{};
    RECT sourceHint{};
    RECT sourceInfo{};
};

struct LagarithOptions {
    bool installed = false;
    bool configured = false;
    bool nullFrames = false;
    bool suggestRgb = false;
    bool multithread = false;
    bool noUpsample = false;
    std::wstring mode;
};

std::unordered_map<HWND, ButtonStyle> g_buttonStyles;
std::unordered_map<HWND, COLORREF> g_backgrounds;
std::vector<HWND> g_pageControls;
std::vector<HWND> g_edits;
std::vector<HWND> g_segmentControls;
// Set once CreateControls has made every control, so LayoutControls can place them.
bool g_controlsReady = false;
std::array<std::vector<HWND>, 5> g_segments;
std::array<HWND, kRailPages + 1> g_railControls{};
WNDPROC g_buttonProcedure = nullptr;
UiLayout g_layout;
int g_sideWidth = 300;
bool g_sideCollapsed = false;
bool g_draggingSplitter = false;
SystemLoad g_systemLoad;
DiskStatus g_diskStatus;
LagarithOptions g_lagarithOptions;

void InvalidateChrome() {
    if (g_window) InvalidateRect(g_window, nullptr, FALSE);
}

void InvalidateZoomLabel() {
    if (g_window) InvalidateRect(g_window, &g_layout.zoomLabel, FALSE);
}

void InvalidateSegments() {
    for (HWND segment : g_segmentControls) InvalidateRect(segment, nullptr, FALSE);
    InvalidateChrome();
}

bool NetworkConnectionLost();

COLORREF AccentColor() {
    if (g_recording) return kRedColor;
    if (g_drawingPrivacyMask) return kCyanColor;
    if (NetworkConnectionLost()) return kOrangeColor;
    return kGreenColor;
}

std::wstring FileNameOf(const std::wstring& path) {
    const auto slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring FormatGigabytes(ULONGLONG bytes) {
    wchar_t text[32]{};
    swprintf_s(text, L"%.0f GB", static_cast<double>(bytes) / static_cast<double>(kGigabyte));
    return text;
}

std::wstring FormatPercent(const std::optional<double>& value) {
    if (!value) return L"N/A";
    wchar_t text[16]{};
    swprintf_s(text, L"%.0f%%", *value);
    return text;
}

std::wstring FormatDuration(double seconds) {
    const auto minutes = static_cast<long long>(std::max(0.0, seconds) / 60.0);
    if (minutes >= 60) {
        return L"~" + std::to_wstring(minutes / 60) + L" h " + std::to_wstring(minutes % 60) + L" m";
    }
    return L"~" + std::to_wstring(minutes) + L" m";
}

std::wstring FormatName() {
    static const wchar_t* const names[] = {
        L"MP4 (H.264)", L"AVI (uncompressed)", L"MP4 (H.265/HEVC)", L"AVI (compressed Lagarith)"};
    const LRESULT index = SendMessageW(g_formatControl, CB_GETCURSEL, 0, 0);
    return index >= 0 && index < 4 ? names[index] : L"-";
}

std::wstring FrameRateName() {
    static const wchar_t* const names[] = {L"Same as source", L"30 FPS", L"15 FPS", L"7.5 FPS"};
    const LRESULT index = SendMessageW(g_frameRateControl, CB_GETCURSEL, 0, 0);
    if (index == kCustomFrameRate) {
        const std::wstring custom = TrimText(ControlText(g_customFrameRateControl));
        return custom.empty() ? L"Custom (not set)" : custom + L" FPS";
    }
    return index >= 0 && index < 4 ? names[index] : L"-";
}

std::wstring ColorName() {
    return SendMessageW(g_colorControl, CB_GETCURSEL, 0, 0) == kColorMonochrome
        ? L"Monochrome 8-bit" : L"Source color";
}

std::wstring MaskCountText() {
    return std::to_wstring(g_privacyMasks.size()) + L" of " + std::to_wstring(kMaxPrivacyMasks);
}

std::shared_ptr<const PreviewFrame> CurrentPreviewFrame() {
    std::lock_guard<std::mutex> lock(g_previewMutex);
    return g_previewFrame;
}

LagarithOptions ReadLagarithOptions() {
    LagarithOptions options;
    if (HIC codec = ICOpen(ICTYPE_VIDEO, kLagarithFourCC, ICMODE_QUERY)) {
        options.installed = true;
        ICClose(codec);
    }
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Lagarith", 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return options;
    }
    options.configured = true;
    // Lagarith stores each option as a one-byte bool inside a DWORD; only the low byte is meaningful.
    const auto flag = [&](const wchar_t* name) {
        DWORD value = 0;
        DWORD size = sizeof(value);
        return RegQueryValueExW(key, name, nullptr, nullptr, reinterpret_cast<BYTE*>(&value), &size) ==
            ERROR_SUCCESS && (value & 0xFF) != 0;
    };
    options.nullFrames = flag(L"NullFrames");
    options.suggestRgb = flag(L"SuggestRGB");
    options.multithread = flag(L"Multithread");
    options.noUpsample = flag(L"NoUpsample");
    wchar_t mode[32]{};
    DWORD size = sizeof(mode) - sizeof(wchar_t);
    DWORD type = 0;
    if (RegQueryValueExW(key, L"Mode", nullptr, &type, reinterpret_cast<BYTE*>(mode), &size) == ERROR_SUCCESS &&
        type == REG_SZ) {
        options.mode = mode;
    }
    RegCloseKey(key);
    return options;
}

void RefreshLagarithOptions() {
    g_lagarithOptions = ReadLagarithOptions();
    InvalidateChrome();
}

// True when at least one non-loopback network adapter is connected.
bool NetworkAdapterUp() {
    ULONG size = 16 * 1024;
    std::vector<uint8_t> buffer(size);
    constexpr ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG result = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr,
                                        reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
    if (result == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(size);
        result = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr,
                                      reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
    }
    if (result != ERROR_SUCCESS) return true;
    for (auto* adapter = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); adapter; adapter = adapter->Next) {
        if (adapter->OperStatus == IfOperStatusUp && adapter->IfType != IF_TYPE_SOFTWARE_LOOPBACK &&
            adapter->IfType != IF_TYPE_TUNNEL && adapter->FirstUnicastAddress) {
            return true;
        }
    }
    return false;
}

void UpdateSystemStatus() {
    if (g_performanceMonitor) g_systemLoad = g_performanceMonitor->Sample();
    g_diskStatus = CurrentDiskStatus();
    g_networkUp = NetworkAdapterUp();
}

// The network is down, or the selected source stopped sending video.
bool NetworkConnectionLost() {
    if (!g_networkUp || g_connectionLost) return true;
    if (!SelectedSource()) return false;
    std::lock_guard<std::mutex> lock(g_previewMutex);
    if (!g_previewError.empty()) return true;
    return g_previewFrame && std::chrono::steady_clock::now() - g_previewFrame->received > std::chrono::seconds(3);
}

// Called every 250 ms: remembers when video last arrived and reports a lost or restored connection.
void UpdateConnectionState() {
    if (const auto frame = CurrentPreviewFrame();
        frame && std::chrono::steady_clock::now() - frame->received < std::chrono::seconds(3)) {
        g_lastVideo = frame->received;
        g_connectionLost = false;
    }
    static bool wasLost = false;
    const bool lost = NetworkConnectionLost();
    if (lost != wasLost) {
        wasLost = lost;
        SetStatus(lost ? L"No network connection to the NDI source. Check the cable and the network."
                       : L"Network connection restored.");
    }
}

bool SegmentSelected(int group, int index) {
    switch (group) {
    case kSegmentFormat: return SendMessageW(g_formatControl, CB_GETCURSEL, 0, 0) == index;
    case kSegmentBitrate:
        return g_customBitrate ? index == kBitratePresetCount
                               : SendMessageW(g_bitrateControl, CB_GETCURSEL, 0, 0) == index;
    case kSegmentFrameRate: return SendMessageW(g_frameRateControl, CB_GETCURSEL, 0, 0) == index;
    case kSegmentColor: return SendMessageW(g_colorControl, CB_GETCURSEL, 0, 0) == index;
    default: return false;
    }
}

void SelectSegment(int group, int index) {
    switch (group) {
    case kSegmentFormat:
        SendMessageW(g_formatControl, CB_SETCURSEL, static_cast<WPARAM>(index), 0);
        UpdatePathExtension();
        UpdateCompressionControls();
        break;
    case kSegmentBitrate:
        if (index == kBitratePresetCount) {
            g_customBitrate = true;
            SendMessageW(g_bitrateControl, CB_SETCURSEL, static_cast<WPARAM>(-1), 0);
            SetWindowTextW(g_bitrateControl, TrimText(ControlText(g_customBitrateControl)).c_str());
            UpdateCompressionControls();
            SetFocus(g_customBitrateControl);
        } else {
            g_customBitrate = false;
            SendMessageW(g_bitrateControl, CB_SETCURSEL, static_cast<WPARAM>(index), 0);
            UpdateCompressionControls();
        }
        break;
    case kSegmentFrameRate:
        SendMessageW(g_frameRateControl, CB_SETCURSEL, static_cast<WPARAM>(index), 0);
        UpdateFrameRateControls();
        if (index == kCustomFrameRate) SetFocus(g_customFrameRateControl);
        break;
    case kSegmentColor:
        SendMessageW(g_colorControl, CB_SETCURSEL, static_cast<WPARAM>(index), 0);
        g_monochromePreview = index == kColorMonochrome;
        InvalidateRect(g_previewControl, nullptr, FALSE);
        InvalidateSegments();
        break;
    default:
        break;
    }
    // The bitrate row, Codec settings and the custom value fields appear only for some choices.
    if (group != kSegmentColor && g_window) {
        LayoutControls(g_window);
        InvalidateChrome();
    }
}

bool PageLocked(Page page) {
    return g_recording && page == Page::Settings;
}

void CancelMaskDrawing() {
    if (!g_drawingPrivacyMask) return;
    g_drawingPrivacyMask = false;
    g_dragPrivacyMask.reset();
    if (GetCapture() == g_previewControl) ReleaseCapture();
    UpdatePrivacyMaskControls();
    InvalidateRect(g_previewControl, nullptr, FALSE);
}

void SetPage(Page page) {
    if (PageLocked(page)) return;
    if (page != Page::Settings) CancelMaskDrawing();
    g_page = page;
    if (page == Page::Settings) RefreshLagarithOptions();
    LayoutControls(g_window);
    for (HWND rail : g_railControls) InvalidateRect(rail, nullptr, FALSE);
    InvalidateChrome();
}

void EnableRecordingControls(bool enabled) {
    for (HWND control : {g_sourceListControl, GetDlgItem(g_window, kRefreshControl), g_discoveryIpControl,
                         GetDlgItem(g_window, kApplyIpControl), g_groupsControl,
                         GetDlgItem(g_window, kApplyGroupsControl), GetDlgItem(g_window, kDefaultGroupsControl),
                         g_pathControl, GetDlgItem(g_window, kBrowseControl),
                         GetDlgItem(g_window, kDefaultSettingsControl)}) {
        EnableWindow(control, enabled);
    }
    for (HWND segment : g_segmentControls) EnableWindow(segment, enabled);
    EnableWindow(g_railControls[static_cast<size_t>(Page::Settings)], enabled);
    if (PageLocked(g_page)) {
        CancelMaskDrawing();
        g_page = Page::Record;
        LayoutControls(g_window);
    }
    UpdateCompressionControls();
    UpdateFrameRateControls();
    UpdatePrivacyMaskControls();
    for (HWND rail : g_railControls) InvalidateRect(rail, nullptr, FALSE);
    InvalidateRect(g_recordControl, nullptr, FALSE);
    InvalidateChrome();
}

void SyncSourceList() {
    if (!g_sourceListControl) return;
    InvalidateRect(g_sourceListControl, nullptr, FALSE);
    InvalidateChrome();
}

// The Source card shows only the selected source; its button opens a menu of all discovered sources.
void ChooseSource() {
    if (g_sources.empty()) {
        SetStatus(L"No NDI sources found yet. Check the NDI device IP and groups, then click Refresh.");
        return;
    }
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    const LRESULT current = SendMessageW(g_sourceControl, CB_GETCURSEL, 0, 0);
    for (size_t i = 0; i < g_sources.size(); ++i) {
        const std::wstring ip = NumericSourceAddress(g_sources[i].address);
        const std::wstring text = g_sources[i].name + (ip.empty() ? L"" : L"\t" + ip);
        AppendMenuW(menu, MF_STRING | (static_cast<LRESULT>(i) == current ? MF_CHECKED : 0),
                    static_cast<UINT_PTR>(i + 1), text.c_str());
    }
    RECT button{};
    GetWindowRect(g_sourceListControl, &button);
    const UINT command = static_cast<UINT>(TrackPopupMenu(menu,
        TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_NONOTIFY,
        button.left, button.bottom, 0, g_window, nullptr));
    DestroyMenu(menu);
    if (command == 0 || command > g_sources.size()) return;
    SendMessageW(g_sourceControl, CB_SETCURSEL, static_cast<WPARAM>(command - 1), 0);
    UpdatePreviewSource();
    SyncSourceList();
}

void OpenOutputFolder() {
    const std::wstring path = TrimText(ControlText(g_pathControl));
    wchar_t folder[MAX_PATH]{};
    if (!GetFullPathNameW(FolderOfPath(path).c_str(), MAX_PATH, folder, nullptr)) {
        MessageBoxW(g_window, L"The output folder is not valid.", kAppName, MB_OK | MB_ICONERROR);
        return;
    }
    const DWORD attributes = GetFileAttributesW(folder);
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        MessageBoxW(g_window, (std::wstring(L"The folder does not exist yet:\n") + folder).c_str(),
                    kAppName, MB_OK | MB_ICONINFORMATION);
        return;
    }
    // Select the last recording when it is in this folder, otherwise just open the folder.
    std::wstring folderText = folder;
    if (!folderText.empty() && folderText.back() != L'\\') folderText += L'\\';
    std::wstring arguments = L"\"" + folderText + L"\"";
    wchar_t recording[MAX_PATH]{};
    if (!g_recordingPath.empty() && GetFullPathNameW(g_recordingPath.c_str(), MAX_PATH, recording, nullptr) &&
        GetFileAttributesW(recording) != INVALID_FILE_ATTRIBUTES &&
        lstrcmpiW(FolderOfPath(recording).c_str(), folderText.c_str()) == 0) {
        arguments = L"/select,\"" + std::wstring(recording) + L"\"";
    }
    const auto result = reinterpret_cast<INT_PTR>(
        ShellExecuteW(g_window, L"open", L"explorer.exe", arguments.c_str(), nullptr, SW_SHOWNORMAL));
    if (result <= 32) {
        MessageBoxW(g_window, L"Could not open the folder in Windows Explorer.", kAppName, MB_OK | MB_ICONERROR);
    }
}

void EnableDarkTitleBar(HWND window) {
    const BOOL dark = TRUE;
    // DWMWA_USE_IMMERSIVE_DARK_MODE is 20 on Windows 10 20H1 and later, and 19 on earlier builds.
    if (FAILED(DwmSetWindowAttribute(window, 20, &dark, sizeof(dark)))) {
        DwmSetWindowAttribute(window, 19, &dark, sizeof(dark));
    }
}

LRESULT CALLBACK CheckProcedure(HWND button, UINT message, WPARAM wParam, LPARAM lParam) {
    // Owner-drawn buttons have no check state of their own, so keep it here.
    if (message == BM_GETCHECK) return GetWindowLongPtrW(button, GWLP_USERDATA) ? BST_CHECKED : BST_UNCHECKED;
    if (message == BM_SETCHECK) {
        SetWindowLongPtrW(button, GWLP_USERDATA, wParam == BST_CHECKED ? 1 : 0);
        InvalidateRect(button, nullptr, FALSE);
        return 0;
    }
    return CallWindowProcW(g_buttonProcedure, button, message, wParam, lParam);
}

HMENU ControlId(int id) {
    return reinterpret_cast<HMENU>(static_cast<INT_PTR>(id));
}

HWND CreateUiButton(HWND window, const wchar_t* text, int id, ButtonKind kind, COLORREF background,
                    bool pageControl = true, int group = 0, int index = 0) {
    const HWND button = CreateWindowW(L"BUTTON", text,
        WS_CHILD | WS_TABSTOP | BS_OWNERDRAW | (pageControl ? 0 : WS_VISIBLE),
        0, 0, 0, 0, window, ControlId(id), GetModuleHandleW(nullptr), nullptr);
    g_buttonStyles[button] = ButtonStyle{kind, group, index};
    g_backgrounds[button] = background;
    if (pageControl) g_pageControls.push_back(button);
    return button;
}

HWND CreateUiEdit(HWND window, const wchar_t* text, int id, int limit) {
    const HWND edit = CreateWindowW(L"EDIT", text, WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
        0, 0, 0, 0, window, ControlId(id), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(g_fonts.normal), FALSE);
    if (limit > 0) SendMessageW(edit, EM_SETLIMITTEXT, static_cast<WPARAM>(limit), 0);
    g_edits.push_back(edit);
    g_pageControls.push_back(edit);
    return edit;
}

HWND CreateUiStatic(HWND window, const wchar_t* text, int id, HFONT font, COLORREF background,
                    DWORD style, bool pageControl = true) {
    const HWND label = CreateWindowW(L"STATIC", text,
        WS_CHILD | SS_NOPREFIX | style | (pageControl ? 0 : WS_VISIBLE),
        0, 0, 0, 0, window, ControlId(id), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(label, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
    g_backgrounds[label] = background;
    if (pageControl) g_pageControls.push_back(label);
    return label;
}

HWND CreateStateCombo(HWND window, int id, DWORD style, std::initializer_list<const wchar_t*> items, int selection) {
    const HWND combo = CreateWindowW(WC_COMBOBOXW, L"", WS_CHILD | WS_VSCROLL | style,
        0, 0, 10, 200, window, ControlId(id), GetModuleHandleW(nullptr), nullptr);
    for (const wchar_t* item : items) SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item));
    SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(selection), 0);
    return combo;
}

void CreateSegments(HWND window, int group, std::initializer_list<std::pair<const wchar_t*, int>> items) {
    for (const auto& item : items) {
        const HWND segment = CreateUiButton(window, item.first, kSegmentControl + group * 10 + item.second,
                                            ButtonKind::Segment, kCardColor, true, group, item.second);
        g_segments[static_cast<size_t>(group)].push_back(segment);
        g_segmentControls.push_back(segment);
    }
}

void CreateControls(HWND window) {
    CreateUiFonts();
    g_buttonStyles.clear();
    g_backgrounds.clear();
    g_pageControls.clear();
    g_edits.clear();
    g_segmentControls.clear();
    for (auto& group : g_segments) group.clear();

    // Hidden selections: the option buttons and the source list read and write these.
    g_sourceControl = CreateStateCombo(window, kSourceControl, CBS_DROPDOWNLIST, {}, -1);
    g_formatControl = CreateStateCombo(window, kFormatControl, CBS_DROPDOWNLIST,
        {L"MP4 (H.264)", L"AVI (uncompressed)", L"MP4 (H.265/HEVC)", L"AVI (compressed Lagarith)"}, kDefaultFormat);
    g_bitrateControl = CreateStateCombo(window, kBitrateControl, CBS_DROPDOWN | CBS_AUTOHSCROLL,
        {kAutoBitrateLabel, kBitratePresets[0].label, kBitratePresets[1].label, kBitratePresets[2].label,
         kBitratePresets[3].label}, kDefaultBitrate);
    g_frameRateControl = CreateStateCombo(window, kFrameRateControl, CBS_DROPDOWNLIST,
        {L"Same as source", L"30 FPS", L"15 FPS", L"7.5 FPS", L"Custom FPS"}, kDefaultFrameRate);
    g_colorControl = CreateStateCombo(window, kColorControl, CBS_DROPDOWNLIST,
        {L"Source color", L"Monochrome 8-bit (green channel)"}, kDefaultColor);

    const wchar_t* const railLabels[] = {L"Record", L"Settings"};
    for (int i = 0; i < kRailPages; ++i) {
        g_railControls[static_cast<size_t>(i)] = CreateUiButton(
            window, railLabels[i], kRailControl + i, ButtonKind::Rail, kRailColor, false, 0, i);
    }
    g_railControls[kRailPages] = CreateUiButton(
        window, L"Help", kHelpControl, ButtonKind::Rail, kRailColor, false, 0, kRailPages);
    g_statusControl = CreateUiStatic(window, L"Searching for NDI sources...", kStatusControl, g_fonts.normal,
                                     kStatusColor, SS_LEFT | SS_ENDELLIPSIS, false);

    // Record page
    g_previewControl = CreateWindowExW(0, kPreviewClass, L"", WS_CHILD, 0, 0, 0, 0, window, nullptr,
                                       GetModuleHandleW(nullptr), nullptr);
    g_pageControls.push_back(g_previewControl);
    g_timerControl = CreateUiStatic(window, L"00:00:00", kTimerControl, g_fonts.timer, kWindowColor, SS_CENTER);
    g_recordControl = CreateUiButton(window, L"Start recording", kRecordControl, ButtonKind::Record, kWindowColor);

    // Source page
    g_discoveryIpControl = CreateUiEdit(window, g_ndiSettings.deviceIp.c_str(), kDiscoveryIpControl, 45);
    CreateUiButton(window, L"Apply IP", kApplyIpControl, ButtonKind::Normal, kCardColor);
    g_groupsControl = CreateUiEdit(window, g_ndiSettings.groups.c_str(), kGroupsControl, 1023);
    CreateUiButton(window, L"Apply", kApplyGroupsControl, ButtonKind::Normal, kCardColor);
    CreateUiButton(window, L"Use default groups", kDefaultGroupsControl, ButtonKind::Ghost, kCardColor);
    g_sourceListControl = CreateUiButton(window, L"", kSourceListControl, ButtonKind::SourcePicker, kCardColor);
    CreateUiButton(window, L"Refresh", kRefreshControl, ButtonKind::Normal, kCardColor);
    CreateUiButton(window, L"Device web page", kDevicePageControl, ButtonKind::Normal, kCardColor);
    g_streamInfoControl = CreateUiStatic(window, L"Video: unavailable", kStreamInfoControl, g_fonts.normal,
                                         kCardColor, SS_LEFT | SS_ENDELLIPSIS);
    g_addressInfoControl = CreateUiStatic(window, L"Source IP: unavailable", kAddressInfoControl, g_fonts.normal,
                                          kCardColor, SS_LEFT | SS_ENDELLIPSIS);

    // Output page
    g_pathControl = CreateUiEdit(window, (GenerateRecordingFileName() + L".avi").c_str(), kPathControl, 0);
    CreateUiButton(window, L"Browse...", kBrowseControl, ButtonKind::Normal, kCardColor);
    CreateUiButton(window, L"Open folder", kOpenFolderControl, ButtonKind::Normal, kCardColor);
    CreateSegments(window, kSegmentFormat, {{L"AVI (compressed Lagarith)", kFormatLagarith},
                                            {L"AVI (uncompressed)", kFormatAvi},
                                            {L"H.264", 0}, {L"HEVC", kFormatHevc}});
    CreateSegments(window, kSegmentBitrate, {{L"Auto", 0}, {L"4", 1}, {L"8", 2}, {L"16", 3}, {L"40", 4},
                                             {L"Custom", kBitratePresetCount}});
    g_customBitrateControl = CreateUiEdit(window, L"", kCustomBitrateControl, 4);
    g_variableBitrateControl = CreateUiButton(window, L"Variable", kVariableBitrateControl,
                                              ButtonKind::Check, kCardColor);
    g_buttonProcedure = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(
        g_variableBitrateControl, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(CheckProcedure)));
    SendMessageW(g_variableBitrateControl, BM_SETCHECK, kDefaultVariableBitrate ? BST_CHECKED : BST_UNCHECKED, 0);
    g_codecSettingsControl = CreateUiButton(window, L"Codec settings...", kCodecSettingsControl,
                                            ButtonKind::Normal, kCardColor);
    CreateSegments(window, kSegmentFrameRate, {{L"Source", 0}, {L"30", 1}, {L"15", 2}, {L"7.5", 3},
                                               {L"Custom", kCustomFrameRate}});
    g_customFrameRateControl = CreateUiEdit(window, kDefaultCustomFrameRate, kCustomFrameRateControl, 16);
    CreateSegments(window, kSegmentColor, {{L"Source", 0}, {L"Monochrome", kColorMonochrome}});
    CreateUiButton(window, L"Default settings", kDefaultSettingsControl, ButtonKind::Ghost, kWindowColor);

    // Preview tools on the Settings page
    g_privacyMaskControl = CreateUiButton(window, L"Draw mask", kPrivacyMaskControl, ButtonKind::Normal, kCardColor);
    g_clearPrivacyMasksControl = CreateUiButton(window, L"Clear masks", kClearPrivacyMasksControl,
                                                ButtonKind::Danger, kCardColor);
    CreateUiButton(window, L"\u2212", kZoomOutPreviewControl, ButtonKind::Normal, kCardColor);
    CreateUiButton(window, L"+", kZoomInPreviewControl, ButtonKind::Normal, kCardColor);
    CreateUiButton(window, L"Fit", kZoomFitPreviewControl, ButtonKind::Normal, kCardColor);

    g_controlsReady = true;
    UpdatePathExtension();
    UpdateCompressionControls();
    UpdateFrameRateControls();
    RefreshLagarithOptions();
    UpdatePrivacyMaskControls();
}

int SideWidth(int available) {
    if (g_sideCollapsed) return 0;
    const int maximum = std::max(kMinSideWidth, std::min(kMaxSideWidth, available - 360));
    return std::clamp(g_sideWidth, kMinSideWidth, maximum);
}

void LayoutControls(HWND window) {
    if (!window || !g_controlsReady) return;
    RECT client{};
    GetClientRect(window, &client);
    UiLayout layout;
    layout.rail = {0, 0, kRailWidth, client.bottom};
    layout.header = {kRailWidth, 0, client.right, kHeaderHeight};
    layout.bars = {kRailWidth, client.bottom - kBarsHeight, client.right, client.bottom};
    layout.status = {kRailWidth, layout.bars.top - kStatusHeight, client.right, layout.bars.top};
    const int left = kRailWidth + kMargin;
    const int right = std::max(static_cast<int>(client.right) - kMargin, left + 400);
    const int top = kHeaderHeight + kAccentHeight + 34;
    const int cardsTop = 112;
    const int bottom = std::max(static_cast<int>(layout.status.top) - 12, cardsTop + 200);

    std::vector<HWND> visible;
    const auto place = [&](HWND control, RECT rect) {
        MoveWindow(control, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, TRUE);
        visible.push_back(control);
    };
    const auto button = [&](int id, RECT rect) { place(GetDlgItem(window, id), rect); };
    const auto field = [&](HWND edit, RECT box) {
        layout.fields.push_back({edit, box});
        const int height = 18;
        const int y = box.top + (box.bottom - box.top - height) / 2;
        place(edit, {box.left + 9, y, box.right - 9, y + height});
    };
    const auto label = [&](const std::wstring& text, RECT rect, HFONT font, COLORREF color,
                           UINT format = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS) {
        layout.labels.push_back({rect, text, font, color, format});
    };
    const auto card = [&](RECT rect, const std::wstring& title, const std::wstring& hint = L"") {
        layout.cards.push_back({rect, title, hint});
        return rect;
    };
    const auto pageTitle = [&](const std::wstring& title, const std::wstring& subtitle) {
        const int width = TextWidth(g_fonts.title, title);
        label(title, {left, 76, left + width + 4, 104}, g_fonts.title, RGB(255, 255, 255));
        label(subtitle, {left + width + 16, 78, right, 104}, g_fonts.note, kMutedColor);
    };
    const auto segments = [&](int group, RECT rect) {
        const auto& items = g_segments[static_cast<size_t>(group)];
        const int count = static_cast<int>(items.size());
        for (int i = 0; i < count; ++i) {
            const int x0 = rect.left + (rect.right - rect.left) * i / count;
            const int x1 = rect.left + (rect.right - rect.left) * (i + 1) / count;
            place(items[static_cast<size_t>(i)], {x0, rect.top, x1 + (i + 1 < count ? 1 : 0), rect.bottom});
        }
    };

    for (int i = 0; i < kRailPages; ++i) {
        MoveWindow(g_railControls[static_cast<size_t>(i)], (kRailWidth - kRailButtonWidth) / 2,
                   8 + i * (kRailButtonHeight + 6), kRailButtonWidth, kRailButtonHeight, TRUE);
    }
    MoveWindow(g_railControls[kRailPages], (kRailWidth - kRailButtonWidth) / 2,
               client.bottom - kRailButtonHeight - 8, kRailButtonWidth, kRailButtonHeight, TRUE);
    MoveWindow(g_statusControl, layout.status.left + kMargin + 26, layout.status.top + 7,
               layout.status.right - layout.status.left - 2 * kMargin - 26, kStatusHeight - 12, TRUE);

    switch (g_page) {
    case Page::Record: {
        const int side = SideWidth(right - left);
        const int sideGap = side ? 8 : 0;
        layout.splitterVisible = true;
        layout.splitter = {right - side - sideGap - kSplitterWidth, top, right - side - sideGap, bottom};
        layout.previewFrame = {left, top, layout.splitter.left - 6, bottom};
        place(g_previewControl, {layout.previewFrame.left + 2, layout.previewFrame.top + 2,
                                 layout.previewFrame.right - 2, layout.previewFrame.bottom - 2});
        if (side) {
            const RECT sideRect{right - side, top, right, bottom};
            place(g_timerControl, {sideRect.left, top + 4, sideRect.right, top + 70});
            layout.fileLabel = {sideRect.left, top + 72, sideRect.right, top + 92};
            const int center = (sideRect.left + sideRect.right) / 2;
            place(g_recordControl, {center - 85, top + 108, center + 85, top + 254});
            layout.summary = card({sideRect.left, top + 270, sideRect.right, top + 270 + 6 * 22 + 24}, L"");
        }
        break;
    }
    case Page::Settings: {
        // Settings uses tighter margins than the Record page, so the preview gets the space.
        const int gap = 10;
        const int sLeft = kRailWidth + gap;
        const int sRight = std::max(static_cast<int>(client.right) - gap, sLeft + 700);
        const int sTop = kHeaderHeight + kAccentHeight + 30;
        const int sBottom = std::max(static_cast<int>(layout.status.top) - gap, sTop + 500);
        const int leftWidth = 330;
        const int l0 = sLeft;
        const int l1 = sLeft + leftWidth;

        // Left column: device, source, output file.
        const RECT device = card({l0, sTop, l1, sTop + 186}, L"NDI device");
        label(L"NDI device IP", {device.left + 16, device.top + 30, device.right - 16, device.top + 48},
              g_fonts.note, kMutedColor);
        const RECT ipBox{device.left + 16, device.top + 50, device.right - 16 - 84, device.top + 80};
        field(g_discoveryIpControl, ipBox);
        button(kApplyIpControl, {ipBox.right + 8, ipBox.top, device.right - 16, ipBox.bottom});
        label(L"NDI groups", {device.left + 16, device.top + 86, device.right - 16, device.top + 104},
              g_fonts.note, kMutedColor);
        const RECT groupsBox{device.left + 16, device.top + 106, device.right - 16 - 84, device.top + 136};
        field(g_groupsControl, groupsBox);
        button(kApplyGroupsControl, {groupsBox.right + 8, groupsBox.top, device.right - 16, groupsBox.bottom});
        button(kDefaultGroupsControl, {device.left + 16, device.top + 146, device.left + 150, device.top + 174});
        label(L"Blank IP = automatic discovery only", {device.left + 160, device.top + 143, device.right - 12,
              device.bottom - 4}, g_fonts.note, kMutedColor, DT_LEFT | DT_WORDBREAK);

        button(kDefaultSettingsControl, {l0, sBottom - 34, l1, sBottom});
        const RECT save = card({l0, sBottom - 34 - gap - 122, l1, sBottom - 34 - gap}, L"Save to");
        const RECT pathBox{save.left + 16, save.top + 34, save.right - 16 - 92, save.top + 66};
        field(g_pathControl, pathBox);
        button(kBrowseControl, {pathBox.right + 8, pathBox.top, save.right - 16, pathBox.bottom});
        button(kOpenFolderControl, {save.left + 16, save.top + 76, save.left + 136, save.top + 106});
        label(L"Shows the folder in Windows Explorer", {save.left + 146, save.top + 76, save.right - 16,
              save.top + 106}, g_fonts.note, kMutedColor, DT_LEFT | DT_WORDBREAK);

        const RECT source = card({l0, device.bottom + gap, l1, save.top - gap}, L"Source");
        layout.sourceHint = {source.left + 16, source.top + 10, source.right - 16, source.top + 30};
        place(g_sourceListControl, {source.left + 16, source.top + 34, source.right - 16, source.top + 68});
        layout.sourceInfo = {source.left + 16, source.top + 76, source.right - 16, source.bottom - 50};
        button(kRefreshControl, {source.left + 16, source.bottom - 44, source.left + 100, source.bottom - 14});
        button(kDevicePageControl, {source.left + 108, source.bottom - 44, source.right - 16, source.bottom - 14});

        // Right column: compact recording options at the bottom, preview above them.
        const int r0 = l1 + gap;
        const int r1 = sRight;
        const int format = static_cast<int>(SendMessageW(g_formatControl, CB_GETCURSEL, 0, 0));
        const bool mp4 = !IsAviFormatIndex(format);
        const bool customFps = SendMessageW(g_frameRateControl, CB_GETCURSEL, 0, 0) == kCustomFrameRate;
        const int rows = mp4 ? 3 : 2;
        const int rowHeight = 28;
        const int formatRowHeight = 36;
        const int rowGap = 8;
        const int optionsHeight = 24 + formatRowHeight + (rows - 1) * (rowHeight + rowGap);
        const RECT options = card({r0, sBottom - optionsHeight, r1, sBottom}, L"");
        const int keyLeft = options.left + 16;
        const int valueLeft = options.left + 112;
        const int extraWidth = 120;
        const int extraLeft = options.right - 16 - extraWidth;
        int y = options.top + 12;
        const auto key = [&](const wchar_t* text, int x, int width) {
            label(text, {x, y, x + width, y + rowHeight}, g_fonts.caption, RGB(138, 138, 138));
        };
        key(L"FORMAT", keyLeft, 92);
        segments(kSegmentFormat, {valueLeft, y, extraLeft - 10, y + formatRowHeight});
        if (format == kFormatLagarith) place(g_codecSettingsControl, {extraLeft, y, options.right - 16, y + formatRowHeight});
        y += formatRowHeight + rowGap;
        if (mp4) {
            key(L"BITRATE", keyLeft, 92);
            int segmentsRight = extraLeft - 10;
            if (g_customBitrate) {
                field(g_customBitrateControl, {segmentsRight - 74, y, segmentsRight, y + rowHeight});
                segmentsRight -= 82;
            }
            segments(kSegmentBitrate, {valueLeft, y, segmentsRight, y + rowHeight});
            place(g_variableBitrateControl, {extraLeft + 8, y, options.right - 16, y + rowHeight});
            y += rowHeight + rowGap;
        }
        key(L"RECORD FPS", keyLeft, 92);
        const int colorRight = options.right - 16;
        const int colorLeft = colorRight - 240;
        key(L"COLOR", colorLeft - 62, 56);
        int fpsRight = colorLeft - 72;
        if (customFps) {
            field(g_customFrameRateControl, {fpsRight - 64, y, fpsRight, y + rowHeight});
            fpsRight -= 72;
        }
        segments(kSegmentFrameRate, {valueLeft, y, fpsRight, y + rowHeight});
        segments(kSegmentColor, {colorLeft, y, colorRight, y + rowHeight});

        const RECT preview = card({r0, sTop, r1, options.top - gap}, L"Preview");
        layout.previewFrame = {preview.left + 14, preview.top + 32, preview.right - 14, preview.bottom - 54};
        place(g_previewControl, {layout.previewFrame.left + 1, layout.previewFrame.top + 1,
                                 layout.previewFrame.right - 1, layout.previewFrame.bottom - 1});
        const int toolsTop = preview.bottom - 44;
        place(g_privacyMaskControl, {preview.left + 14, toolsTop, preview.left + 164, toolsTop + 32});
        place(g_clearPrivacyMasksControl, {preview.left + 172, toolsTop, preview.left + 292, toolsTop + 32});
        const int zoomRight = preview.right - 14;
        button(kZoomFitPreviewControl, {zoomRight - 54, toolsTop, zoomRight, toolsTop + 32});
        button(kZoomInPreviewControl, {zoomRight - 100, toolsTop, zoomRight - 62, toolsTop + 32});
        layout.zoomLabel = {zoomRight - 162, toolsTop, zoomRight - 104, toolsTop + 32};
        button(kZoomOutPreviewControl, {zoomRight - 204, toolsTop, zoomRight - 166, toolsTop + 32});
        label(L"Wheel zooms \u00B7 right-drag pans \u00B7 Esc cancels drawing",
              {preview.left + 306, toolsTop, zoomRight - 214, toolsTop + 32}, g_fonts.note, kMutedColor);
        break;
    }
    }

    for (HWND control : g_pageControls) {
        const bool show = std::find(visible.begin(), visible.end(), control) != visible.end();
        const bool shown = (GetWindowLongPtrW(control, GWL_STYLE) & WS_VISIBLE) != 0;
        if (shown != show) ShowWindow(control, show ? SW_SHOWNA : SW_HIDE);
    }
    g_layout = std::move(layout);
}

void EnsureGdiplus() {
    static ULONG_PTR token = 0;
    if (!token) {
        Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&token, &input, nullptr);
    }
}

// Rail icons are drawn with GDI+ anti-aliasing on a 20 px design grid scaled by kRailIconScale.
void DrawRailIcon(HDC dc, int icon, int x, int y, COLORREF color) {
    EnsureGdiplus();
    Gdiplus::Graphics graphics(dc);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    const auto argb = [](COLORREF value) {
        return Gdiplus::Color(255, GetRValue(value), GetGValue(value), GetBValue(value));
    };
    const auto s = [](double value) { return static_cast<Gdiplus::REAL>(value * kRailIconScale); };
    const Gdiplus::REAL cx = static_cast<Gdiplus::REAL>(x);
    const Gdiplus::REAL cy = static_cast<Gdiplus::REAL>(y);
    Gdiplus::Pen pen(argb(color), s(1.7));
    Gdiplus::SolidBrush brush(argb(color));
    const auto circle = [&](double radius) { graphics.DrawEllipse(&pen, cx - s(radius), cy - s(radius), s(2 * radius), s(2 * radius)); };
    switch (icon) {
    case 0: {
        circle(9.5);
        Gdiplus::SolidBrush red(argb(kRedColor));
        graphics.FillEllipse(&red, cx - s(4.5), cy - s(4.5), s(9), s(9));
        break;
    }
    case 1: {
        // Settings: a gear with eight rounded teeth around a ring.
        Gdiplus::Pen tooth(argb(color), s(3.2));
        tooth.SetStartCap(Gdiplus::LineCapRound);
        tooth.SetEndCap(Gdiplus::LineCapRound);
        for (int i = 0; i < 8; ++i) {
            const double angle = i * 3.14159265358979 / 4.0;
            graphics.DrawLine(&tooth, cx + s(std::cos(angle) * 7.0), cy + s(std::sin(angle) * 7.0),
                              cx + s(std::cos(angle) * 9.6), cy + s(std::sin(angle) * 9.6));
        }
        circle(6.6);
        circle(2.8);
        break;
    }
    default: {
        circle(9.5);
        Gdiplus::FontFamily family(L"Segoe UI");
        Gdiplus::Font font(&family, s(12), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::StringFormat format;
        format.SetAlignment(Gdiplus::StringAlignmentCenter);
        format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        const Gdiplus::RectF box(cx - s(10), cy - s(10), s(20), s(20.5));
        graphics.DrawString(L"?", -1, &font, box, &format, &brush);
        break;
    }
    }
}

void DrawUiButton(const DRAWITEMSTRUCT& item) {
    const HWND control = item.hwndItem;
    const auto style = g_buttonStyles.find(control);
    const ButtonStyle button = style == g_buttonStyles.end() ? ButtonStyle{} : style->second;
    const auto background = g_backgrounds.find(control);
    const COLORREF parent = background == g_backgrounds.end() ? kWindowColor : background->second;
    HDC dc = item.hDC;
    const RECT rect = item.rcItem;
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const std::wstring text = ControlText(control);
    const UINT centered = DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;

    switch (button.kind) {
    case ButtonKind::Rail: {
        const bool selected = button.index < kRailPages && static_cast<int>(g_page) == button.index;
        FillColor(dc, rect, selected ? kRailSelectedColor : kRailColor);
        if (selected) {
            const RECT bar{rect.left, rect.top, rect.left + 3, rect.bottom};
            FillColor(dc, bar, AccentColor());
        }
        const COLORREF color = disabled ? RGB(85, 85, 85) : (selected ? RGB(255, 255, 255) : RGB(170, 170, 170));
        DrawRailIcon(dc, button.index, (rect.left + rect.right) / 2, rect.top + 28, color);
        const RECT caption{rect.left, rect.top + 52, rect.right, rect.bottom - 2};
        DrawTextIn(dc, text, caption, g_fonts.rail, color, DT_CENTER | DT_TOP | DT_SINGLELINE);
        if (button.index == 0 && g_recording) FillEllipse(dc, rect.right - 20, rect.top + 7, rect.right - 9, rect.top + 18, kRedColor);
        return;
    }
    case ButtonKind::SourcePicker: {
        const NdiSource* source = SelectedSource();
        FillColor(dc, rect, disabled ? RGB(23, 23, 23) : (source ? kSelectedColor : kFieldColor));
        if (!source) FrameColor(dc, rect, kFieldBorderColor);
        const int y = (rect.top + rect.bottom) / 2;
        const RECT arrow{rect.right - 26, rect.top, rect.right - 8, rect.bottom};
        DrawTextIn(dc, L"\u25BE", arrow, g_fonts.normal, kSelectedTextColor, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (!source) {
            const RECT caption{rect.left + 12, rect.top, rect.right - 30, rect.bottom};
            DrawTextIn(dc, g_sources.empty() ? L"No source found" : L"Choose a source", caption, g_fonts.normal,
                       kMutedColor, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            return;
        }
        FillEllipse(dc, rect.left + 12, y - 4, rect.left + 20, y + 4, kGreenColor);
        const std::wstring ip = NumericSourceAddress(source->address);
        const int ipWidth = ip.empty() ? 0 : TextWidth(g_fonts.normal, ip) + 10;
        const RECT name{rect.left + 30, rect.top, rect.right - 30 - ipWidth, rect.bottom};
        DrawTextIn(dc, source->name, name, g_fonts.normal, RGB(255, 255, 255),
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        const RECT address{rect.right - 30 - ipWidth, rect.top, rect.right - 30, rect.bottom};
        DrawTextIn(dc, ip, address, g_fonts.normal, RGB(207, 233, 243), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    case ButtonKind::Record: {
        FillColor(dc, rect, parent);
        const int x = (rect.left + rect.right) / 2;
        const int y = rect.top + 56;
        const HPEN ring = CreatePen(PS_SOLID, 4, pressed ? RGB(130, 130, 130) : RGB(85, 85, 85));
        const HGDIOBJ oldPen = SelectObject(dc, ring);
        const HGDIOBJ oldBrush = SelectObject(dc, SolidBrush(RGB(28, 28, 28)));
        Ellipse(dc, x - 52, y - 52, x + 53, y + 53);
        SelectObject(dc, oldBrush);
        SelectObject(dc, oldPen);
        DeleteObject(ring);
        const COLORREF inner = disabled ? RGB(90, 90, 90) : kRedColor;
        if (g_recording) {
            const HGDIOBJ previousBrush = SelectObject(dc, SolidBrush(inner));
            const HGDIOBJ previousPen = SelectObject(dc, GetStockObject(NULL_PEN));
            RoundRect(dc, x - 19, y - 19, x + 20, y + 20, 8, 8);
            SelectObject(dc, previousPen);
            SelectObject(dc, previousBrush);
        } else {
            FillEllipse(dc, x - 29, y - 29, x + 29, y + 29, inner);
        }
        const RECT caption{rect.left, y + 60, rect.right, rect.bottom};
        DrawTextIn(dc, text, caption, g_fonts.normal, disabled ? kMutedColor : kTextColor,
                   DT_CENTER | DT_TOP | DT_SINGLELINE);
        return;
    }
    case ButtonKind::Check: {
        FillColor(dc, rect, parent);
        const int y = (rect.top + rect.bottom) / 2;
        const RECT box{rect.left, y - 8, rect.left + 16, y + 8};
        FillColor(dc, box, kFieldColor);
        FrameColor(dc, box, disabled ? RGB(51, 51, 51) : RGB(110, 110, 110));
        if (SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED) {
            const HPEN pen = CreatePen(PS_SOLID, 2, disabled ? kDimColor : kGreenColor);
            const HGDIOBJ oldPen = SelectObject(dc, pen);
            MoveToEx(dc, box.left + 3, y, nullptr);
            LineTo(dc, box.left + 7, y + 4);
            LineTo(dc, box.left + 13, y - 4);
            SelectObject(dc, oldPen);
            DeleteObject(pen);
        }
        const RECT caption{rect.left + 26, rect.top, rect.right, rect.bottom};
        DrawTextIn(dc, text, caption, g_fonts.normal, disabled ? RGB(85, 85, 85) : RGB(204, 204, 204),
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    case ButtonKind::Segment: {
        const bool on = SegmentSelected(button.group, button.index);
        const COLORREF fill = disabled ? RGB(23, 23, 23) :
            (on ? kSelectedColor : (pressed ? RGB(45, 45, 45) : RGB(34, 34, 34)));
        const COLORREF border = disabled ? RGB(40, 40, 40) : (on ? RGB(42, 122, 146) : RGB(51, 51, 51));
        const COLORREF color = disabled ? RGB(85, 85, 85) : (on ? kSelectedTextColor : RGB(187, 187, 187));
        FillColor(dc, rect, fill);
        FrameColor(dc, rect, border);
        const UINT textFormat = button.group == kSegmentFormat
            ? DT_CENTER | DT_VCENTER | DT_WORDBREAK
            : centered;
        DrawTextIn(dc, text, rect, g_fonts.normal, color, textFormat);
        return;
    }
    default:
        break;
    }

    COLORREF fill = kButtonColor;
    COLORREF color = kTextColor;
    COLORREF border = CLR_INVALID;
    HFONT font = g_fonts.normal;
    switch (button.kind) {
    case ButtonKind::Primary:
        fill = pressed ? RGB(24, 160, 72) : kGreenColor;
        color = RGB(10, 42, 20);
        font = g_fonts.bold;
        break;
    case ButtonKind::Ghost:
        fill = pressed ? RGB(40, 40, 40) : parent;
        color = RGB(210, 210, 210);
        border = RGB(85, 85, 85);
        break;
    case ButtonKind::Danger:
        fill = pressed ? RGB(90, 40, 40) : RGB(58, 31, 31);
        color = RGB(255, 138, 128);
        break;
    default:
        if (control == g_privacyMaskControl && g_drawingPrivacyMask) {
            fill = kSelectedColor;
            color = kSelectedTextColor;
        } else if (pressed) {
            fill = RGB(85, 85, 85);
        }
        break;
    }
    if (disabled) {
        fill = button.kind == ButtonKind::Ghost ? parent : RGB(38, 38, 38);
        color = kDimColor;
        if (border != CLR_INVALID) border = RGB(51, 51, 51);
    }
    FillColor(dc, rect, fill);
    if (border != CLR_INVALID) FrameColor(dc, rect, border);
    DrawTextIn(dc, text, rect, font, color, centered);
}

struct Badge {
    std::wstring text;
    COLORREF color;
    COLORREF textColor;
};

Badge CurrentBadge() {
    if (g_recording) {
        return g_stopRequested.load() ? Badge{L"STOPPING...", kRedColor, RGB(255, 255, 255)}
                                      : Badge{L"\u25CF RECORDING", kRedColor, RGB(255, 255, 255)};
    }
    if (g_drawingPrivacyMask) {
        return {L"DRAWING MASK " + std::to_wstring(g_privacyMasks.size() + 1) + L" \u2013 drag on the picture",
                kCyanColor, RGB(6, 38, 47)};
    }
    if (NetworkConnectionLost()) return {L"NO NETWORK CONNECTION", kOrangeColor, RGB(255, 255, 255)};
    if (SelectedSource()) return {L"READY", kGreenColor, RGB(10, 42, 20)};
    return {L"NO SOURCE", kAmberColor, RGB(40, 28, 0)};
}

void PaintHeader(HDC dc, const RECT& client) {
    const RECT& header = g_layout.header;
    FillColor(dc, header, kHeaderColor);
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t clock[64]{};
    swprintf_s(clock, L"%04u-%02u-%02u   %02u:%02u", static_cast<unsigned>(now.wYear), static_cast<unsigned>(now.wMonth),
               static_cast<unsigned>(now.wDay), static_cast<unsigned>(now.wHour), static_cast<unsigned>(now.wMinute));
    std::wstring rightText = clock;
    if (g_recording) rightText = L"\u25CF " + ControlText(g_timerControl) + L"   |   " + rightText;
    const int rightWidth = TextWidth(g_fonts.normal, rightText);
    const RECT rightArea{header.right - 18 - rightWidth, header.top, header.right - 18, header.bottom};
    DrawTextIn(dc, rightText, rightArea, g_fonts.normal, kTextColor, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    int x = header.left + 18;
    const auto piece = [&](const std::wstring& text, COLORREF color) {
        const RECT area{x, header.top, rightArea.left - 20, header.bottom};
        if (area.right <= area.left) return;
        DrawTextIn(dc, text, area, g_fonts.normal, color, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        x += TextWidth(g_fonts.normal, text) + 16;
    };
    piece(L"NDI-Recorder", RGB(240, 240, 240));
    if (const NdiSource* source = SelectedSource()) {
        piece(source->name, kCyanColor);
        const std::wstring ip = NumericSourceAddress(source->address);
        if (!ip.empty()) piece(ip, kMutedColor);
    } else {
        piece(L"No source", kDimColor);
    }

    const RECT line{header.left, header.bottom, client.right, header.bottom + kAccentHeight};
    FillColor(dc, line, AccentColor());
    const Badge badge = CurrentBadge();
    const int width = TextWidth(g_fonts.bold, badge.text) + 32;
    const int center = (header.left + client.right) / 2;
    const RECT box{center - width / 2, header.bottom, center + width / 2 + 1, header.bottom + 24};
    FillColor(dc, box, badge.color);
    DrawTextIn(dc, badge.text, box, g_fonts.bold, badge.textColor, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

void PaintCard(HDC dc, const UiCard& card) {
    FillColor(dc, card.rect, kCardColor);
    if (card.title.empty()) return;
    std::wstring title = card.title;
    CharUpperBuffW(title.data(), static_cast<DWORD>(title.size()));
    const RECT area{card.rect.left + 16, card.rect.top + 10, card.rect.right - 16, card.rect.top + 30};
    DrawTextIn(dc, title, area, g_fonts.caption, RGB(138, 138, 138), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    if (!card.hint.empty()) {
        DrawTextIn(dc, card.hint, area, g_fonts.note, kDimColor, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }
}

void PaintField(HDC dc, HWND edit, const RECT& box) {
    const bool enabled = IsWindowEnabled(edit) != FALSE;
    FillColor(dc, box, enabled ? kFieldColor : RGB(21, 21, 21));
    FrameColor(dc, box, !enabled ? RGB(40, 40, 40) : (GetFocus() == edit ? kCyanColor : kFieldBorderColor));
}

void PaintRows(HDC dc, RECT area, const std::vector<std::pair<std::wstring, std::wstring>>& rows, int height = 22) {
    int y = area.top;
    for (const auto& row : rows) {
        const RECT key{area.left, y, area.left + 120, y + height};
        const RECT value{area.left + 120, y, area.right, y + height};
        DrawTextIn(dc, row.first, key, g_fonts.note, kMutedColor, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        DrawTextIn(dc, row.second, value, g_fonts.note, kTextColor,
                   DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        y += height;
    }
}

void PaintSplitter(HDC dc) {
    if (!g_layout.splitterVisible) return;
    const RECT& splitter = g_layout.splitter;
    const int x = (splitter.left + splitter.right) / 2;
    const int y = (splitter.top + splitter.bottom) / 2;
    const COLORREF color = g_draggingSplitter ? kCyanColor : RGB(44, 44, 44);
    const RECT line{x - 1, splitter.top, x + 1, splitter.bottom};
    FillColor(dc, line, color);
    const RECT grip{x - 5, y - 22, x + 5, y + 22};
    FillColor(dc, grip, RGB(38, 38, 38));
    FrameColor(dc, grip, g_draggingSplitter ? kCyanColor : RGB(70, 70, 70));
    for (int dot = -10; dot <= 10; dot += 5) {
        const RECT point{x - 1, y + dot - 1, x + 1, y + dot + 1};
        FillColor(dc, point, RGB(170, 170, 170));
    }
}

void PaintBar(HDC dc, RECT area, double fraction, COLORREF color) {
    FillColor(dc, area, RGB(42, 42, 42));
    area.right = area.left + static_cast<int>((area.right - area.left) * std::clamp(fraction, 0.0, 1.0));
    if (area.right > area.left) FillColor(dc, area, color);
}

COLORREF DiskLevelColor(DiskSpaceLevel level) {
    if (level == DiskSpaceLevel::Critical) return kRedColor;
    if (level == DiskSpaceLevel::Low) return kAmberColor;
    return kGreenColor;
}

std::wstring FreeSpaceText() {
    if (!g_diskStatus.freeBytes) return L"N/A";
    std::wstring text = FormatGigabytes(*g_diskStatus.freeBytes);
    if (g_diskStatus.level == DiskSpaceLevel::Critical) text += L" \u00B7 STOP";
    else if (g_diskStatus.level == DiskSpaceLevel::Low) text += L" \u00B7 LOW";
    return text;
}

void PaintBottomBars(HDC dc) {
    const RECT& bars = g_layout.bars;
    FillColor(dc, bars, kBarsColor);
    const RECT line{bars.left, bars.top, bars.right, bars.top + 1};
    FillColor(dc, line, RGB(38, 38, 38));
    const std::wstring root = g_diskStatus.root.empty() ? L"drive" : g_diskStatus.root;
    const std::wstring names[] = {L"CPU", L"Memory", L"Disk active", L"GPU", L"Free " + root};
    const std::optional<double> values[] = {g_systemLoad.cpu, g_systemLoad.memory, g_systemLoad.disk, g_systemLoad.gpu};
    const int gap = 14;
    const int width = (bars.right - bars.left - 2 * kMargin - 4 * gap) / 5;
    for (int i = 0; i < 5; ++i) {
        const int x = bars.left + kMargin + i * (width + gap);
        const RECT text{x, bars.top + 8, x + width, bars.top + 24};
        std::wstring value;
        double fraction = 0;
        COLORREF color = kGreenColor;
        if (i < 4) {
            value = FormatPercent(values[i]);
            fraction = values[i] ? *values[i] / 100.0 : 0.0;
        } else {
            value = FreeSpaceText();
            if (g_diskStatus.freeBytes && g_diskStatus.totalBytes && *g_diskStatus.totalBytes) {
                fraction = static_cast<double>(*g_diskStatus.freeBytes) / static_cast<double>(*g_diskStatus.totalBytes);
            }
            color = DiskLevelColor(g_diskStatus.level);
        }
        DrawTextIn(dc, names[i], text, g_fonts.note, kMutedColor, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        DrawTextIn(dc, value, text, g_fonts.note, i == 4 && g_diskStatus.level != DiskSpaceLevel::Ok &&
                   g_diskStatus.level != DiskSpaceLevel::Unknown ? color : kTextColor,
                   DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        PaintBar(dc, {x, bars.top + 28, x + width, bars.top + 34}, fraction, color);
    }
}

void PaintStatusStrip(HDC dc) {
    const RECT& status = g_layout.status;
    FillColor(dc, status, kStatusColor);
    const RECT line{status.left, status.top, status.right, status.top + 1};
    FillColor(dc, line, RGB(32, 32, 32));
    const int y = (status.top + status.bottom) / 2;
    const RECT icon{status.left + kMargin, y - 8, status.left + kMargin + 16, y + 8};
    FillColor(dc, icon, RGB(143, 208, 236));
    DrawTextIn(dc, L"i", icon, g_fonts.bold, RGB(17, 17, 17), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

void PaintRecordPage(HDC dc) {
    const COLORREF frameColor = g_recording ? kRedColor : (g_drawingPrivacyMask ? kCyanColor : RGB(34, 34, 34));
    FrameColor(dc, g_layout.previewFrame, frameColor, g_recording || g_drawingPrivacyMask ? 2 : 1);
    if (g_layout.summary.right <= g_layout.summary.left) return;
    const std::wstring folder = FolderOfPath(g_recording ? g_recordingPath : ControlText(g_pathControl));
    const std::wstring file = g_recording ? FileNameOf(g_recordingPath)
                                          : L"New file named when recording starts";
    DrawTextIn(dc, file, g_layout.fileLabel, g_fonts.note, kMutedColor,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_PATH_ELLIPSIS);
    std::wstring freeSpace = FreeSpaceText();
    if (g_diskStatus.freeBytes && g_diskStatus.bytesPerSecond && *g_diskStatus.bytesPerSecond > 0 &&
        *g_diskStatus.freeBytes > kDiskStopBytes) {
        freeSpace += L" \u00B7 " + FormatDuration(static_cast<double>(*g_diskStatus.freeBytes - kDiskStopBytes) /
                                                   *g_diskStatus.bytesPerSecond) + L" left";
    }
    RECT rows = g_layout.summary;
    InflateRect(&rows, -14, -12);
    PaintRows(dc, rows, {{L"Format", FormatName()}, {L"Record FPS", FrameRateName()}, {L"Color", ColorName()},
                         {L"Privacy masks", MaskCountText()},
                         {L"Save to", folder == L"." ? L"Application folder" : folder},
                         {L"Free space", freeSpace}});
}

void PaintSettingsPage(HDC dc) {
    FrameColor(dc, g_layout.previewFrame, g_drawingPrivacyMask ? kCyanColor : RGB(44, 44, 44),
               g_drawingPrivacyMask ? 2 : 1);
    wchar_t zoom[16]{};
    swprintf_s(zoom, L"%.0f%%", g_recordView.zoom * 100.0);
    DrawTextIn(dc, zoom, g_layout.zoomLabel, g_fonts.normal, kTextColor, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    const LRESULT selection = SendMessageW(g_sourceControl, CB_GETCURSEL, 0, 0);
    const std::wstring found = g_sources.empty() ? std::wstring(L"none found") :
        (selection == CB_ERR ? std::wstring() : std::to_wstring(selection + 1) + L" of ") +
        std::to_wstring(g_sources.size()) + L" found";
    DrawTextIn(dc, found, g_layout.sourceHint, g_fonts.note, kDimColor, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    const NdiSource* source = SelectedSource();
    const auto frame = CurrentPreviewFrame();
    std::wstring video = L"-";
    std::wstring lastFrame = L"-";
    if (frame) {
        wchar_t text[64]{};
        swprintf_s(text, L"%d \u00D7 %d \u00B7 %.2f FPS", frame->sourceWidth, frame->sourceHeight,
                   frame->frameRateD > 0 ? static_cast<double>(frame->frameRateN) / frame->frameRateD : 0.0);
        video = text;
        const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - frame->received).count();
        swprintf_s(text, L"%.1f s ago", static_cast<double>(age) / 1000.0);
        lastFrame = text;
    }
    const std::wstring ip = source ? NumericSourceAddress(source->address) : L"";
    std::wstring connection = L"No source";
    COLORREF connectionColor = kMutedColor;
    if (NetworkConnectionLost()) {
        connection = L"\u25CF No network connection";
        connectionColor = kOrangeColor;
    } else if (frame && std::chrono::steady_clock::now() - frame->received < std::chrono::seconds(3)) {
        connection = L"\u25CF Receiving";
        connectionColor = kGreenColor;
    } else if (source) {
        connection = L"Waiting for video";
    }
    struct InfoRow {
        const wchar_t* name;
        std::wstring value;
        COLORREF color;
    };
    const InfoRow rows[] = {{L"Video", video, kTextColor}, {L"Source IP", ip.empty() ? L"-" : ip, kTextColor},
                            {L"Connection", connection, connectionColor}, {L"Last frame", lastFrame, kTextColor}};
    const RECT& info = g_layout.sourceInfo;
    int y = info.top;
    for (const auto& row : rows) {
        if (y + 22 > info.bottom) break;
        const RECT keyRect{info.left, y, info.left + 100, y + 22};
        const RECT valueRect{info.left + 100, y, info.right, y + 22};
        DrawTextIn(dc, row.name, keyRect, g_fonts.note, kMutedColor, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        DrawTextIn(dc, row.value, valueRect, g_fonts.note, row.color,
                   DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        y += 22;
    }
}

void PaintMainWindow(HWND window, HDC target, const RECT& dirty) {
    RECT client{};
    GetClientRect(window, &client);
    if (client.right <= 0 || client.bottom <= 0) return;
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, client.right, client.bottom);
    const HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
    FillColor(dc, client, kWindowColor);
    FillColor(dc, g_layout.rail, kRailColor);
    for (const auto& card : g_layout.cards) PaintCard(dc, card);
    for (const auto& field : g_layout.fields) PaintField(dc, field.first, field.second);
    for (const auto& label : g_layout.labels) DrawTextIn(dc, label.text, label.rect, label.font, label.color, label.format);
    switch (g_page) {
    case Page::Record: PaintRecordPage(dc); break;
    case Page::Settings: PaintSettingsPage(dc); break;
    }
    PaintSplitter(dc);
    PaintHeader(dc, client);
    PaintStatusStrip(dc);
    PaintBottomBars(dc);
    BitBlt(target, dirty.left, dirty.top, dirty.right - dirty.left, dirty.bottom - dirty.top,
           dc, dirty.left, dirty.top, SRCCOPY);
    SelectObject(dc, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

// Resizes the side panel next to the preview. Dragging close to the edge hides it.
void DragSplitter(int x) {
    RECT client{};
    GetClientRect(g_window, &client);
    const int right = static_cast<int>(client.right) - kMargin;
    const int width = right - x - kSplitterWidth / 2 - 8;
    if (width < kMinSideWidth / 2) {
        g_sideCollapsed = true;
    } else {
        g_sideCollapsed = false;
        g_sideWidth = std::clamp(width, kMinSideWidth, kMaxSideWidth);
    }
    LayoutControls(g_window);
    InvalidateChrome();
}

bool OverSplitter(POINT point) {
    return g_layout.splitterVisible && PtInRect(&g_layout.splitter, point) != FALSE;
}

bool RegisterWindowClasses(HINSTANCE instance);


LRESULT CALLBACK WindowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_CREATE:
        g_window = window;
        EnableDarkTitleBar(window);
        CreateControls(window);
        g_performanceMonitor = std::make_unique<PerformanceMonitor>();
        UpdateSystemStatus();
        LayoutControls(window);
        SetTimer(window, 1, 1500, nullptr);
        SetTimer(window, 2, 250, nullptr);
        RefreshSources();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* limits = reinterpret_cast<MINMAXINFO*>(lParam);
        limits->ptMinTrackSize.x = 1120;
        limits->ptMinTrackSize.y = 780;
        return 0;
    }
    case WM_SIZE:
        LayoutControls(window);
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(window, &paint);
        PaintMainWindow(window, dc, paint.rcPaint);
        EndPaint(window, &paint);
        return 0;
    }
    case WM_DRAWITEM: {
        const auto* item = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        DrawUiButton(*item);
        return TRUE;
    }
    case WM_CTLCOLOREDIT: {
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetTextColor(dc, kTextColor);
        SetBkColor(dc, kFieldColor);
        return reinterpret_cast<LRESULT>(SolidBrush(kFieldColor));
    }
    case WM_CTLCOLORLISTBOX: {
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetTextColor(dc, kTextColor);
        SetBkColor(dc, kFieldColor);
        return reinterpret_cast<LRESULT>(SolidBrush(kFieldColor));
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wParam);
        const HWND control = reinterpret_cast<HWND>(lParam);
        if (std::find(g_edits.begin(), g_edits.end(), control) != g_edits.end()) {
            // Disabled edit fields.
            SetTextColor(dc, kDimColor);
            SetBkColor(dc, RGB(21, 21, 21));
            return reinterpret_cast<LRESULT>(SolidBrush(RGB(21, 21, 21)));
        }
        const auto background = g_backgrounds.find(control);
        const COLORREF color = background == g_backgrounds.end() ? kWindowColor : background->second;
        COLORREF text = kTextColor;
        if (control == g_statusControl) text = RGB(204, 204, 204);
        if (control == g_timerControl) text = g_recordStart.load() ? RGB(255, 255, 255) : RGB(119, 119, 119);
        SetTextColor(dc, text);
        SetBkColor(dc, color);
        return reinterpret_cast<LRESULT>(SolidBrush(color));
    }
    case WM_SETCURSOR:
        if (reinterpret_cast<HWND>(wParam) == window && LOWORD(lParam) == HTCLIENT) {
            POINT point{};
            GetCursorPos(&point);
            ScreenToClient(window, &point);
            if (g_draggingSplitter || OverSplitter(point)) {
                SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                return TRUE;
            }
        }
        break;
    case WM_LBUTTONDOWN: {
        const POINT point{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
        if (OverSplitter(point)) {
            g_draggingSplitter = true;
            SetCapture(window);
            InvalidateRect(window, &g_layout.splitter, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        const POINT point{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
        if (OverSplitter(point)) {
            g_sideCollapsed = !g_sideCollapsed;
            LayoutControls(window);
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (g_draggingSplitter) DragSplitter(static_cast<short>(LOWORD(lParam)));
        return 0;
    case WM_LBUTTONUP:
        if (g_draggingSplitter) {
            g_draggingSplitter = false;
            ReleaseCapture();
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;
    case WM_CAPTURECHANGED:
        if (g_draggingSplitter) {
            g_draggingSplitter = false;
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;
    case WM_TIMER:
        if (wParam == 1) {
            RefreshSources();
            if (g_performanceMonitor) {
                if (g_recording && !g_stopRequested.load() &&
                    ClassifyDiskSpace(FreeBytesOnVolume(FolderOfPath(g_recordingPath))) == DiskSpaceLevel::Critical) {
                    StopRecording();
                    SetStatus(L"Recording stopped: free space on the recording drive is critically low. "
                              L"Buffered frames were saved.");
                }
                UpdateSystemStatus();
            }
            InvalidateRect(window, nullptr, FALSE);
        } else if (wParam == 2) {
            UpdateRecordingTimer();
            UpdateStreamInformation();
            UpdateConnectionState();
            InvalidateRect(g_previewControl, nullptr, FALSE);
            RECT client{};
            GetClientRect(window, &client);
            const RECT chrome{kRailWidth, 0, client.right, kHeaderHeight + kAccentHeight + 24};
            InvalidateRect(window, &chrome, FALSE);
        }
        return 0;
    case WM_COMMAND: {
        const int id = LOWORD(wParam);
        const int code = HIWORD(wParam);
        const HWND control = reinterpret_cast<HWND>(lParam);
        // Owner-drawn buttons report a quick second click as a double-click. Only the zoom
        // buttons repeat; every other button acts once.
        if (code == BN_DOUBLECLICKED && g_buttonStyles.count(control) &&
            id != kZoomInPreviewControl && id != kZoomOutPreviewControl) {
            return 0;
        }
        if (id >= kRailControl && id < kRailControl + kRailPages) {
            SetPage(static_cast<Page>(id - kRailControl));
            return 0;
        }
        if (id >= kSegmentControl && id < kSegmentControl + 100) {
            SelectSegment((id - kSegmentControl) / 10, (id - kSegmentControl) % 10);
            return 0;
        }
        if (std::find(g_edits.begin(), g_edits.end(), control) != g_edits.end()) {
            if (code == EN_SETFOCUS || code == EN_KILLFOCUS) {
                for (const auto& field : g_layout.fields) {
                    if (field.first == control) InvalidateRect(window, &field.second, FALSE);
                }
            } else if (code == EN_CHANGE && control == g_customBitrateControl && g_customBitrate) {
                SetWindowTextW(g_bitrateControl, TrimText(ControlText(g_customBitrateControl)).c_str());
            } else if (code == EN_CHANGE && (control == g_customFrameRateControl || control == g_pathControl)) {
                InvalidateRect(window, nullptr, FALSE);
            }
            return 0;
        }
        switch (id) {
        case kRefreshControl:
            NDIlib_find_wait_for_sources(g_finder, 250);
            RefreshSources();
            {
                bool failed = false;
                {
                    std::lock_guard<std::mutex> lock(g_previewMutex);
                    failed = !g_previewError.empty();
                }
                if (failed || !g_previewWorker.joinable()) {
                    UpdatePreviewSource(true);
                }
            }
            return 0;
        case kSourceListControl:
            ChooseSource();
            return 0;
        case kOpenFolderControl:
            OpenOutputFolder();
            return 0;
        case kApplyIpControl:
            ApplyDiscoveryIp();
            return 0;
        case kApplyGroupsControl:
            ApplyNdiGroups();
            return 0;
        case kDefaultGroupsControl:
            SetWindowTextW(g_groupsControl, kDefaultNdiGroups);
            SetStatus(L"Default NDI groups entered. Click Apply to use them.");
            return 0;
        case kDevicePageControl:
            OpenNdiDeviceWebPage();
            return 0;
        case kBrowseControl:
            BrowseForOutputPath();
            g_diskStatus = CurrentDiskStatus();
            InvalidateRect(window, nullptr, FALSE);
            return 0;
        case kVariableBitrateControl:
            SendMessageW(g_variableBitrateControl, BM_SETCHECK,
                         SendMessageW(g_variableBitrateControl, BM_GETCHECK, 0, 0) == BST_CHECKED
                             ? BST_UNCHECKED : BST_CHECKED, 0);
            return 0;
        case kCodecSettingsControl:
            ConfigureLagarith();
            return 0;
        case kDefaultSettingsControl:
            RestoreDefaultSettings();
            return 0;
        case kPrivacyMaskControl:
            if (g_drawingPrivacyMask) {
                CancelMaskDrawing();
                SetStatus(L"Mask drawing canceled.");
            } else if (g_privacyMasks.size() < kMaxPrivacyMasks) {
                const LRESULT selection = SendMessageW(g_sourceControl, CB_GETCURSEL, 0, 0);
                if (selection == CB_ERR || static_cast<size_t>(selection) >= g_sources.size()) {
                    MessageBoxW(g_window, L"Choose a video source before drawing privacy masks.",
                                L"Privacy masks", MB_OK | MB_ICONINFORMATION);
                    return 0;
                }
                g_privacyMaskSource = g_sources[static_cast<size_t>(selection)];
                g_drawingPrivacyMask = true;
                SetStatus(L"Drag a rectangle over a private area in the preview. Up to " +
                          std::to_wstring(kMaxPrivacyMasks) + L" masks. Right-drag pans, wheel zooms.");
                UpdatePrivacyMaskControls();
                InvalidateRect(g_previewControl, nullptr, FALSE);
            }
            return 0;
        case kClearPrivacyMasksControl:
            ClearPrivacyMasks();
            SetStatus(L"Privacy masks cleared.");
            return 0;
        case kZoomInPreviewControl:
        case kZoomOutPreviewControl: {
            RECT area{};
            GetClientRect(g_previewControl, &area);
            const POINT center{area.right / 2, area.bottom / 2};
            ZoomRecordPreview(id == kZoomInPreviewControl ? kPreviewZoomStep : 1.0 / kPreviewZoomStep, center);
            return 0;
        }
        case kZoomFitPreviewControl:
            g_recordView = {};
            InvalidateRect(g_previewControl, nullptr, FALSE);
            InvalidateZoomLabel();
            return 0;
        case kHelpControl:
            OpenUserGuide();
            return 0;
        case kRecordControl:
            if (g_recording) {
                StopRecording();
            } else {
                StartRecording();
            }
            InvalidateRect(g_recordControl, nullptr, FALSE);
            InvalidateRect(window, nullptr, FALSE);
            return 0;
        }
        break;
    }
    case kStatusMessage: {
        std::unique_ptr<std::wstring> status(reinterpret_cast<std::wstring*>(lParam));
        if (*status != L"Recording video..." || !g_stopRequested.load()) {
            SetStatus(*status);
        }
        if (status->find(L"Recording failed:") == 0 ||
            *status == L"Recording failed with an unexpected error." ||
            *status == L"Recording saved." ||
            *status == L"Stopped before video arrived; no file was created.") {
            g_recording = false;
            UpdateRecordingTimer();
            EnableWindow(g_recordControl, TRUE);
            SetWindowTextW(g_recordControl, L"Start recording");
            EnableRecordingControls(true);
        }
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    }
    case WM_CLOSE:
        g_closing.store(true);
        StopRecording();
        StopPreview();
        {
            MSG pending{};
            while (PeekMessageW(&pending, window, kStatusMessage, kStatusMessage, PM_REMOVE)) {
                delete reinterpret_cast<std::wstring*>(pending.lParam);
            }
        }
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        KillTimer(window, 1);
        KillTimer(window, 2);
        g_performanceMonitor.reset();
        StopPreview();
        if (g_worker.joinable()) {
            g_stopRequested.store(true);
            g_worker.join();
        }
        if (g_finder) {
            NDIlib_find_destroy(g_finder);
            g_finder = nullptr;
        }
        NDIlib_destroy();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

bool RegisterWindowClasses(HINSTANCE instance) {
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_DBLCLKS;
    windowClass.lpfnWndProc = WindowProcedure;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    // The icon resource (src\app.rc) exists only in NDI-Recorder.exe; the test and tool builds fall back to the default.
    windowClass.hIcon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    windowClass.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    windowClass.hbrBackground = SolidBrush(kWindowColor);
    windowClass.lpszClassName = kWindowClass;
    WNDCLASSEXW previewClass{};
    previewClass.cbSize = sizeof(previewClass);
    previewClass.lpfnWndProc = PreviewProcedure;
    previewClass.hInstance = instance;
    previewClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    previewClass.lpszClassName = kPreviewClass;
    return RegisterClassExW(&windowClass) && RegisterClassExW(&previewClass);
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);

    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(comResult)) {
        MessageBoxW(nullptr, HResultMessage(L"Initializing COM", comResult).c_str(),
                    kAppName, MB_OK | MB_ICONERROR);
        return 1;
    }

    if (!NDIlib_initialize()) {
        MessageBoxW(nullptr, L"NDI initialization failed. Install the NDI runtime and retry.",
                    kAppName, MB_OK | MB_ICONERROR);
        CoUninitialize();
        return 1;
    }
    try {
        const std::wstring settingsPath = AppSettingsPath();
        LoadAppSettings(settingsPath, g_ndiSettings);
        if (GetFileAttributesW(settingsPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
            NdiSettings legacy;
            try { LoadAppSettings(LegacyAppSettingsPath(), legacy); } catch (const std::exception&) {}
            g_ndiSettings.deviceIp = legacy.deviceIp;
        }
    } catch (const std::exception& error) {
        const std::string message = error.what();
        MessageBoxW(nullptr, std::wstring(message.begin(), message.end()).c_str(),
                    kAppName, MB_OK | MB_ICONERROR);
        NDIlib_destroy();
        CoUninitialize();
        return 1;
    }
    g_finder = CreateNdiFinder(g_ndiSettings.deviceIp, g_ndiSettings.groups);
    if (!g_finder) {
        MessageBoxW(nullptr, L"Could not start NDI source discovery.",
                    kAppName, MB_OK | MB_ICONERROR);
        NDIlib_destroy();
        CoUninitialize();
        return 1;
    }

    if (!RegisterWindowClasses(instance)) {
        MessageBoxW(nullptr, L"Could not register the application windows.",
                    kAppName, MB_OK | MB_ICONERROR);
        NDIlib_find_destroy(g_finder);
        NDIlib_destroy();
        CoUninitialize();
        return 1;
    }

    HWND window = CreateWindowExW(
        0, kWindowClass, kWindowTitle, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, 1180, 820, nullptr, nullptr, instance, nullptr);
    if (!window) {
        MessageBoxW(nullptr, L"Could not create the application window.",
                    kAppName, MB_OK | MB_ICONERROR);
        NDIlib_find_destroy(g_finder);
        NDIlib_destroy();
        CoUninitialize();
        return 1;
    }

    ShowWindow(window, showCommand);
    UpdateWindow(window);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        const bool ours = message.hwnd == window || IsChild(window, message.hwnd);
        if (message.message == WM_KEYDOWN && message.wParam == VK_F1 && ours) {
            OpenUserGuide();
            continue;
        }
        if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE && ours && g_drawingPrivacyMask) {
            CancelMaskDrawing();
            SetStatus(L"Mask drawing canceled.");
            continue;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    CoUninitialize();
    return static_cast<int>(message.wParam);
}
