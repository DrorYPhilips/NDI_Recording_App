#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <ws2tcpip.h>
#include <commctrl.h>
#include <commdlg.h>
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

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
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
// The layout has no visible source row, so the controls below the Save row move up by one row.
constexpr int kRowShift = -44;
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
constexpr int kPerformanceInfoControl = 1011;
constexpr int kDiskInfoControl = 1012;
constexpr int kDiscoveryIpControl = 1012;
constexpr int kApplyIpControl = 1013;
constexpr int kCodecSettingsControl = 1014;
constexpr int kFrameRateControl = 1017;
constexpr int kCustomFrameRate = 4;
constexpr int kColorControl = 1018;
constexpr int kColorMonochrome = 1;
constexpr int kHelpControl = 1019;
constexpr int kNdiSettingsControl = 1020;
constexpr int kPrivacyMaskControl = 1021;
constexpr int kClearPrivacyMasksControl = 1022;
constexpr int kZoomInPreviewControl = 1023;
constexpr int kZoomOutPreviewControl = 1024;
constexpr int kZoomFitPreviewControl = 1025;
constexpr int kDefaultSettingsControl = 1028;
constexpr int kNdiMenuGroups = 1026;
constexpr int kNdiMenuDevicePage = 1027;
// Used when no groups are saved, so devices in these groups are found on first start.
constexpr wchar_t kDefaultNdiGroups[] = L"Public,Intrasight_Plus,IntraSight";
constexpr int kFormatAvi = 1;
constexpr int kFormatHevc = 2;
constexpr int kFormatLagarith = 3;

// Default settings, used at startup and by the "Default settings" button.
// Combo box values are list positions:
//   format:     0 = MP4 (H.264), 1 = AVI (uncompressed), 2 = MP4 (HEVC), 3 = AVI (Lagarith)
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
HWND g_performanceInfoControl = nullptr;
HWND g_diskInfoControl = nullptr;
HWND g_discoveryIpControl = nullptr;
HWND g_bitrateLabel = nullptr;
HWND g_bitrateControl = nullptr;
HWND g_variableBitrateControl = nullptr;
HWND g_codecSettingsControl = nullptr;
HWND g_ndiSettingsControl = nullptr;
HWND g_frameRateControl = nullptr;
HWND g_customFrameRateControl = nullptr;
HWND g_colorControl = nullptr;
HWND g_privacyMaskControl = nullptr;
HWND g_clearPrivacyMasksControl = nullptr;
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

    std::wstring Sample() {
        std::optional<double> cpu;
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
                    cpu = 100.0 * static_cast<double>(totalDelta - idleDelta) /
                        static_cast<double>(totalDelta);
                }
            }
            previousIdle_ = idleTime;
            previousTotal_ = totalTime;
        }

        MEMORYSTATUSEX memory{sizeof(memory)};
        const bool memoryAvailable = GlobalMemoryStatusEx(&memory) != FALSE;
        std::optional<double> disk;
        std::optional<double> gpu;
        if (query_ && PdhCollectQueryData(query_) == ERROR_SUCCESS) {
            PDH_FMT_COUNTERVALUE value{};
            if (disk_ && PdhGetFormattedCounterValue(disk_, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100,
                                                     nullptr, &value) == ERROR_SUCCESS &&
                (value.CStatus == PDH_CSTATUS_VALID_DATA || value.CStatus == PDH_CSTATUS_NEW_DATA)) {
                disk = value.doubleValue;
            }
            gpu = GpuUtilization();
        }
        const auto percent = [](const std::optional<double>& value) {
            if (!value) return std::wstring(L"N/A");
            wchar_t text[32]{};
            swprintf_s(text, L"%.0f%%", *value);
            return std::wstring(text);
        };
        const std::optional<double> memoryPercent = memoryAvailable
            ? std::optional<double>(memory.dwMemoryLoad) : std::nullopt;
        return L"System: CPU " + percent(cpu) + L" | Memory " + percent(memoryPercent) +
            L" | Disk active " + percent(disk) + L" | GPU busiest engine " + percent(gpu);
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

std::shared_ptr<PreviewFrame> MakePreviewFrame(const NDIlib_video_frame_v2_t& frame) {
    ValidateFrame(frame);
    const double scale = std::min({1.0, 480.0 / frame.xres, 270.0 / frame.yres});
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
    SetWindowTextW(g_timerControl, text.c_str());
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
    const std::wstring label = L"Draw mask (" + std::to_wstring(g_privacyMasks.size()) + L"/" +
        std::to_wstring(kMaxPrivacyMasks) + L")";
    SetWindowTextW(g_privacyMaskControl, label.c_str());
    EnableWindow(g_privacyMaskControl, !g_recording &&
        (g_drawingPrivacyMask || g_privacyMasks.size() < kMaxPrivacyMasks));
    EnableWindow(g_clearPrivacyMasksControl, !g_recording && !g_privacyMasks.empty());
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
}

LRESULT CALLBACK PreviewProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    PreviewSession* session = &g_recordPreview;
    if (message == WM_ERASEBKGND) {
        return 1;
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
                for (const auto& mask : g_privacyMasks) {
                    const RECT rectangle = PrivacyMaskRect(mask, image);
                    FillRect(dc, &rectangle, maskBrush);
                }
                if (g_dragPrivacyMask) {
                    const RECT rectangle = PrivacyMaskRect(*g_dragPrivacyMask, image);
                    FrameRect(dc, &rectangle, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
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

void EnableRecordingControls(bool enabled) {
    EnableWindow(g_sourceControl, enabled);
    EnableWindow(GetDlgItem(g_window, kRefreshControl), enabled);
    EnableWindow(g_discoveryIpControl, enabled);
    EnableWindow(GetDlgItem(g_window, kApplyIpControl), enabled);
    EnableWindow(g_ndiSettingsControl, enabled);
    EnableWindow(g_pathControl, enabled);
    EnableWindow(GetDlgItem(g_window, kBrowseControl), enabled);
    EnableWindow(g_formatControl, enabled);
    EnableWindow(g_bitrateControl, enabled);
    EnableWindow(g_variableBitrateControl, enabled);
    EnableWindow(g_frameRateControl, enabled);
    EnableWindow(g_customFrameRateControl, enabled &&
        SendMessageW(g_frameRateControl, CB_GETCURSEL, 0, 0) == kCustomFrameRate);
    EnableWindow(g_codecSettingsControl, enabled);
    EnableWindow(g_colorControl, enabled);
    EnableWindow(GetDlgItem(g_window, kDefaultSettingsControl), enabled);
    UpdatePrivacyMaskControls();
}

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
    g_sources.clear();
    SendMessageW(g_sourceControl, CB_RESETCONTENT, 0, 0);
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

constexpr int kNdiGroupsEdit = 1201;
constexpr int kNdiGroupsDefault = 1202;

INT_PTR CALLBACK NdiGroupsDialogProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INITDIALOG) {
        auto* groups = reinterpret_cast<std::wstring*>(lParam);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(groups));
        SetWindowTextW(dialog, L"NDI receive groups");
        const auto control = [&](const wchar_t* type, const wchar_t* text, DWORD style,
                                 int x, int y, int width, int height, int id) {
            return CreateWindowW(type, text, WS_CHILD | WS_VISIBLE | style, x, y, width, height,
                dialog, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        };
        const std::wstring hint = std::wstring(L"Leave blank to use the default: ") + kDefaultNdiGroups +
            L". Include Public to find public sources.";
        if (!control(L"STATIC", L"Group names (comma-separated):", 0, 15, 15, 390, 22, 0) ||
            !control(L"EDIT", groups->c_str(), WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                     15, 42, 390, 26, kNdiGroupsEdit) ||
            !control(L"STATIC", hint.c_str(), 0, 15, 80, 390, 42, 0) ||
            !control(L"BUTTON", L"Default", WS_TABSTOP | BS_PUSHBUTTON, 15, 130, 85, 30, kNdiGroupsDefault) ||
            !control(L"BUTTON", L"OK", WS_TABSTOP | BS_DEFPUSHBUTTON, 225, 130, 85, 30, IDOK) ||
            !control(L"BUTTON", L"Cancel", WS_TABSTOP | BS_PUSHBUTTON, 320, 130, 85, 30, IDCANCEL)) {
            EndDialog(dialog, -1);
            return TRUE;
        }
        SendDlgItemMessageW(dialog, kNdiGroupsEdit, EM_SETLIMITTEXT, 1023, 0);
        SetWindowPos(dialog, nullptr, 0, 0, 440, 215, SWP_NOMOVE | SWP_NOZORDER);
        return TRUE;
    }
    if (message == WM_CLOSE) {
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    if (message == WM_COMMAND) {
        if (LOWORD(wParam) == kNdiGroupsDefault) {
            SetDlgItemTextW(dialog, kNdiGroupsEdit, kDefaultNdiGroups);
            return TRUE;
        }
        if (LOWORD(wParam) == IDOK) {
            auto* groups = reinterpret_cast<std::wstring*>(GetWindowLongPtrW(dialog, DWLP_USER));
            const std::wstring value = TrimText(ControlText(GetDlgItem(dialog, kNdiGroupsEdit)));
            if (!value.empty() && !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
                    value.c_str(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr)) {
                MessageBoxW(dialog, L"The group names contain invalid Unicode text.",
                            kAppName, MB_OK | MB_ICONERROR);
                return TRUE;
            }
            *groups = value.empty() ? std::wstring(kDefaultNdiGroups) : value;
            EndDialog(dialog, IDOK);
            return TRUE;
        }
        if (LOWORD(wParam) == IDCANCEL) {
            EndDialog(dialog, IDCANCEL);
            return TRUE;
        }
    }
    return FALSE;
}

void ConfigureNdiGroups() {
    std::wstring groups = g_ndiSettings.groups;
    DialogTemplate definition;
    definition.base.style |= DS_CENTER;
    const INT_PTR result = DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &definition.base,
        g_window, NdiGroupsDialogProc, reinterpret_cast<LPARAM>(&groups));
    if (result == -1) {
        MessageBoxW(g_window, L"Could not open NDI receive group settings.", kAppName, MB_OK | MB_ICONERROR);
        return;
    }
    if (result != IDOK || groups == g_ndiSettings.groups) return;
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

void ShowNdiSettingsMenu() {
    HMENU menu = CreatePopupMenu();
    if (!menu) {
        MessageBoxW(g_window, L"Could not open the NDI settings menu.", kAppName, MB_OK | MB_ICONERROR);
        return;
    }
    AppendMenuW(menu, MF_STRING, kNdiMenuGroups, L"Groups settings...");
    AppendMenuW(menu, MF_STRING, kNdiMenuDevicePage, L"NDI device settings...");
    RECT button{};
    GetWindowRect(g_ndiSettingsControl, &button);
    const UINT command = static_cast<UINT>(TrackPopupMenu(menu,
        TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_NONOTIFY,
        button.left, button.bottom, 0, g_window, nullptr));
    DestroyMenu(menu);
    if (command == kNdiMenuGroups) ConfigureNdiGroups();
    else if (command == kNdiMenuDevicePage) OpenNdiDeviceWebPage();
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
    ShowWindow(g_bitrateLabel, mp4 ? SW_SHOW : SW_HIDE);
    ShowWindow(g_bitrateControl, mp4 ? SW_SHOW : SW_HIDE);
    ShowWindow(g_variableBitrateControl, mp4 ? SW_SHOW : SW_HIDE);
    ShowWindow(g_codecSettingsControl, format == kFormatLagarith ? SW_SHOW : SW_HIDE);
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
    ShowWindow(g_customFrameRateControl, custom ? SW_SHOW : SW_HIDE);
    EnableWindow(g_customFrameRateControl, custom && !g_recording);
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

std::wstring DiskSpaceInfo() {
    const std::wstring folder = g_recording ? FolderOfPath(g_recordingPath) : CurrentOutputFolder();
    const auto freeBytes = FreeBytesOnVolume(folder);
    if (!freeBytes) return L"Free space: N/A";
    wchar_t text[128]{};
    swprintf_s(text, L"Free %ls %.0f GB", VolumeRoot(folder).c_str(),
               static_cast<double>(*freeBytes) / static_cast<double>(kGigabyte));
    std::wstring info = text;
    switch (ClassifyDiskSpace(freeBytes)) {
    case DiskSpaceLevel::Critical: info += L" (CRITICAL)"; break;
    case DiskSpaceLevel::Low: info += L" (LOW)"; break;
    default: break;
    }
    if (const auto rate = RecordingBytesPerSecond(); rate && *rate > 0) {
        swprintf_s(text, L" | About %.0f min left", static_cast<double>(*freeBytes) / *rate / 60.0);
        info += text;
    }
    return info;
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
    if (MessageBoxW(g_window, L"Restore the default settings? This resets the NDI device IP, "
                    L"NDI groups, format, bitrate, frame rate, color and Lagarith settings.",
                    kAppName, MB_YESNO | MB_ICONQUESTION) != IDYES) {
        return;
    }
    if (!RestartNdiDiscovery(kDefaultDeviceIp, kDefaultNdiGroups)) return;
    SetWindowTextW(g_discoveryIpControl, kDefaultDeviceIp);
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
    SetStatus(L"Default settings restored.");
}

void CreateControls(HWND window) {
    // The source list is the internal source selection; it is never shown.
    g_sourceControl = CreateWindowW(
        WC_COMBOBOXW, L"", WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
        125, 18, 455, 240, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kSourceControl)), nullptr, nullptr);
    g_ndiSettingsControl = CreateWindowW(
        L"BUTTON", L"NDI settings...", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        475, 16, 105, 30, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kNdiSettingsControl)), nullptr, nullptr);
    CreateWindowW(L"BUTTON", L"Refresh", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                  365, 16, 105, 30, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kRefreshControl)), nullptr, nullptr);
    CreateWindowW(L"STATIC", L"NDI device IP:", WS_CHILD | WS_VISIBLE,
                  20, 20, 105, 24, window, nullptr, nullptr, nullptr);
    g_discoveryIpControl = CreateWindowW(
        L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
        125, 17, 120, 26, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kDiscoveryIpControl)), nullptr, nullptr);
    SendMessageW(g_discoveryIpControl, EM_SETLIMITTEXT, 45, 0);
    SetWindowTextW(g_discoveryIpControl, g_ndiSettings.deviceIp.c_str());
    CreateWindowW(L"BUTTON", L"Apply IP", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                  250, 16, 105, 30, window,
                  reinterpret_cast<HMENU>(static_cast<INT_PTR>(kApplyIpControl)), nullptr, nullptr);
    CreateWindowW(L"STATIC", L"Save to:", WS_CHILD | WS_VISIBLE,
                  20, 58, 100, 24, window, nullptr, nullptr, nullptr);
    const std::wstring defaultOutputName = GenerateRecordingFileName() + L".avi";
    g_pathControl = CreateWindowW(
        L"EDIT", defaultOutputName.c_str(),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
        125, 54, 345, 26, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPathControl)), nullptr, nullptr);
    CreateWindowW(L"BUTTON", L"Browse...", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                  475, 52, 105, 30, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kBrowseControl)), nullptr, nullptr);

    CreateWindowW(L"STATIC", L"Format:", WS_CHILD | WS_VISIBLE,
                  20, 148 + kRowShift, 100, 24, window, nullptr, nullptr, nullptr);
    g_formatControl = CreateWindowW(
        WC_COMBOBOXW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
        125, 144 + kRowShift, 180, 120, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kFormatControl)), nullptr, nullptr);
    SendMessageW(g_formatControl, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"MP4 (H.264)"));
    SendMessageW(g_formatControl, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"AVI (uncompressed)"));
    SendMessageW(g_formatControl, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"MP4 (H.265/HEVC)"));
    SendMessageW(g_formatControl, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"AVI (Lagarith)"));
    SendMessageW(g_formatControl, CB_SETCURSEL, kDefaultFormat, 0);
    UpdatePathExtension();
    g_bitrateLabel = CreateWindowW(L"STATIC", L"Bitrate:", WS_CHILD | WS_VISIBLE,
                                  320, 148 + kRowShift, 105, 24, window, nullptr, nullptr, nullptr);
    g_bitrateControl = CreateWindowW(L"COMBOBOX", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWN | CBS_AUTOHSCROLL,
        430, 144 + kRowShift, 150, 200, window, nullptr, nullptr, nullptr);
    SendMessageW(g_bitrateControl, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(kAutoBitrateLabel));
    for (const auto& preset : kBitratePresets) {
        SendMessageW(g_bitrateControl, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(preset.label));
    }
    SendMessageW(g_bitrateControl, CB_SETCURSEL, kDefaultBitrate, 0);
    g_variableBitrateControl = CreateWindowW(L"BUTTON", L"Variable",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, 586, 146 + kRowShift, 90, 24, window,
        nullptr, nullptr, nullptr);
    SendMessageW(g_variableBitrateControl, BM_SETCHECK,
                 kDefaultVariableBitrate ? BST_CHECKED : BST_UNCHECKED, 0);
    g_codecSettingsControl = CreateWindowW(L"BUTTON", L"Codec settings...",
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, 320, 142 + kRowShift, 160, 30, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCodecSettingsControl)), nullptr, nullptr);
    UpdateCompressionControls();

    CreateWindowW(L"STATIC", L"Record FPS:", WS_CHILD | WS_VISIBLE,
                  20, 193 + kRowShift, 100, 24, window, nullptr, nullptr, nullptr);
    g_frameRateControl = CreateWindowW(
        WC_COMBOBOXW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
        125, 189 + kRowShift, 180, 160, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kFrameRateControl)), nullptr, nullptr);
    for (const wchar_t* choice : {L"Same as source", L"30 FPS", L"15 FPS", L"7.5 FPS", L"Custom FPS"}) {
        SendMessageW(g_frameRateControl, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(choice));
    }
    SendMessageW(g_frameRateControl, CB_SETCURSEL, kDefaultFrameRate, 0);
    g_customFrameRateControl = CreateWindowW(L"EDIT", kDefaultCustomFrameRate,
        WS_CHILD | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
        320, 189 + kRowShift, 200, 26, window, nullptr, nullptr, nullptr);
    SendMessageW(g_customFrameRateControl, EM_SETLIMITTEXT, 16, 0);
    SendMessageW(g_customFrameRateControl, EM_SETCUEBANNER, FALSE,
                 reinterpret_cast<LPARAM>(L"1-85 FPS (e.g. 29.97)"));
    UpdateFrameRateControls();

    CreateWindowW(L"STATIC", L"Color:", WS_CHILD | WS_VISIBLE,
                  20, 238 + kRowShift, 100, 24, window, nullptr, nullptr, nullptr);
    g_colorControl = CreateWindowW(
        WC_COMBOBOXW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
        125, 234 + kRowShift, 260, 120, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kColorControl)), nullptr, nullptr);
    SendMessageW(g_colorControl, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Source color"));
    SendMessageW(g_colorControl, CB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(L"Monochrome 8-bit (green channel)"));
    SendMessageW(g_colorControl, CB_SETCURSEL, kDefaultColor, 0);
    CreateWindowW(L"BUTTON", L"User guide", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                  0, 232 + kRowShift, 105, 30, window,
                  reinterpret_cast<HMENU>(static_cast<INT_PTR>(kHelpControl)), nullptr, nullptr);

    g_recordControl = CreateWindowW(
        L"BUTTON", L"Start recording", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
        20, 286 + kRowShift, 180, 38, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kRecordControl)), nullptr, nullptr);
    g_timerControl = CreateWindowW(
        L"STATIC", L"Recording time: 00:00:00", WS_CHILD | WS_VISIBLE,
        215, 297 + kRowShift, 240, 24, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kTimerControl)), nullptr, nullptr);
    g_privacyMaskControl = CreateWindowW(
        L"BUTTON", L"Draw mask (0/5)", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        20, 346, 145, 30, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPrivacyMaskControl)), nullptr, nullptr);
    g_clearPrivacyMasksControl = CreateWindowW(
        L"BUTTON", L"Clear masks", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON | WS_DISABLED,
        175, 346, 105, 30, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kClearPrivacyMasksControl)), nullptr, nullptr);
    CreateWindowW(
        L"BUTTON", L"Zoom in", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        290, 346, 85, 30, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kZoomInPreviewControl)), nullptr, nullptr);
    CreateWindowW(
        L"BUTTON", L"Zoom out", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        380, 346, 85, 30, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kZoomOutPreviewControl)), nullptr, nullptr);
    CreateWindowW(
        L"BUTTON", L"Fit", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        470, 346, 60, 30, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kZoomFitPreviewControl)), nullptr, nullptr);
    g_statusControl = CreateWindowW(
        L"STATIC", L"Searching for NDI sources...",
        WS_CHILD | WS_VISIBLE | SS_LEFT,
        20, 380, 560, 34, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kStatusControl)), nullptr, nullptr);
    g_previewControl = CreateWindowExW(
        WS_EX_CLIENTEDGE, kPreviewClass, L"", WS_CHILD | WS_VISIBLE,
        20, 424, 560, 226, window, nullptr, GetModuleHandleW(nullptr), nullptr);
    g_streamInfoControl = CreateWindowW(
        L"STATIC", L"Video: unavailable", WS_CHILD | WS_VISIBLE,
        20, 0, 560, 20, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kStreamInfoControl)), nullptr, nullptr);
    g_addressInfoControl = CreateWindowW(
        L"STATIC", L"Source IP: unavailable", WS_CHILD | WS_VISIBLE,
        20, 0, 560, 20, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kAddressInfoControl)), nullptr, nullptr);
    g_performanceInfoControl = CreateWindowW(
        L"STATIC", L"System: CPU N/A | Memory N/A | Disk active N/A | GPU busiest engine N/A",
        WS_CHILD | WS_VISIBLE, 20, 0, 560, 20, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPerformanceInfoControl)), nullptr, nullptr);
    g_diskInfoControl = CreateWindowW(
        L"STATIC", L"", WS_CHILD | WS_VISIBLE, 20, 0, 560, 20, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kDiskInfoControl)), nullptr, nullptr);
    CreateWindowW(L"BUTTON", L"Default settings", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                  475, 286 + kRowShift, 105, 30, window,
                  reinterpret_cast<HMENU>(static_cast<INT_PTR>(kDefaultSettingsControl)), nullptr, nullptr);
}

void LayoutControls(HWND window) {
    RECT client{};
    GetClientRect(window, &client);
    const int width = std::max(client.right - 20, 251L);
    MoveWindow(g_sourceControl, 125, 18, width - 240, 240, TRUE);
    MoveWindow(g_discoveryIpControl, 125, 17, std::max(width - 465, 120), 26, TRUE);
    MoveWindow(GetDlgItem(window, kApplyIpControl), width - 330, 16, 105, 30, TRUE);
    MoveWindow(GetDlgItem(window, kRefreshControl), width - 215, 16, 105, 30, TRUE);
    MoveWindow(g_ndiSettingsControl, width - 105, 16, 105, 30, TRUE);
    MoveWindow(g_pathControl, 125, 54, width - 250, 26, TRUE);
    MoveWindow(GetDlgItem(window, kBrowseControl), width - 105, 52, 105, 30, TRUE);
    MoveWindow(GetDlgItem(window, kHelpControl), width - 105, 232 + kRowShift, 105, 30, TRUE);
    const int infoTop = std::max(static_cast<int>(client.bottom) - 100, 391 + kRowShift);
    MoveWindow(g_privacyMaskControl, 20, 346 + kRowShift, 145, 30, TRUE);
    MoveWindow(g_clearPrivacyMasksControl, 175, 346 + kRowShift, 105, 30, TRUE);
    MoveWindow(GetDlgItem(window, kZoomInPreviewControl), 290, 346 + kRowShift, 85, 30, TRUE);
    MoveWindow(GetDlgItem(window, kZoomOutPreviewControl), 380, 346 + kRowShift, 85, 30, TRUE);
    MoveWindow(GetDlgItem(window, kZoomFitPreviewControl), 470, 346 + kRowShift, 60, 30, TRUE);
    MoveWindow(g_statusControl, 20, 380 + kRowShift, width - 20, 34, TRUE);
    MoveWindow(g_previewControl, 20, 424 + kRowShift, width - 20, std::max(infoTop - (432 + kRowShift), 1), TRUE);
    MoveWindow(g_streamInfoControl, 20, infoTop, width - 20, 20, TRUE);
    MoveWindow(g_addressInfoControl, 20, infoTop + 22, width - 20, 20, TRUE);
    MoveWindow(g_performanceInfoControl, 20, infoTop + 44, width - 20, 20, TRUE);
    MoveWindow(g_diskInfoControl, 20, infoTop + 66, width - 20, 20, TRUE);
    MoveWindow(GetDlgItem(window, kDefaultSettingsControl), width - 105, 286 + kRowShift, 105, 30, TRUE);
}

LRESULT CALLBACK WindowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_CREATE:
        g_window = window;
        CreateControls(window);
        LayoutControls(window);
        g_performanceMonitor = std::make_unique<PerformanceMonitor>();
        SetTimer(window, 1, 1500, nullptr);
        SetTimer(window, 2, 250, nullptr);
        RefreshSources();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* limits = reinterpret_cast<MINMAXINFO*>(lParam);
        limits->ptMinTrackSize.x = 620;
        limits->ptMinTrackSize.y = 740;
        return 0;
    }
    case WM_SIZE:
        LayoutControls(window);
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
                SetWindowTextW(g_performanceInfoControl, g_performanceMonitor->Sample().c_str());
                SetWindowTextW(g_diskInfoControl, DiskSpaceInfo().c_str());
            }
        } else if (wParam == 2) {
            UpdateRecordingTimer();
            UpdateStreamInformation();
            InvalidateRect(g_previewControl, nullptr, FALSE);
        }
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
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
        case kApplyIpControl:
            ApplyDiscoveryIp();
            return 0;
        case kNdiSettingsControl:
            ShowNdiSettingsMenu();
            return 0;
        case kBrowseControl:
            BrowseForOutputPath();
            return 0;
        case kFormatControl:
            if (HIWORD(wParam) == CBN_SELCHANGE) {
                UpdatePathExtension();
                UpdateCompressionControls();
            }
            return 0;
        case kCodecSettingsControl:
            ConfigureLagarith();
            return 0;
        case kDefaultSettingsControl:
            RestoreDefaultSettings();
            return 0;
        case kFrameRateControl:
            if (HIWORD(wParam) == CBN_SELCHANGE) UpdateFrameRateControls();
            return 0;
        case kColorControl:
            if (HIWORD(wParam) == CBN_SELCHANGE) {
                g_monochromePreview =
                    SendMessageW(g_colorControl, CB_GETCURSEL, 0, 0) == kColorMonochrome;
                InvalidateRect(g_previewControl, nullptr, FALSE);
            }
            return 0;
        case kPrivacyMaskControl:
            if (g_drawingPrivacyMask) {
                g_drawingPrivacyMask = false;
                g_dragPrivacyMask.reset();
                if (GetCapture() == g_previewControl) ReleaseCapture();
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
            }
            UpdatePrivacyMaskControls();
            InvalidateRect(g_previewControl, nullptr, FALSE);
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
            ZoomRecordPreview(LOWORD(wParam) == kZoomInPreviewControl ? kPreviewZoomStep
                                                                     : 1.0 / kPreviewZoomStep,
                              center);
            return 0;
        }
        case kZoomFitPreviewControl:
            g_recordView = {};
            InvalidateRect(g_previewControl, nullptr, FALSE);
            return 0;
        case kHelpControl:
            OpenUserGuide();
            return 0;
        case kSourceControl:
            if (HIWORD(wParam) == CBN_SELCHANGE) {
                UpdatePreviewSource();
            }
            return 0;
        case kRecordControl:
            if (g_recording) {
                StopRecording();
            } else {
                StartRecording();
            }
            return 0;
        }
        break;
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
            EnableRecordingControls(true);
            EnableWindow(g_recordControl, TRUE);
            SetWindowTextW(g_recordControl, L"Start recording");
        }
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

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = WindowProcedure;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    windowClass.lpszClassName = kWindowClass;
    if (!RegisterClassExW(&windowClass)) {
        MessageBoxW(nullptr, L"Could not register the application window.",
                    kAppName, MB_OK | MB_ICONERROR);
        NDIlib_find_destroy(g_finder);
        NDIlib_destroy();
        CoUninitialize();
        return 1;
    }

    WNDCLASSEXW previewClass{};
    previewClass.cbSize = sizeof(previewClass);
    previewClass.lpfnWndProc = PreviewProcedure;
    previewClass.hInstance = instance;
    previewClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    previewClass.lpszClassName = kPreviewClass;
    if (!RegisterClassExW(&previewClass)) {
        MessageBoxW(nullptr, L"Could not register the preview window.",
                    kAppName, MB_OK | MB_ICONERROR);
        NDIlib_find_destroy(g_finder);
        NDIlib_destroy();
        CoUninitialize();
        return 1;
    }

    HWND window = CreateWindowExW(
        0, kWindowClass, kWindowTitle, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, 700, 795, nullptr, nullptr, instance, nullptr);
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
        if (message.message == WM_KEYDOWN && message.wParam == VK_F1 &&
            (message.hwnd == window || IsChild(window, message.hwnd))) {
            OpenUserGuide();
            continue;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    CoUninitialize();
    return static_cast<int>(message.wParam);
}
