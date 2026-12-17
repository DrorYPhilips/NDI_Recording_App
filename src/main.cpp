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

#include "grabber.h"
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
#include <fstream>
#include <functional>
#include <iterator>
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
constexpr int kDeveloperModeControl = 1034;
constexpr int kDurationControl = 1035;
// Developer mode region of interest: X, Y, width, height (source pixels), Draw and Clear.
constexpr int kRoiXControl = 1036;
constexpr int kRoiYControl = 1037;
constexpr int kRoiWidthControl = 1038;
constexpr int kRoiHeightControl = 1039;
constexpr int kDrawRoiControl = 1040;
constexpr int kClearRoiControl = 1041;
// Grabber login (User, Password, Connect) and the other Calibrate page controls.
constexpr int kGrabberUserControl = 1301;
constexpr int kGrabberPasswordControl = 1302;
constexpr int kGrabberConnectControl = 1303;
constexpr int kCalBrightnessEdit = 1310;
constexpr int kCalContrastEdit = 1311;
constexpr int kCalBrightnessSlider = 1312;
constexpr int kCalContrastSlider = 1313;
constexpr int kCalBrightnessMinus = 1314;
constexpr int kCalBrightnessPlus = 1315;
constexpr int kCalContrastMinus = 1316;
constexpr int kCalContrastPlus = 1317;
constexpr int kCalBrightnessRevert = 1318;
constexpr int kCalContrastRevert = 1319;
constexpr int kCalLiveControl = 1320;
constexpr int kCalResetControl = 1321;
constexpr int kCalPickBlackControl = 1322;
constexpr int kCalPickWhiteControl = 1323;
constexpr int kCalManualControl = 1324;
constexpr int kCalAutoControl = 1325;
constexpr int kCalReadControl = 1326;
constexpr int kCalApplyControl = 1327;
constexpr int kCalSaveControl = 1328;
constexpr UINT kDeviceMessage = WM_APP + 2;
constexpr UINT kCalibrationValuesMessage = WM_APP + 3;
constexpr UINT_PTR kLiveApplyTimer = 3;
constexpr UINT kSliderChanged = 1;
constexpr wchar_t kCalibratePreviewClass[] = L"NdiRecorderCalibratePreview";
constexpr wchar_t kSliderClass[] = L"NdiRecorderSlider";
// Icon rail buttons: Record, Calibrate and Settings (one per page).
constexpr int kRailControl = 1100;
constexpr int kRailPages = 3;
// Option buttons: group * 10 + index (see SegmentGroup).
constexpr int kSegmentControl = 1200;
// Index of the "Other formats" / "Other FPS" button in its group; it reveals the extra choices.
constexpr int kOtherSegment = 9;
// Used when no groups are saved, so devices in these groups are found on first start.
constexpr wchar_t kDefaultNdiGroups[] = L"Public,Intrasight_Plus,IntraSight";
constexpr int kFormatAvi = 1;
constexpr int kFormatLagarith = 2;
constexpr int kFormatHevc = 3;

// Default settings, used at startup and by the "Default settings" button.
// Combo box values are list positions:
//   format:     0 = MP4 (H.264), 1 = AVI (uncompressed), 2 = AVI (compressed Lagarith),
//               3 = MP4 (H.265, Developer mode only)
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
    LagarithAvi,
    HevcMp4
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

// Recorded area in source pixels.
struct RegionOfInterest {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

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
    std::optional<RegionOfInterest> roi;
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
HWND g_grabberUserControl = nullptr;
HWND g_grabberPasswordControl = nullptr;
HWND g_calPreviewControl = nullptr;
HWND g_calBrightnessEdit = nullptr;
HWND g_calContrastEdit = nullptr;
HWND g_calBrightnessSlider = nullptr;
HWND g_calContrastSlider = nullptr;
// The MP4 bitrate is a custom value typed by the user rather than a preset.
bool g_customBitrate = false;
bool g_monochromePreview = kDefaultColor == kColorMonochrome;
bool g_developerMode = false;
constexpr std::array<ULONGLONG, 6> kRecordingDurationsMs{{0, 30000, 60000, 300000, 600000, 1800000}};
constexpr std::array<const wchar_t*, 6> kRecordingDurationLabels{{
    L"No limit", L"30 seconds", L"1 minute", L"5 minutes", L"10 minutes", L"30 minutes"
}};
size_t g_durationSelection = 0;
ULONGLONG g_activeDurationMs = 0;
constexpr size_t kMaxPrivacyMasks = 5;
std::vector<PrivacyMask> g_privacyMasks;
std::optional<PrivacyMask> g_dragPrivacyMask;
std::optional<NdiSource> g_privacyMaskSource;
bool g_drawingPrivacyMask = false;
bool g_drawingRoi = false;
HWND g_roiControls[4]{};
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
// The extra format and frame-rate choices are hidden until "Other formats" / "Other FPS" is selected.
bool g_otherFormatsOpen = false;
bool g_otherFpsOpen = false;
void RefreshLagarithOptions();
void SyncCalibrationSource();
void LayoutControls(HWND window);
std::optional<RegionOfInterest> ActiveRegionOfInterest();
void SetRegionOfInterest(const std::optional<RegionOfInterest>& roi);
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
// Video frames the NDI receiver reported as dropped during the current recording.
std::atomic<uint64_t> g_droppedFrames{0};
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
    // Sender submission time in 100 ns units, or NDIlib_recv_timestamp_undefined.
    int64_t sourceTime = NDIlib_recv_timestamp_undefined;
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

std::optional<ULONGLONG> FileSizeOf(const std::wstring& path) {
    const HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return std::nullopt;
    LARGE_INTEGER size{};
    const BOOL success = GetFileSizeEx(file, &size);
    CloseHandle(file);
    if (!success || size.QuadPart < 0) return std::nullopt;
    return static_cast<ULONGLONG>(size.QuadPart);
}

// Writes OpenDML ("AVI 2.0") files, which have no size limit. The Windows AVIFile API cannot: its
// 32-bit offsets overflow at 4 GB and the file is lost. Frames go into RIFF segments of up to 1 GB.
// The first segment ('AVI ') also gets a classic idx1 index for older players; the others are
// 'AVIX' segments. Every segment ends with a standard index ('ix00') and the super index ('indx')
// in the header lists them. The header is updated whenever a segment closes, so a crash costs at
// most the last segment.
constexpr ULONGLONG kAviSegmentBytes = 1ULL << 30;

class AviContainer {
public:
    struct Stream {
        int width = 0;
        int height = 0;
        DWORD scale = 1;
        DWORD rate = 1;
        DWORD handler = 0;
        DWORD chunkId = 0;
        DWORD suggestedBuffer = 0;
        std::vector<uint8_t> format;
    };

    AviContainer(const std::wstring& path, const Stream& stream, ULONGLONG segmentBytes)
        : segmentBytes_(segmentBytes), chunkId_(stream.chunkId) {
        file_ = CreateFileW(path.c_str(), GENERIC_WRITE,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                            CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (file_ == INVALID_HANDLE_VALUE) {
            file_ = nullptr;
            throw std::runtime_error("Could not create the AVI file (error " +
                                     std::to_string(GetLastError()) + ").");
        }
        try {
            WriteHeader(stream);
        } catch (...) {
            CloseHandle(file_);
            file_ = nullptr;
            throw;
        }
    }

    ~AviContainer() {
        try { Close(); } catch (...) {}
    }

    AviContainer(const AviContainer&) = delete;
    AviContainer& operator=(const AviContainer&) = delete;

    void WriteFrame(const void* data, size_t size, bool keyframe) {
        if (!file_) throw std::runtime_error("The AVI file is already closed.");
        if (size > 0x7FFFFFFF) throw std::runtime_error("The AVI frame is too large.");
        if (frames_ == std::numeric_limits<uint32_t>::max()) {
            throw std::runtime_error("The AVI recording reached its frame limit.");
        }
        const uint64_t chunkBytes = 8 + size + (size & 1);
        const uint64_t entries = entries_.size() + 1;
        const uint64_t indexBytes = 8 + 24 + 8 * entries + (segment_ == 0 ? 8 + 16 * entries : 0);
        if (!entries_.empty() && pos_ - segmentList_ + chunkBytes + indexBytes > segmentBytes_) {
            CloseSegment();
            BeginSegment();
        }
        Bytes header;
        header.u32(chunkId_);
        header.u32(static_cast<uint32_t>(size));
        Write(header.data.data(), header.data.size());
        Write(data, size);
        if (size & 1) {
            const uint8_t pad = 0;
            Write(&pad, 1);
        }
        entries_.push_back({pos_, static_cast<uint32_t>(size), keyframe});
        pos_ += chunkBytes;
        ++frames_;
    }

    void Close() {
        if (!file_) return;
        try {
            CloseSegment();
        } catch (...) {
            CloseHandle(file_);
            file_ = nullptr;
            throw;
        }
        const BOOL closed = CloseHandle(file_);
        file_ = nullptr;
        if (!closed) throw std::runtime_error("Could not close the AVI file.");
    }

private:
    // The super index has room for this many segments (8 TB at 1 GB each).
    static constexpr size_t kSuperIndexEntries = 8192;

    struct Bytes {
        std::vector<uint8_t> data;
        size_t size() const { return data.size(); }
        void u8(uint32_t value) { data.push_back(static_cast<uint8_t>(value)); }
        void u16(uint32_t value) { u8(value); u8(value >> 8); }
        void u32(uint32_t value) { u16(value); u16(value >> 16); }
        void u64(uint64_t value) { u32(static_cast<uint32_t>(value)); u32(static_cast<uint32_t>(value >> 32)); }
        void tag(const char (&text)[5]) { for (int i = 0; i < 4; ++i) u8(static_cast<unsigned char>(text[i])); }
        void zeros(size_t count) { data.insert(data.end(), count, 0); }
        void raw(const std::vector<uint8_t>& bytes) { data.insert(data.end(), bytes.begin(), bytes.end()); }
        void set32(size_t offset, uint32_t value) {
            for (int i = 0; i < 4; ++i) data[offset + i] = static_cast<uint8_t>(value >> (8 * i));
        }
        size_t beginList(const char (&type)[5]) {
            const size_t start = size();
            tag("LIST");
            u32(0);
            tag(type);
            return start;
        }
        void endList(size_t start) { set32(start + 4, static_cast<uint32_t>(size() - start - 8)); }
    };

    struct Entry {
        uint64_t pos;
        uint32_t size;
        bool keyframe;
    };

    void Write(const void* data, size_t size) {
        const auto* bytes = static_cast<const uint8_t*>(data);
        while (size > 0) {
            const DWORD count = static_cast<DWORD>(std::min<size_t>(size, 1u << 28));
            DWORD written = 0;
            if (!WriteFile(file_, bytes, count, &written, nullptr) || written == 0) {
                throw std::runtime_error("Writing the AVI file failed (error " +
                                         std::to_string(GetLastError()) + ").");
            }
            bytes += written;
            size -= written;
        }
    }

    void Seek(uint64_t position) {
        LARGE_INTEGER target{};
        target.QuadPart = static_cast<LONGLONG>(position);
        if (!SetFilePointerEx(file_, target, nullptr, FILE_BEGIN)) {
            throw std::runtime_error("Could not move within the AVI file.");
        }
    }

    // Overwrites 32 bits inside the headers already written. The caller seeks back afterwards.
    void Patch32(uint64_t position, uint32_t value) {
        Bytes bytes;
        bytes.u32(value);
        Seek(position);
        Write(bytes.data.data(), 4);
    }

    void WriteHeader(const Stream& s) {
        Bytes h;
        h.tag("RIFF");
        h.u32(0);
        h.tag("AVI ");
        const size_t hdrl = h.beginList("hdrl");
        h.tag("avih");
        h.u32(56);
        const double micros = 1e6 * s.scale / s.rate + 0.5;
        h.u32(static_cast<uint32_t>(std::min(micros, 4294967295.0)));
        h.u32(static_cast<uint32_t>(std::min(static_cast<double>(s.suggestedBuffer) * s.rate / s.scale,
                                             4294967295.0)));
        h.u32(0);
        h.u32(0x10 | 0x800);  // AVIF_HASINDEX | AVIF_TRUSTCKTYPE
        avihFrames_ = h.size();
        h.u32(0);
        h.u32(0);
        h.u32(1);
        h.u32(s.suggestedBuffer);
        h.u32(static_cast<uint32_t>(s.width));
        h.u32(static_cast<uint32_t>(s.height));
        h.zeros(16);

        const size_t strl = h.beginList("strl");
        h.tag("strh");
        h.u32(56);
        h.tag("vids");
        h.u32(s.handler);
        h.u32(0);
        h.u16(0);
        h.u16(0);
        h.u32(0);
        h.u32(s.scale);
        h.u32(s.rate);
        h.u32(0);
        strhLength_ = h.size();
        h.u32(0);
        h.u32(s.suggestedBuffer);
        h.u32(0xFFFFFFFF);
        h.u32(0);
        h.u16(0);
        h.u16(0);
        h.u16(static_cast<uint32_t>(s.width));
        h.u16(static_cast<uint32_t>(s.height));
        h.tag("strf");
        h.u32(static_cast<uint32_t>(s.format.size()));
        h.raw(s.format);
        if (s.format.size() & 1) h.u8(0);
        h.tag("indx");
        h.u32(static_cast<uint32_t>(24 + 16 * kSuperIndexEntries));
        h.u16(4);
        h.u8(0);
        h.u8(0);
        superCount_ = h.size();
        h.u32(0);
        h.u32(s.chunkId);
        h.zeros(12);
        superIndex_ = h.size();
        h.zeros(16 * kSuperIndexEntries);
        h.endList(strl);

        const size_t odml = h.beginList("odml");
        h.tag("dmlh");
        h.u32(248);
        dmlhFrames_ = h.size();
        h.u32(0);
        h.zeros(244);
        h.endList(odml);
        h.endList(hdrl);

        // Pad so the first frame starts on a 4096-byte boundary.
        const size_t content = h.size();
        const size_t dataStart = (content + 8 + 12 + 4095) / 4096 * 4096;
        h.tag("JUNK");
        h.u32(static_cast<uint32_t>(dataStart - 12 - content - 8));
        h.zeros(dataStart - 12 - content - 8);
        segmentList_ = h.size();
        h.tag("LIST");
        h.u32(0);
        h.tag("movi");

        Write(h.data.data(), h.size());
        pos_ = h.size();
        segmentRiff_ = 0;
    }

    void BeginSegment() {
        if (segment_ + 1 >= kSuperIndexEntries) {
            throw std::runtime_error("The AVI recording reached its maximum size.");
        }
        ++segment_;
        segmentRiff_ = pos_;
        Bytes h;
        h.tag("RIFF");
        h.u32(0);
        h.tag("AVIX");
        h.tag("LIST");
        h.u32(0);
        h.tag("movi");
        Write(h.data.data(), h.size());
        segmentList_ = pos_ + 12;
        pos_ += h.size();
    }

    void CloseSegment() {
        Seek(pos_);
        const uint64_t base = segmentList_ + 8;  // the 'movi' tag
        const uint32_t count = static_cast<uint32_t>(entries_.size());

        Bytes ix;
        ix.tag("ix00");
        ix.u32(24 + 8 * count);
        ix.u16(2);
        ix.u8(0);
        ix.u8(1);
        ix.u32(count);
        ix.u32(chunkId_);
        ix.u64(base);
        ix.u32(0);
        for (const Entry& entry : entries_) {
            ix.u32(static_cast<uint32_t>(entry.pos + 8 - base));
            ix.u32(entry.size | (entry.keyframe ? 0u : 0x80000000u));
        }
        const uint64_t indexPos = pos_;
        Write(ix.data.data(), ix.size());
        pos_ += ix.size();
        Patch32(segmentList_ + 4, static_cast<uint32_t>(pos_ - segmentList_ - 8));
        Seek(pos_);

        if (segment_ == 0) {
            Bytes idx;
            idx.tag("idx1");
            idx.u32(16 * count);
            for (const Entry& entry : entries_) {
                idx.u32(chunkId_);
                idx.u32(entry.keyframe ? 0x10 : 0);
                idx.u32(static_cast<uint32_t>(entry.pos - base));
                idx.u32(entry.size);
            }
            Write(idx.data.data(), idx.size());
            pos_ += idx.size();
        }
        Patch32(segmentRiff_ + 4, static_cast<uint32_t>(pos_ - segmentRiff_ - 8));

        Bytes slot;
        slot.u64(indexPos);
        slot.u32(static_cast<uint32_t>(ix.size()));
        slot.u32(count);
        Seek(superIndex_ + 16 * segment_);
        Write(slot.data.data(), slot.size());
        Patch32(superCount_, static_cast<uint32_t>(segment_ + 1));
        Patch32(avihFrames_, frames_);
        Patch32(strhLength_, frames_);
        Patch32(dmlhFrames_, frames_);
        Seek(pos_);
        entries_.clear();
    }

    HANDLE file_ = nullptr;
    ULONGLONG segmentBytes_;
    DWORD chunkId_;
    uint64_t pos_ = 0;
    uint64_t segmentRiff_ = 0;
    uint64_t segmentList_ = 0;
    size_t segment_ = 0;
    uint32_t frames_ = 0;
    uint64_t avihFrames_ = 0;
    uint64_t strhLength_ = 0;
    uint64_t dmlhFrames_ = 0;
    uint64_t superCount_ = 0;
    uint64_t superIndex_ = 0;
    std::vector<Entry> entries_;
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
              bool monochrome = false, ULONGLONG segmentBytes = kAviSegmentBytes)
        : width_(frame.xres), height_(frame.yres), rowBytes_(ValidateFrame(frame)),
          monochrome_(monochrome && !lagarith) {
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

        bitmap_.biSize = sizeof(bitmap_);
        bitmap_.biWidth = width_;
        bitmap_.biHeight = height_;
        bitmap_.biPlanes = 1;
        bitmap_.biBitCount = monochrome_ ? 8 : 32;
        bitmap_.biCompression = BI_RGB;
        bitmap_.biSizeImage = static_cast<DWORD>(frameBytes);
        if (monochrome_) bitmap_.biClrUsed = 256;

        AviContainer::Stream stream;
        stream.width = width_;
        stream.height = height_;
        stream.scale = static_cast<DWORD>(std::max(frame.frame_rate_D, 1));
        stream.rate = static_cast<DWORD>(std::max(frame.frame_rate_N, 1));
        stream.suggestedBuffer = static_cast<DWORD>(frameBytes);
        if (lagarith) {
            OpenCodec(codecState);
            stream.handler = kLagarithFourCC;
            stream.chunkId = mmioFOURCC('0', '0', 'd', 'c');
            stream.format = outputFormat_;
            stream.suggestedBuffer = static_cast<DWORD>(compressed_.size());
        } else {
            stream.handler = mmioFOURCC('D', 'I', 'B', ' ');
            stream.chunkId = mmioFOURCC('0', '0', 'd', 'b');
            const auto* header = reinterpret_cast<const uint8_t*>(&bitmap_);
            stream.format.assign(header, header + sizeof(bitmap_));
            if (monochrome_) {
                for (int level = 0; level < 256; ++level) {
                    const auto value = static_cast<uint8_t>(level);
                    stream.format.insert(stream.format.end(), {value, value, value, 0});
                }
            }
        }
        try {
            container_ = std::make_unique<AviContainer>(path, stream, segmentBytes);
        } catch (...) {
            CloseCodec();
            throw;
        }
    }

    ~AviWriter() override {
        try { Finish(); } catch (...) {}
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
        if (!container_) throw std::runtime_error("The AVI file is already closed.");

        if (!codec_) {
            container_->WriteFrame(buffer_.data(), buffer_.size(), true);
            return;
        }
        auto* output = reinterpret_cast<BITMAPINFOHEADER*>(outputFormat_.data());
        DWORD chunkId = 0;
        DWORD flags = 0;
        const DWORD result = ICCompress(codec_, ICCOMPRESS_KEYFRAME, output, compressed_.data(),
                                        &bitmap_, buffer_.data(), &chunkId, &flags, frameIndex_, 0,
                                        quality_, nullptr, nullptr);
        if (result != ICERR_OK || output->biSizeImage == 0 || output->biSizeImage > compressed_.size()) {
            throw std::runtime_error("The Lagarith encoder could not compress a video frame.");
        }
        container_->WriteFrame(compressed_.data(), output->biSizeImage, true);
        ++frameIndex_;
    }

    void Finish() override {
        const std::unique_ptr<AviContainer> container = std::move(container_);
        try {
            if (container) container->Close();
        } catch (...) {
            CloseCodec();
            throw;
        }
        CloseCodec();
    }

private:
    // Compresses with the Lagarith VFW codec directly, using the saved codec settings.
    void OpenCodec(const std::vector<uint8_t>& state) {
        codec_ = ICOpen(ICTYPE_VIDEO, kLagarithFourCC, ICMODE_COMPRESS);
        if (!codec_) {
            throw std::runtime_error(
                "Lagarith encoder is unavailable. Install the 64-bit Lagarith VFW codec.");
        }
        try {
            if (!state.empty()) {
                std::vector<uint8_t> settings = state;
                if (ICSetState(codec_, settings.data(), static_cast<DWORD>(settings.size())) < 0) {
                    throw std::runtime_error("The Lagarith settings could not be applied.");
                }
            }
            const DWORD formatSize = ICCompressGetFormatSize(codec_, &bitmap_);
            if (formatSize < sizeof(BITMAPINFOHEADER) || formatSize > 64 * 1024) {
                throw std::runtime_error("The Lagarith encoder did not accept the video format.");
            }
            outputFormat_.assign(formatSize, 0);
            auto* output = reinterpret_cast<BITMAPINFOHEADER*>(outputFormat_.data());
            if (ICCompressGetFormat(codec_, &bitmap_, output) != ICERR_OK ||
                ICCompressBegin(codec_, &bitmap_, output) != ICERR_OK) {
                throw std::runtime_error("The Lagarith encoder could not start.");
            }
            compressing_ = true;
            const DWORD maxBytes = ICCompressGetSize(codec_, &bitmap_, output);
            if (maxBytes == 0 || maxBytes > static_cast<DWORD>(LONG_MAX)) {
                throw std::runtime_error("The Lagarith encoder reported an invalid frame size.");
            }
            compressed_.resize(maxBytes);
            DWORD quality = 0;
            ICSendMessage(codec_, ICM_GETDEFAULTQUALITY, reinterpret_cast<DWORD_PTR>(&quality),
                          sizeof(quality));
            quality_ = quality ? quality : 10000;
        } catch (...) {
            CloseCodec();
            throw;
        }
    }

    void CloseCodec() {
        if (!codec_) return;
        if (compressing_) ICCompressEnd(codec_);
        compressing_ = false;
        ICClose(codec_);
        codec_ = nullptr;
    }

    void EnsureMatchingFrame(const NDIlib_video_frame_v2_t& frame) const {
        ValidateFrame(frame);
        if (frame.xres != width_ || frame.yres != height_) {
            throw std::runtime_error("The NDI video size changed during recording.");
        }
    }

    int width_;
    int height_;
    size_t rowBytes_;
    size_t outputRowBytes_ = 0;
    BITMAPINFOHEADER bitmap_{};
    std::vector<uint8_t> buffer_;
    bool monochrome_ = false;
    HIC codec_ = nullptr;
    bool compressing_ = false;
    DWORD quality_ = 10000;
    std::vector<uint8_t> outputFormat_;
    std::vector<uint8_t> compressed_;
    LONG frameIndex_ = 0;
    std::unique_ptr<AviContainer> container_;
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
    Mp4Writer(const std::wstring& path, const NDIlib_video_frame_v2_t& frame,
              std::optional<UINT32> bitrate = std::nullopt, bool variableBitrate = false, bool hevc = false)
        : width_(frame.xres), height_(frame.yres), rowBytes_(ValidateFrame(frame)) {
        if (static_cast<size_t>(height_) > std::numeric_limits<DWORD>::max() / rowBytes_) {
            throw std::runtime_error("The video frame is too large to write.");
        }

        frameRateN_ = static_cast<UINT32>(std::max(frame.frame_rate_N, 1));
        frameRateD_ = static_cast<UINT32>(std::max(frame.frame_rate_D, 1));

        CheckHResult(MFStartup(MF_VERSION), L"Starting Media Foundation");
        mfStarted_ = true;
        try {
            ComPtr<IMFByteStream> output;
            CheckHResult(MFCreateFile(MF_ACCESSMODE_WRITE, MF_OPENMODE_FAIL_IF_EXIST,
                                     MF_FILEFLAGS_NONE, path.c_str(), &output),
                         L"Creating MP4 file");
            CheckHResult(MFCreateSinkWriterFromURL(path.c_str(), output.Get(), nullptr, &sinkWriter_),
                         L"Creating MP4 writer");

            ComPtr<IMFMediaType> outputType;
            CheckHResult(MFCreateMediaType(&outputType), L"Creating MP4 output type");
            CheckHResult(outputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video),
                         L"Setting MP4 media type");
            CheckHResult(outputType->SetGUID(MF_MT_SUBTYPE, hevc ? MFVideoFormat_HEVC : MFVideoFormat_H264),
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
            CheckHResult(sinkWriter_->SetInputMediaType(streamIndex_, inputType.Get(), nullptr),
                         L"Configuring MP4 video input");
            if (bitrate.has_value()) {
                ApplyRateControl(sinkWriter_.Get(), streamIndex_, *bitrate, variableBitrate);
            }
            CheckHResult(sinkWriter_->BeginWriting(), L"Starting MP4 recording");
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

// Records only the region of interest. The region must lie inside the frame.
class CropWriter final : public VideoWriter {
public:
    CropWriter(std::unique_ptr<VideoWriter> writer, RegionOfInterest roi)
        : writer_(std::move(writer)), roi_(roi) {}

    void Write(const NDIlib_video_frame_v2_t& frame) override {
        ValidateFrame(frame);
        if (roi_.x + roi_.width > frame.xres || roi_.y + roi_.height > frame.yres) {
            throw std::runtime_error("The NDI video size changed during recording.");
        }
        const size_t rowBytes = static_cast<size_t>(roi_.width) * 4;
        pixels_.resize(rowBytes * static_cast<size_t>(roi_.height));
        for (int y = 0; y < roi_.height; ++y) {
            std::copy_n(frame.p_data + static_cast<size_t>(roi_.y + y) * VideoStride(frame) +
                            static_cast<size_t>(roi_.x) * 4,
                        rowBytes, pixels_.data() + static_cast<size_t>(y) * rowBytes);
        }
        auto cropped = frame;
        cropped.xres = roi_.width;
        cropped.yres = roi_.height;
        cropped.line_stride_in_bytes = static_cast<int>(rowBytes);
        cropped.p_data = pixels_.data();
        writer_->Write(cropped);
    }

    void Finish() override {
        writer_->Finish();
    }

private:
    std::unique_ptr<VideoWriter> writer_;
    RegionOfInterest roi_;
    std::vector<uint8_t> pixels_;
};

// Clips the region to the frame and rounds it to even values, as the video encoders require.
RegionOfInterest FitRegionOfInterest(RegionOfInterest roi, int frameWidth, int frameHeight) {
    roi.x = std::clamp(roi.x, 0, std::max(frameWidth - 1, 0)) & ~1;
    roi.y = std::clamp(roi.y, 0, std::max(frameHeight - 1, 0)) & ~1;
    roi.width = std::min(roi.width, frameWidth - roi.x) & ~1;
    roi.height = std::min(roi.height, frameHeight - roi.y) & ~1;
    if (roi.width < 16 || roi.height < 16) {
        throw std::runtime_error("The region of interest must be at least 16 x 16 pixels inside the video.");
    }
    return roi;
}

std::unique_ptr<VideoWriter> CreateWriter(const RecordingOptions& options,
                                         const NDIlib_video_frame_v2_t& firstFrame) {
    auto outputFrame = firstFrame;
    if (options.frameRate) {
        outputFrame.frame_rate_N = options.frameRate->numerator;
        outputFrame.frame_rate_D = options.frameRate->denominator;
    }
    std::optional<RegionOfInterest> roi;
    if (options.roi) {
        roi = FitRegionOfInterest(*options.roi, firstFrame.xres, firstFrame.yres);
        if (roi->x == 0 && roi->y == 0 && roi->width == firstFrame.xres && roi->height == firstFrame.yres) {
            roi.reset();
        } else {
            outputFrame.xres = roi->width;
            outputFrame.yres = roi->height;
            outputFrame.line_stride_in_bytes = roi->width * 4;
        }
    }
    std::unique_ptr<VideoWriter> writer;
    if (options.format == RecordingFormat::UncompressedAvi) {
        writer = std::make_unique<AviWriter>(options.path, outputFrame, false,
                                             options.codecState, options.monochrome);
    } else if (options.format == RecordingFormat::LagarithAvi) {
        writer = std::make_unique<AviWriter>(options.path, outputFrame, true, options.codecState);
    } else {
        writer = std::make_unique<Mp4Writer>(options.path, outputFrame, options.bitrate, options.variableBitrate,
                                             options.format == RecordingFormat::HevcMp4);
    }
    if (options.monochrome && options.format != RecordingFormat::UncompressedAvi) {
        writer = std::make_unique<GreenToGrayWriter>(std::move(writer));
    }
    if (roi) {
        writer = std::make_unique<CropWriter>(std::move(writer), *roi);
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
            Finish(received, Tolerance(*frame));
            previous_ = std::move(frame);
        }
        last_ = received;
    }

    // `tolerance` lets a frame that arrives slightly after an output tick still serve that tick.
    void Finish(std::chrono::steady_clock::time_point end,
                std::chrono::nanoseconds tolerance = std::chrono::nanoseconds::zero()) {
        if (!previous_) return;
        const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(end - first_).count() -
            tolerance.count();
        while (NextFrameTime() < elapsed) WritePrevious();
    }

private:
    // When thinning a source, capture jitter of a fraction of a source frame must not move an
    // output tick to the neighbouring source frame, so allow half a source frame period.
    std::chrono::nanoseconds Tolerance(const CameraFrame& frame) const {
        if (frame.rateN <= 0 || frame.rateD <= 0) return std::chrono::nanoseconds::zero();
        const int64_t sourcePeriod = FrameTime(1, frame.rateN, frame.rateD, 1'000'000'000);
        const int64_t targetPeriod = FrameTime(1, rate_.numerator, rate_.denominator, 1'000'000'000);
        return std::chrono::nanoseconds(sourcePeriod < targetPeriod ? sourcePeriod / 2 : 0);
    }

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

// Places frames on a steady timeline using the sender's timestamps, so network and queue jitter
// do not change which source frame lands on an output tick. Frames without a usable sender
// timestamp fall back to their arrival time.
class CaptureClock {
public:
    std::chrono::steady_clock::time_point Map(const CameraFrame& frame,
                                              std::chrono::steady_clock::time_point received) {
        auto time = received;
        if (frame.sourceTime != NDIlib_recv_timestamp_undefined) {
            if (!hasBase_) {
                hasBase_ = true;
                baseSource_ = frame.sourceTime;
                baseReceived_ = received;
            }
            time = baseReceived_ + std::chrono::nanoseconds((frame.sourceTime - baseSource_) * 100);
        }
        if (time < last_) time = last_;
        last_ = time;
        return time;
    }

private:
    bool hasBase_ = false;
    int64_t baseSource_ = 0;
    std::chrono::steady_clock::time_point baseReceived_{};
    std::chrono::steady_clock::time_point last_{};
};

bool WriteQueuedFrames(CameraQueue& queue, const RecordingOptions& options) {
    ComApartment apartment;
    std::unique_ptr<VideoWriter> writer;
    std::optional<FrameRateConverter> converter;
    CaptureClock clock;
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
        if (converter) converter->Write(cameraFrame, clock.Map(*cameraFrame, queued.received));
        else writer->Write(frame);
        if (!g_recordStart.load()) g_recordStart.store(GetTickCount64());
    }
    if (g_recordStart.load() && !g_recordEnd.load()) g_recordEnd.store(GetTickCount64());
    if (converter) converter->Finish(stopped);
    if (writer) writer->Finish();
    if (!captureError.empty()) throw std::runtime_error(captureError);
    return writer != nullptr;
}

std::string WideToUtf8(const std::wstring& value);

// NDI reports a running total of dropped frames. Returns true when the total grew.
bool UpdateDroppedFrames(uint64_t reportedTotal) {
    if (reportedTotal <= g_droppedFrames.load()) return false;
    g_droppedFrames.store(reportedTotal);
    return true;
}

std::wstring DroppedFramesStatusText(uint64_t count) {
    return L"Recording video... " + std::to_wstring(count) + L" frame(s) dropped by NDI.";
}

// The drop report sits beside the video and shares its name: video.mp4 -> video.txt.
std::wstring DropReportPath(const std::wstring& videoPath) {
    const auto dot = videoPath.find_last_of(L'.');
    const auto slash = videoPath.find_last_of(L"\\/");
    const bool hasExtension = dot != std::wstring::npos && (slash == std::wstring::npos || dot > slash);
    return (hasExtension ? videoPath.substr(0, dot) : videoPath) + L".txt";
}

std::wstring DropReportText(const std::wstring& videoPath, const std::wstring& source,
                            uint64_t dropped, ULONGLONG durationMs, const std::string& error) {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t when[32]{};
    swprintf_s(when, L"%04u-%02u-%02u %02u:%02u:%02u", static_cast<unsigned>(now.wYear),
               static_cast<unsigned>(now.wMonth), static_cast<unsigned>(now.wDay),
               static_cast<unsigned>(now.wHour), static_cast<unsigned>(now.wMinute),
               static_cast<unsigned>(now.wSecond));
    const ULONGLONG seconds = durationMs / 1000;
    wchar_t duration[32]{};
    swprintf_s(duration, L"%02llu:%02llu:%02llu", seconds / 3600, (seconds / 60) % 60, seconds % 60);
    std::wstring text = L"NDI-Recorder dropped frame report\r\n";
    text += L"Video file: " + videoPath + L"\r\n";
    text += L"NDI source: " + source + L"\r\n";
    text += L"Report written: " + std::wstring(when) + L"\r\n";
    text += L"Recording time: " + std::wstring(duration) + L"\r\n";
    text += L"Video frames dropped by the NDI receiver: " + std::to_wstring(dropped) + L"\r\n";
    if (!error.empty()) {
        text += L"Recording ended with an error: " + std::wstring(error.begin(), error.end()) + L"\r\n";
    }
    text += L"Recording continued after the drops. The saved video has gaps where frames were lost; "
            L"with a fixed Record FPS the previous frame is repeated to keep the real-time duration.\r\n";
    return text;
}

bool WriteDropReport(const std::wstring& reportPath, const std::wstring& text) {
    std::ofstream file(reportPath, std::ios::binary | std::ios::trunc);
    if (!file) return false;
    const std::string utf8 = WideToUtf8(text);
    file.write("\xEF\xBB\xBF", 3);
    file.write(utf8.data(), static_cast<std::streamsize>(utf8.size()));
    return static_cast<bool>(file);
}

void PostRecordingResult(const std::string& error, bool wroteFrames, uint64_t dropped = 0,
                         const std::wstring& dropNote = {}) {
    std::wstring dropText;
    if (dropped > 0) {
        dropText = L" " + std::to_wstring(dropped) + L" frame(s) dropped by NDI." + dropNote;
    }
    if (!error.empty()) {
        PostStatus(L"Recording failed: " + std::wstring(error.begin(), error.end()) + dropText);
    } else if (wroteFrames) {
        PostStatus(L"Recording saved." + dropText);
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
                auto copy = CopyCameraFrame(frame.p_data, VideoStride(frame),
                    frame.xres, frame.yres, 32, frame.frame_rate_N, frame.frame_rate_D);
                copy->sourceTime = frame.timestamp;
                QueueFrame(queue, std::move(copy));
            } else if (frameType == NDIlib_frame_type_error) {
                throw std::runtime_error("The NDI connection was lost.");
            }
            NDIlib_recv_performance_t dropped{};
            NDIlib_recv_get_performance(receiver.get(), nullptr, &dropped);
            // Dropped frames are counted and reported but do not stop the recording.
            if (dropped.video_frames > 0 &&
                UpdateDroppedFrames(static_cast<uint64_t>(dropped.video_frames))) {
                PostStatus(DroppedFramesStatusText(g_droppedFrames.load()));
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
    const uint64_t dropped = g_droppedFrames.load();
    std::wstring dropNote;
    if (dropped > 0 && wroteFrames) {
        const std::wstring reportPath = DropReportPath(options.path);
        const ULONGLONG start = g_recordStart.load();
        const ULONGLONG end = g_recordEnd.load();
        const bool written = WriteDropReport(reportPath,
            DropReportText(options.path, options.source.name, dropped,
                           start && end > start ? end - start : 0, writerError));
        dropNote = written ? L" Report: " + reportPath.substr(reportPath.find_last_of(L"\\/") + 1)
                           : L" The drop report could not be saved.";
    }
    PostRecordingResult(writerError, wroteFrames, dropped, dropNote);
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

PreviewView ClampPreviewView(PreviewView view, const RECT& area, int frameWidth, int frameHeight,
                             double maxZoom = kMaxPreviewZoom) {
    view.zoom = std::clamp(view.zoom, 1.0, maxZoom);
    const RECT fit = FitPreviewImage(area, frameWidth, frameHeight);
    const double maxPanX = std::max(0.0, ((fit.right - fit.left) * view.zoom - area.right) / 2.0);
    const double maxPanY = std::max(0.0, ((fit.bottom - fit.top) * view.zoom - area.bottom) / 2.0);
    view.panX = std::clamp(view.panX, -maxPanX, maxPanX);
    view.panY = std::clamp(view.panY, -maxPanY, maxPanY);
    return view;
}

RECT PreviewImageRect(const RECT& area, int frameWidth, int frameHeight,
                      const PreviewView& view = {}, double maxZoom = kMaxPreviewZoom) {
    if (frameWidth <= 0 || frameHeight <= 0) return {};
    const PreviewView clamped = ClampPreviewView(view, area, frameWidth, frameHeight, maxZoom);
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
    if (message == WM_LBUTTONDOWN && !g_recording &&
        (g_drawingRoi || (g_drawingPrivacyMask && g_privacyMasks.size() < kMaxPrivacyMasks))) {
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
            SetStatus(g_drawingRoi ? L"Wait for a live preview, then drag inside the video to draw the ROI."
                                   : L"Wait for a live preview, then drag inside the video to draw a mask.");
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
                if (g_drawingRoi) {
                    const RegionOfInterest roi{
                        static_cast<int>(std::lround(mask.left * frame->sourceWidth)) & ~1,
                        static_cast<int>(std::lround(mask.top * frame->sourceHeight)) & ~1,
                        static_cast<int>(std::lround((mask.right - mask.left) * frame->sourceWidth)) & ~1,
                        static_cast<int>(std::lround((mask.bottom - mask.top) * frame->sourceHeight)) & ~1};
                    if (roi.width >= 16 && roi.height >= 16) {
                        SetRegionOfInterest(roi);
                        g_drawingRoi = false;
                        SetStatus(L"Region of interest set. Only this area will be recorded.");
                    } else {
                        SetStatus(L"ROI is too small. Drag a rectangle of at least 16 x 16 pixels.");
                    }
                } else if ((mask.right - mask.left) * frame->width >= 4 &&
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
                if (const auto roi = ActiveRegionOfInterest();
                    roi && frame->sourceWidth > 0 && frame->sourceHeight > 0) {
                    const PrivacyMask roiArea{
                        static_cast<double>(roi->x) / frame->sourceWidth,
                        static_cast<double>(roi->y) / frame->sourceHeight,
                        std::min(1.0, static_cast<double>(roi->x + roi->width) / frame->sourceWidth),
                        std::min(1.0, static_cast<double>(roi->y + roi->height) / frame->sourceHeight)};
                    const RECT rectangle = PrivacyMaskRect(roiArea, image);
                    const HPEN pen = CreatePen(PS_SOLID, 2, RGB(102, 187, 106));
                    const HGDIOBJ oldPen = SelectObject(dc, pen);
                    const HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
                    Rectangle(dc, rectangle.left, rectangle.top, rectangle.right, rectangle.bottom);
                    SelectObject(dc, oldBrush);
                    SelectObject(dc, oldPen);
                    DeleteObject(pen);
                    SetTextColor(dc, RGB(102, 187, 106));
                    RECT text{rectangle.left + 4, rectangle.top + 2, rectangle.right, rectangle.bottom};
                    DrawTextW(dc, L"ROI", -1, &text, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOCLIP);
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
    SyncCalibrationSource();
}

bool IsAviFormatIndex(LRESULT format) {
    return format == kFormatAvi || format == kFormatLagarith;
}

bool HevcEncoderAvailable() {
    MFT_REGISTER_TYPE_INFO output{MFMediaType_Video, MFVideoFormat_HEVC};
    IMFActivate** encoders = nullptr;
    UINT32 count = 0;
    if (FAILED(MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER, MFT_ENUM_FLAG_ALL, nullptr, &output, &encoders, &count))) {
        return false;
    }
    for (UINT32 i = 0; i < count; ++i) encoders[i]->Release();
    CoTaskMemFree(encoders);
    return count > 0;
}

// Reads the region of interest fields. All empty means the full frame; otherwise all four are required.
std::optional<RegionOfInterest> ReadRegionOfInterest() {
    int values[4]{};
    int filled = 0;
    for (int i = 0; i < 4; ++i) {
        if (!g_roiControls[i]) return std::nullopt;
        const std::wstring text = TrimText(ControlText(g_roiControls[i]));
        if (text.empty()) continue;
        if (text.size() > 5 || !std::all_of(text.begin(), text.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; })) {
            throw std::runtime_error("Enter the region of interest X, Y, width and height in pixels.");
        }
        values[i] = std::stoi(text);
        ++filled;
    }
    if (filled == 0) return std::nullopt;
    if (filled != 4 || values[2] < 16 || values[3] < 16) {
        throw std::runtime_error("Enter all four region of interest values; width and height must be at least 16 pixels.");
    }
    return RegionOfInterest{values[0], values[1], values[2], values[3]};
}

std::optional<RegionOfInterest> ActiveRegionOfInterest() {
    if (!g_developerMode) return std::nullopt;
    try {
        return ReadRegionOfInterest();
    } catch (...) {
        return std::nullopt;
    }
}

void SetRegionOfInterest(const std::optional<RegionOfInterest>& roi) {
    const int values[4] = {roi ? roi->x : 0, roi ? roi->y : 0, roi ? roi->width : 0, roi ? roi->height : 0};
    for (int i = 0; i < 4; ++i) {
        SetWindowTextW(g_roiControls[i], roi ? std::to_wstring(values[i]).c_str() : L"");
    }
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

// Returns the user's part of a file name, without extension, the _ddmmyy_HHMM time stamp
// and any _N suffix added for an existing file. Empty names fall back to "Rec".
std::wstring RecordingNamePrefix(std::wstring name) {
    const auto dot = name.find_last_of(L'.');
    if (dot != std::wstring::npos) name.resize(dot);
    const auto digitsBefore = [&](size_t end, size_t count) {
        if (end < count + 1 || name[end - count - 1] != L'_') return false;
        for (size_t i = end - count; i < end; ++i) {
            if (!iswdigit(name[i])) return false;
        }
        return true;
    };
    const auto stripStamp = [&]() {
        const size_t n = name.size();
        if (digitsBefore(n, 4) && digitsBefore(n - 5, 6)) {
            name.resize(n - 12);
            return true;
        }
        return false;
    };
    if (!stripStamp()) {
        const auto underscore = name.find_last_of(L'_');
        if (underscore != std::wstring::npos && underscore + 1 < name.size() &&
            std::all_of(name.begin() + static_cast<std::ptrdiff_t>(underscore) + 1, name.end(),
                        [](wchar_t c) { return iswdigit(c) != 0; })) {
            const std::wstring saved = name;
            name.resize(underscore);
            if (!stripStamp()) name = saved;
        }
    }
    while (!name.empty() && (name.back() == L'_' || name.back() == L' ')) name.pop_back();
    return name.empty() ? L"Rec" : name;
}

std::wstring GenerateRecordingFileName(const std::wstring& prefix = L"Rec") {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t stamp[32]{};
    swprintf_s(stamp, L"_%02u%02u%02u_%02u%02u", static_cast<unsigned>(now.wDay),
               static_cast<unsigned>(now.wMonth), static_cast<unsigned>(now.wYear % 100),
               static_cast<unsigned>(now.wHour), static_cast<unsigned>(now.wMinute));
    return prefix + stamp;
}

std::optional<DWORD> OutputPathAttributes(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES) return attributes;
    const DWORD error = GetLastError();
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return std::nullopt;
    throw std::runtime_error("Could not check the output path (Windows error " +
                             std::to_string(error) + ").");
}

std::wstring AvailableOutputPath(const std::wstring& path) {
    if (!OutputPathAttributes(path)) return path;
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

std::optional<ULONGLONG> RecordingFileSize() {
    if (!g_recording || !g_recordStart.load()) return std::nullopt;
    return FileSizeOf(g_recordingPath);
}

// Estimated write rate from the file's growth, available after 10 seconds of recording.
std::optional<double> RecordingBytesPerSecond(std::optional<ULONGLONG> size) {
    const ULONGLONG start = g_recordStart.load();
    if (!g_recording || g_stopRequested.load() || start == 0 || !size) return std::nullopt;
    const ULONGLONG elapsedMs = GetTickCount64() - start;
    if (elapsedMs < 10000) return std::nullopt;
    return static_cast<double>(*size) / (static_cast<double>(elapsedMs) / 1000.0);
}

struct DiskStatus {
    std::wstring root;
    std::optional<ULONGLONG> freeBytes;
    std::optional<ULONGLONG> totalBytes;
    DiskSpaceLevel level = DiskSpaceLevel::Unknown;
    std::optional<ULONGLONG> recordingBytes;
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
    status.recordingBytes = RecordingFileSize();
    status.bytesPerSecond = RecordingBytesPerSecond(status.recordingBytes);
    return status;
}

void ApplyUserRecordingSettings() {
    SendMessageW(g_formatControl, CB_SETCURSEL, kDefaultFormat, 0);
    SendMessageW(g_frameRateControl, CB_SETCURSEL, kDefaultFrameRate, 0);
    SendMessageW(g_colorControl, CB_SETCURSEL, kDefaultColor, 0);
    g_monochromePreview = true;
    g_otherFormatsOpen = false;
    g_otherFpsOpen = false;
    UpdatePathExtension();
    UpdateCompressionControls();
    UpdateFrameRateControls();
    InvalidateRect(g_previewControl, nullptr, FALSE);
}

void StartRecording() {
    g_drawingRoi = false;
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
        GenerateRecordingFileName(RecordingNamePrefix(
            folderEnd == std::wstring::npos ? path : path.substr(folderEnd + 1)));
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

    if (!g_developerMode) ApplyUserRecordingSettings();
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
        (selectedFormat == kFormatLagarith ? RecordingFormat::LagarithAvi :
         (selectedFormat == kFormatHevc ? RecordingFormat::HevcMp4 : RecordingFormat::H264Mp4));
    if (selectedFormat == kFormatHevc && !HevcEncoderAvailable()) {
        MessageBoxW(g_window, L"No H.265 (HEVC) encoder is installed. Install the HEVC Video Extensions "
                    L"from the Microsoft Store, or choose another format.",
                    L"H.265 unavailable", MB_OK | MB_ICONERROR);
        return;
    }
    if (g_developerMode) {
        try {
            options.roi = ReadRegionOfInterest();
        } catch (const std::exception& error) {
            const std::string message = error.what();
            MessageBoxW(g_window, std::wstring(message.begin(), message.end()).c_str(),
                        L"Region of interest", MB_OK | MB_ICONERROR);
            return;
        }
    }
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
    try {
        options.path = AvailableOutputPath(options.path);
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
    g_droppedFrames.store(0);
    g_activeDurationMs = g_developerMode ? kRecordingDurationsMs[g_durationSelection] : 0;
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
    SetStatus(L"Saving video... Wait until it is saved before starting a new recording.");
    EnableWindow(g_recordControl, FALSE);
    SetWindowTextW(g_recordControl, L"Saving video...");
    InvalidateRect(g_recordControl, nullptr, FALSE);
    InvalidateChrome();
    if (g_closing.load() && g_worker.joinable()) {
        g_worker.join();
    }
}

bool RecordingDurationReached(ULONGLONG start, ULONGLONG now, ULONGLONG duration) {
    return duration != 0 && start != 0 && now >= start && now - start >= duration;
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
        L"Auto stop:\tNo limit\n"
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

    g_otherFormatsOpen = false;
    g_otherFpsOpen = false;
    g_durationSelection = 0;
    SetWindowTextW(GetDlgItem(g_window, kDurationControl), L"Auto stop: No limit");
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
    if (g_window) LayoutControls(g_window);
    InvalidateChrome();
    SetStatus(L"Default settings restored.");
}

// ---------------------------------------------------------------------------
// Main window. An icon rail switches between pages; the header line and badge show
// the state. Buttons and cards are drawn by the application in a dark theme.

enum class Page { Record, Calibrate, Settings };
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

enum class ButtonKind { Normal, Primary, Ghost, Danger, Rail, Segment, Record, Check, SourcePicker, Accent };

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
    RECT histogram{};
    RECT calHint{};
    RECT calInstruction{};
    RECT calPoints{};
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

std::wstring FormatRecordingSize(std::optional<ULONGLONG> bytes) {
    if (!bytes) return L"N/A";
    if (*bytes < 1024) return std::to_wstring(*bytes) + L" B";
    const wchar_t* units[] = {L"KB", L"MB", L"GB", L"TB"};
    double size = static_cast<double>(*bytes) / 1024.0;
    size_t unit = 0;
    while (size >= 1024.0 && unit + 1 < std::size(units)) {
        size /= 1024.0;
        ++unit;
    }
    wchar_t text[64]{};
    swprintf_s(text, L"%.1f %s", size, units[unit]);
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
    static const wchar_t* const names[] = {L"MP4 (H.264)", L"AVI (uncompressed)", L"AVI (compressed Lagarith)",
                                           L"MP4 (H.265)"};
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

// ---------------------------------------------------------------------------
// Calibrate page: live gray video from the selected NDI source and control of the Magewell
// frame grabber's brightness and contrast, ported from Video Configuration Lite.

constexpr double kMaxCalibrateZoom = 40.0;
constexpr auto kFrameFreshness = std::chrono::seconds(3);
constexpr ULONGLONG kOutcomeShownMs = 6000;
constexpr COLORREF kPointOutline = RGB(0, 0, 0);
constexpr COLORREF kBlackPointColor = RGB(255, 167, 38);
constexpr COLORREF kWhitePointColor = RGB(50, 205, 50);
constexpr COLORREF kSelectedPixelColor = RGB(255, 255, 0);

enum class PickMode { None, Black, White };
enum class DeviceOp { Connect, Read, Apply, Calibrate };

struct DeviceResult {
    DeviceOp op = DeviceOp::Connect;
    bool ok = false;
    bool lost = false;
    bool cancelled = false;
    bool live = false;
    bool finished = false;
    grabber::VideoSettings settings;
    grabber::Measurement last;
    std::wstring message;
};

struct CalibrationSession {
    std::atomic<bool> stop{false};
    std::thread worker;
    std::mutex mutex;
    std::shared_ptr<const grabber::GrayFrame> frame;
    std::wstring error;
};

CalibrationSession g_calSession;
std::string g_calSourceName;
std::string g_calSourceAddress;
PreviewView g_calView;
bool g_calDragging = false;
bool g_calDragged = false;
POINT g_calDragStart{};
PreviewView g_calDragView;
PickMode g_pickMode = PickMode::None;
std::optional<POINT> g_selectedPixel;
std::optional<POINT> g_blackPoint;
std::optional<POINT> g_whitePoint;
bool g_manualReady = false;

// Only the device thread touches g_grabber; the UI thread starts one job at a time.
grabber::MagewellClient g_grabber;
bool g_grabberConnected = false;
bool g_connectAttempted = false;
bool g_deviceBusy = false;
bool g_deviceLocks = false;
std::thread g_deviceThread;
std::atomic<bool> g_calCancel{false};
bool g_calibrating = false;
std::wstring g_calOutcome;
bool g_calOutcomeOk = false;
ULONGLONG g_calOutcomeAt = 0;
int g_calBrightness = grabber::kDefaultBrightness;
int g_calContrast = grabber::kDefaultContrast;
int g_lastBrightness = grabber::kDefaultBrightness;
int g_lastContrast = grabber::kDefaultContrast;
bool g_updatingCal = false;

void UpdateCalibrationControls();

// --- Slider: a dark-themed horizontal track with a blue thumb.

struct SliderState {
    int minimum = 0;
    int maximum = 100;
    int value = 0;
    bool dragging = false;
};
std::unordered_map<HWND, SliderState> g_sliders;

int SliderValue(HWND slider) {
    const auto found = g_sliders.find(slider);
    return found == g_sliders.end() ? 0 : found->second.value;
}

void SliderSet(HWND slider, int value, bool notify) {
    const auto found = g_sliders.find(slider);
    if (found == g_sliders.end()) return;
    SliderState& state = found->second;
    value = std::clamp(value, state.minimum, state.maximum);
    if (value == state.value) return;
    state.value = value;
    InvalidateRect(slider, nullptr, FALSE);
    if (notify) {
        SendMessageW(GetParent(slider), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(slider), kSliderChanged),
                     reinterpret_cast<LPARAM>(slider));
    }
}

LRESULT CALLBACK SliderProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    const auto found = g_sliders.find(window);
    if (found == g_sliders.end()) return DefWindowProcW(window, message, wParam, lParam);
    SliderState& state = found->second;
    const auto fromX = [&](int x) {
        RECT client{};
        GetClientRect(window, &client);
        const double span = std::max(1, static_cast<int>(client.right) - 12);
        const double fraction = std::clamp((x - 6) / span, 0.0, 1.0);
        return state.minimum + static_cast<int>(std::lround(fraction * (state.maximum - state.minimum)));
    };
    switch (message) {
    case WM_ERASEBKGND:
        return 1;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(window, &paint);
        RECT client{};
        GetClientRect(window, &client);
        FillColor(dc, client, kCardColor);
        const bool enabled = IsWindowEnabled(window) != FALSE;
        const int middle = client.bottom / 2;
        FillColor(dc, {6, middle - 2, client.right - 6, middle + 1}, enabled ? RGB(221, 221, 221) : RGB(70, 70, 70));
        const int range = std::max(1, state.maximum - state.minimum);
        const int x = 6 + static_cast<int>(static_cast<int64_t>(state.value - state.minimum) *
                                           (client.right - 12) / range);
        const RECT thumb{x - 5, middle - 10, x + 5, middle + 10};
        FillColor(dc, thumb, enabled ? RGB(0, 120, 215) : RGB(85, 85, 85));
        if (enabled && GetFocus() == window) FrameColor(dc, thumb, kCyanColor);
        EndPaint(window, &paint);
        return 0;
    }
    case WM_LBUTTONDOWN:
        if (!IsWindowEnabled(window)) return 0;
        SetFocus(window);
        SetCapture(window);
        state.dragging = true;
        SliderSet(window, fromX(static_cast<short>(LOWORD(lParam))), true);
        return 0;
    case WM_MOUSEMOVE:
        if (state.dragging) SliderSet(window, fromX(static_cast<short>(LOWORD(lParam))), true);
        return 0;
    case WM_LBUTTONUP:
        if (state.dragging) {
            state.dragging = false;
            ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED:
        state.dragging = false;
        return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    case WM_KEYDOWN: {
        int step = 0;
        switch (wParam) {
        case VK_LEFT: case VK_DOWN: step = -1; break;
        case VK_RIGHT: case VK_UP: step = 1; break;
        case VK_PRIOR: step = 10; break;
        case VK_NEXT: step = -10; break;
        case VK_HOME: SliderSet(window, state.minimum, true); return 0;
        case VK_END: SliderSet(window, state.maximum, true); return 0;
        default: break;
        }
        if (step) SliderSet(window, state.value + step, true);
        return 0;
    }
    default:
        break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

HMENU ControlId(int id);

HWND CreateSlider(HWND window, int id, int minimum, int maximum, int value) {
    const HWND slider = CreateWindowW(kSliderClass, L"", WS_CHILD | WS_TABSTOP, 0, 0, 0, 0, window,
                                      ControlId(id), GetModuleHandleW(nullptr), nullptr);
    g_sliders[slider] = SliderState{minimum, maximum, value, false};
    g_pageControls.push_back(slider);
    return slider;
}

// --- Gray video receiver: runs only while the Calibrate page is open.

void CalibrationReceive(NdiSource source, CalibrationSession* session) {
    try {
        NDIlib_recv_create_v3_t settings;
        settings.source_to_connect_to = NDIlib_source_t(source.ndiName.c_str(), source.address.c_str());
        settings.color_format = NDIlib_recv_color_format_UYVY_BGRA;
        settings.bandwidth = NDIlib_recv_bandwidth_highest;
        settings.allow_video_fields = false;
        settings.p_ndi_recv_name = APP_NAME_A " Calibration";
        std::unique_ptr<NDIlib_recv_instance_type, ReceiverDeleter> receiver(NDIlib_recv_create_v3(&settings));
        if (!receiver) throw std::runtime_error("Could not create the calibration video receiver.");
        auto lastUpdate = std::chrono::steady_clock::time_point{};
        while (!session->stop.load()) {
            NDIlib_video_frame_v2_t frame{};
            const auto frameType = NDIlib_recv_capture_v3(receiver.get(), &frame, nullptr, nullptr, 250);
            if (frameType == NDIlib_frame_type_video) {
                VideoFrameGuard guard{receiver.get(), &frame};
                const auto now = std::chrono::steady_clock::now();
                if (now - lastUpdate < std::chrono::milliseconds(66)) continue;
                if (frame.FourCC != NDIlib_FourCC_video_type_UYVY) {
                    throw std::runtime_error("Unsupported NDI frame format; UYVY is required for measurement.");
                }
                const int stride = frame.line_stride_in_bytes == 0 ? frame.xres * 2 : frame.line_stride_in_bytes;
                auto gray = grabber::ExtractUyvy(frame.p_data, static_cast<size_t>(std::max(stride, 0)) *
                                                 static_cast<size_t>(std::max(frame.yres, 0)),
                                                 frame.xres, frame.yres, stride);
                gray->received = now;
                {
                    std::lock_guard<std::mutex> lock(session->mutex);
                    session->frame = std::move(gray);
                    session->error.clear();
                }
                lastUpdate = now;
            } else if (frameType == NDIlib_frame_type_error) {
                throw std::runtime_error("The video connection was lost.");
            }
        }
    } catch (const std::exception& error) {
        const std::wstring message = Utf8ToWide(error.what());
        std::lock_guard<std::mutex> lock(session->mutex);
        session->frame.reset();
        session->error = message;
    } catch (...) {
        std::lock_guard<std::mutex> lock(session->mutex);
        session->frame.reset();
        session->error = L"Video failed with an unexpected error.";
    }
}

void StopCalibrationReceiver() {
    g_calSession.stop.store(true);
    if (g_calSession.worker.joinable()) g_calSession.worker.join();
    {
        std::lock_guard<std::mutex> lock(g_calSession.mutex);
        g_calSession.frame.reset();
        g_calSession.error.clear();
    }
    g_calSourceName.clear();
    g_calSourceAddress.clear();
}

void ClearCalibrationPoints() {
    g_selectedPixel.reset();
    g_blackPoint.reset();
    g_whitePoint.reset();
    g_pickMode = PickMode::None;
    g_manualReady = false;
}

// Keeps the receiver on the selected source while the Calibrate page is shown.
void SyncCalibrationSource() {
    if (g_page != Page::Calibrate) return;
    const NdiSource* source = SelectedSource();
    if (!source) {
        if (g_calSession.worker.joinable()) {
            StopCalibrationReceiver();
            ClearCalibrationPoints();
        }
    } else if (!g_calSession.worker.joinable() || g_calSourceName != source->ndiName ||
               g_calSourceAddress != source->address) {
        StopCalibrationReceiver();
        ClearCalibrationPoints();
        g_calView = {};
        g_calSourceName = source->ndiName;
        g_calSourceAddress = source->address;
        g_calSession.stop.store(false);
        try {
            g_calSession.worker = std::thread(CalibrationReceive, *source, &g_calSession);
        } catch (const std::exception& error) {
            std::lock_guard<std::mutex> lock(g_calSession.mutex);
            g_calSession.error = L"Could not start video: " + Utf8ToWide(error.what());
        }
    }
    if (g_calPreviewControl) InvalidateRect(g_calPreviewControl, nullptr, FALSE);
    InvalidateChrome();
}

std::shared_ptr<const grabber::GrayFrame> CurrentCalibrationFrame() {
    std::lock_guard<std::mutex> lock(g_calSession.mutex);
    return g_calSession.frame;
}

std::shared_ptr<const grabber::GrayFrame> FreshCalibrationFrame(
    std::chrono::milliseconds maxAge = std::chrono::duration_cast<std::chrono::milliseconds>(kFrameFreshness)) {
    auto frame = CurrentCalibrationFrame();
    if (frame && std::chrono::steady_clock::now() - frame->received > maxAge) frame.reset();
    return frame;
}

std::optional<int> CalibrationValueAt(const std::optional<POINT>& point) {
    const auto frame = FreshCalibrationFrame();
    if (!frame || !point || point->x < 0 || point->y < 0 || point->x >= frame->width || point->y >= frame->height) {
        return std::nullopt;
    }
    return grabber::CorrectValue(frame->At(point->x, point->y));
}

std::optional<POINT> CalibrationPixelAt(POINT point) {
    const auto frame = FreshCalibrationFrame();
    if (!frame) return std::nullopt;
    RECT area{};
    GetClientRect(g_calPreviewControl, &area);
    const RECT image = PreviewImageRect(area, frame->width, frame->height, g_calView, kMaxCalibrateZoom);
    if (image.right <= image.left || point.x < image.left || point.x >= image.right ||
        point.y < image.top || point.y >= image.bottom) {
        return std::nullopt;
    }
    return POINT{
        std::clamp(static_cast<int>(static_cast<int64_t>(point.x - image.left) * frame->width /
                                    (image.right - image.left)), 0, frame->width - 1),
        std::clamp(static_cast<int>(static_cast<int64_t>(point.y - image.top) * frame->height /
                                    (image.bottom - image.top)), 0, frame->height - 1)};
}

bool CalibrationControlsLocked() {
    return g_deviceBusy && g_deviceLocks;
}

bool CalibrationReady() {
    return g_manualReady && g_pickMode == PickMode::None && !g_calibrating && g_grabberConnected &&
           !CalibrationControlsLocked() && CalibrationValueAt(g_blackPoint) && CalibrationValueAt(g_whitePoint);
}

std::wstring CalibrationInstruction() {
    const bool frame = FreshCalibrationFrame() != nullptr;
    if (g_calibrating) return L"Calibration in progress. Select Cancel calibration to stop.";
    if (g_pickMode != PickMode::None) {
        return std::wstring(frame ? L"Click " : L"Waiting for live video, then click ") +
               (g_pickMode == PickMode::Black ? L"a black pixel in the image." : L"a white pixel in the image.");
    }
    if (CalibrationReady()) return L"Both points selected. Select Manual calibration.";
    if (g_manualReady && !frame) return L"Waiting for live video.";
    if (g_manualReady && !g_grabberConnected) return L"Connect to the grabber to calibrate.";
    if (g_manualReady && (!CalibrationValueAt(g_blackPoint) || !CalibrationValueAt(g_whitePoint))) {
        return L"Select both points inside the current image again.";
    }
    if (g_manualReady) return L"Wait for the current operation to finish.";
    if (g_blackPoint && !g_whitePoint) return L"Select Pick white point.";
    if (g_whitePoint && !g_blackPoint) return L"Select Pick black point.";
    if (!g_blackPoint && !g_whitePoint) {
        return frame ? L"Select Pick black point." : L"Waiting for live video, then select Pick black point.";
    }
    return L"Select points to recalibrate, or use Auto calibration.";
}

std::wstring CalibrationPointsText() {
    const auto describe = [](const wchar_t* name, const std::optional<POINT>& point) {
        if (!point) return std::wstring(name) + L": not set";
        const auto value = CalibrationValueAt(point);
        return std::wstring(name) + L" (" + std::to_wstring(point->x) + L", " + std::to_wstring(point->y) + L"): " +
               (value ? std::to_wstring(*value) : std::wstring(L"-"));
    };
    return describe(L"Black", g_blackPoint) + L"    " + describe(L"White", g_whitePoint);
}

std::wstring CalibrationPixelText() {
    const auto frame = FreshCalibrationFrame();
    if (!frame || !g_selectedPixel || g_selectedPixel->x >= frame->width || g_selectedPixel->y >= frame->height) {
        return L"Click the image to measure a pixel.";
    }
    const uint8_t raw = frame->At(g_selectedPixel->x, g_selectedPixel->y);
    return L"Pixel (" + std::to_wstring(g_selectedPixel->x) + L", " + std::to_wstring(g_selectedPixel->y) + L"): " +
           std::to_wstring(grabber::CorrectValue(raw)) + L" (raw Y: " + std::to_wstring(raw) + L")";
}

void RefreshCalibrationPage() {
    if (g_calPreviewControl) InvalidateRect(g_calPreviewControl, nullptr, FALSE);
    InvalidateChrome();
}

void CalibrationPick(POINT point) {
    if (!FreshCalibrationFrame()) return;
    const auto pixel = CalibrationPixelAt(point);
    if (g_pickMode == PickMode::None) {
        g_selectedPixel = pixel;
    } else if (pixel) {
        (g_pickMode == PickMode::Black ? g_blackPoint : g_whitePoint) = pixel;
        g_pickMode = PickMode::None;
        g_manualReady = g_blackPoint && g_whitePoint;
    }
    RefreshCalibrationPage();
}

void StartPicking(PickMode mode) {
    g_pickMode = mode;
    if (g_calPreviewControl) SetCursor(LoadCursorW(nullptr, IDC_CROSS));
    RefreshCalibrationPage();
}

void ZoomCalibrationView(double factor, POINT anchor) {
    const auto frame = FreshCalibrationFrame();
    if (!frame || !g_calPreviewControl) return;
    RECT area{};
    GetClientRect(g_calPreviewControl, &area);
    const RECT current = PreviewImageRect(area, frame->width, frame->height, g_calView, kMaxCalibrateZoom);
    if (current.right <= current.left || current.bottom <= current.top) return;
    const double anchorX = std::clamp(static_cast<double>(anchor.x - current.left) / (current.right - current.left), 0.0, 1.0);
    const double anchorY = std::clamp(static_cast<double>(anchor.y - current.top) / (current.bottom - current.top), 0.0, 1.0);
    const RECT fit = FitPreviewImage(area, frame->width, frame->height);
    PreviewView next = g_calView;
    next.zoom = std::clamp(g_calView.zoom * factor, 1.0, kMaxCalibrateZoom);
    const double width = (fit.right - fit.left) * next.zoom;
    const double height = (fit.bottom - fit.top) * next.zoom;
    next.panX = anchor.x - anchorX * width - (area.right - width) / 2.0;
    next.panY = anchor.y - anchorY * height - (area.bottom - height) / 2.0;
    g_calView = ClampPreviewView(next, area, frame->width, frame->height, kMaxCalibrateZoom);
    InvalidateRect(g_calPreviewControl, nullptr, FALSE);
}

void DrawPointMarker(HDC dc, const RECT& image, const grabber::GrayFrame& frame, const std::optional<POINT>& pixel,
                     COLORREF color, const wchar_t* label, const RECT& area) {
    if (!pixel || pixel->x >= frame.width || pixel->y >= frame.height) return;
    const int x = image.left + static_cast<int>(std::lround((pixel->x + 0.5) * (image.right - image.left) / frame.width));
    const int y = image.top + static_cast<int>(std::lround((pixel->y + 0.5) * (image.bottom - image.top) / frame.height));
    if (x < area.left - 10 || y < area.top - 10 || x > area.right + 10 || y > area.bottom + 10) return;
    for (const auto& [pen, width] : {std::pair<COLORREF, int>{kPointOutline, 3}, std::pair<COLORREF, int>{color, 1}}) {
        const HPEN handle = CreatePen(PS_SOLID, width, pen);
        const HGDIOBJ old = SelectObject(dc, handle);
        MoveToEx(dc, x - 8, y, nullptr);
        LineTo(dc, x + 9, y);
        MoveToEx(dc, x, y - 8, nullptr);
        LineTo(dc, x, y + 9);
        SelectObject(dc, old);
        DeleteObject(handle);
    }
    if (label) DrawTextIn(dc, label, {x + 6, y + 2, x + 40, y + 24}, g_fonts.bold, color, DT_LEFT | DT_TOP | DT_SINGLELINE);
}

void PaintCalibrationPreview(HDC dc, const RECT& area) {
    FillColor(dc, area, RGB(0, 0, 0));
    std::wstring error;
    {
        std::lock_guard<std::mutex> lock(g_calSession.mutex);
        error = g_calSession.error;
    }
    const auto frame = FreshCalibrationFrame(g_calibrating ? std::chrono::milliseconds(5000)
                                                           : std::chrono::milliseconds(3000));
    if (!frame || area.right <= 0 || area.bottom <= 0) {
        const wchar_t* text = !error.empty() ? error.c_str()
            : (SelectedSource() ? (g_calSession.worker.joinable() ? L"Waiting for video..." : L"Starting video...")
                                : L"Select a video source on the Settings page");
        RECT box = area;
        DrawTextIn(dc, text, box, g_fonts.normal, RGB(255, 255, 255), DT_CENTER | DT_VCENTER | DT_WORDBREAK);
        return;
    }
    const RECT image = PreviewImageRect(area, frame->width, frame->height, g_calView, kMaxCalibrateZoom);
    const double scaleX = static_cast<double>(image.right - image.left) / frame->width;
    const double scaleY = static_cast<double>(image.bottom - image.top) / frame->height;
    const int srcLeft = std::clamp(static_cast<int>(std::floor((area.left - image.left) / scaleX)), 0, frame->width);
    const int srcRight = std::clamp(static_cast<int>(std::ceil((area.right - image.left) / scaleX)), 0, frame->width);
    const int srcTop = std::clamp(static_cast<int>(std::floor((area.top - image.top) / scaleY)), 0, frame->height);
    const int srcBottom = std::clamp(static_cast<int>(std::ceil((area.bottom - image.top) / scaleY)), 0, frame->height);
    if (srcRight > srcLeft && srcBottom > srcTop) {
        struct {
            BITMAPINFOHEADER header;
            RGBQUAD palette[256];
        } bitmap{};
        bitmap.header.biSize = sizeof(bitmap.header);
        bitmap.header.biWidth = frame->stride;
        bitmap.header.biHeight = -frame->height;
        bitmap.header.biPlanes = 1;
        bitmap.header.biBitCount = 8;
        bitmap.header.biCompression = BI_RGB;
        bitmap.header.biClrUsed = 256;
        for (int i = 0; i < 256; ++i) {
            bitmap.palette[i].rgbRed = bitmap.palette[i].rgbGreen = bitmap.palette[i].rgbBlue = static_cast<BYTE>(i);
        }
        const int destLeft = image.left + static_cast<int>(std::lround(srcLeft * scaleX));
        const int destRight = image.left + static_cast<int>(std::lround(srcRight * scaleX));
        const int destTop = image.top + static_cast<int>(std::lround(srcTop * scaleY));
        const int destBottom = image.top + static_cast<int>(std::lround(srcBottom * scaleY));
        SetStretchBltMode(dc, COLORONCOLOR);
        StretchDIBits(dc, destLeft, destTop, destRight - destLeft, destBottom - destTop,
                      srcLeft, srcTop, srcRight - srcLeft, srcBottom - srcTop,
                      frame->pixels.data(), reinterpret_cast<const BITMAPINFO*>(&bitmap), DIB_RGB_COLORS, SRCCOPY);
    }
    DrawPointMarker(dc, image, *frame, g_selectedPixel, kSelectedPixelColor, nullptr, area);
    DrawPointMarker(dc, image, *frame, g_blackPoint, kBlackPointColor, L"B", area);
    DrawPointMarker(dc, image, *frame, g_whitePoint, kWhitePointColor, L"W", area);

    std::wstring overlay;
    COLORREF overlayColor = kAmberColor;
    if (g_calibrating) {
        overlay = L"Calibrating...";
    } else if (!g_calOutcome.empty() && GetTickCount64() - g_calOutcomeAt < kOutcomeShownMs) {
        overlay = g_calOutcome;
        overlayColor = g_calOutcomeOk ? kGreenColor : kAmberColor;
    }
    if (!overlay.empty()) {
        const int width = TextWidth(g_fonts.title, overlay) + 20;
        const RECT box{area.left + 12, area.top + 12, area.left + 12 + width, area.top + 12 + 34};
        FillColor(dc, box, RGB(20, 20, 20));
        DrawTextIn(dc, overlay, box, g_fonts.title, overlayColor, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
}

LRESULT CALLBACK CalibratePreviewProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    const auto pointOf = [&] {
        return POINT{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
    };
    switch (message) {
    case WM_ERASEBKGND:
        return 1;
    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT && g_pickMode != PickMode::None) {
            SetCursor(LoadCursorW(nullptr, IDC_CROSS));
            return TRUE;
        }
        break;
    case WM_MOUSEWHEEL: {
        POINT point{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
        ScreenToClient(window, &point);
        ZoomCalibrationView(GET_WHEEL_DELTA_WPARAM(wParam) > 0 ? kPreviewZoomStep : 1.0 / kPreviewZoomStep, point);
        return 0;
    }
    case WM_LBUTTONDOWN:
        SetFocus(window);
        SetCapture(window);
        g_calDragging = true;
        g_calDragged = false;
        g_calDragStart = pointOf();
        g_calDragView = g_calView;
        return 0;
    case WM_MOUSEMOVE:
        if (g_calDragging && g_calView.zoom > 1.0) {
            const POINT point = pointOf();
            const int dx = point.x - g_calDragStart.x;
            const int dy = point.y - g_calDragStart.y;
            if (!g_calDragged && std::abs(dx) + std::abs(dy) < 5) return 0;
            g_calDragged = true;
            if (const auto frame = CurrentCalibrationFrame()) {
                RECT area{};
                GetClientRect(window, &area);
                PreviewView next = g_calDragView;
                next.panX += dx;
                next.panY += dy;
                g_calView = ClampPreviewView(next, area, frame->width, frame->height, kMaxCalibrateZoom);
                InvalidateRect(window, nullptr, FALSE);
            }
        }
        return 0;
    case WM_LBUTTONUP:
        if (g_calDragging) {
            g_calDragging = false;
            if (GetCapture() == window) ReleaseCapture();
            if (!g_calDragged) CalibrationPick(pointOf());
        }
        return 0;
    case WM_CAPTURECHANGED:
        g_calDragging = false;
        return 0;
    case WM_LBUTTONDBLCLK:
        g_calView = {};
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC target = BeginPaint(window, &paint);
        RECT area{};
        GetClientRect(window, &area);
        if (area.right > 0 && area.bottom > 0) {
            HDC dc = CreateCompatibleDC(target);
            HBITMAP bitmap = CreateCompatibleBitmap(target, area.right, area.bottom);
            const HGDIOBJ old = SelectObject(dc, bitmap);
            PaintCalibrationPreview(dc, area);
            BitBlt(target, 0, 0, area.right, area.bottom, dc, 0, 0, SRCCOPY);
            SelectObject(dc, old);
            DeleteObject(bitmap);
            DeleteDC(dc);
        }
        EndPaint(window, &paint);
        return 0;
    }
    default:
        break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

// --- Brightness and contrast values.

bool CalibrationLiveEnabled() {
    return SendMessageW(GetDlgItem(g_window, kCalLiveControl), BM_GETCHECK, 0, 0) == BST_CHECKED;
}

void QueueLiveApply() {
    if (g_updatingCal || !g_grabberConnected || g_calibrating || !CalibrationLiveEnabled()) return;
    SetTimer(g_window, kLiveApplyTimer, 250, nullptr);
}

void ShowPendingStatus() {
    if (!g_grabberConnected || CalibrationLiveEnabled()) return;
    SetStatus(g_calBrightness != g_lastBrightness || g_calContrast != g_lastContrast
                  ? L"Pending changes. Select Apply to grabber and confirm."
                  : L"Values match the last settings read from the grabber.");
}

// Writes the values into the edit boxes and sliders without triggering a live apply.
void SetCalibrationControls(int brightness, int contrast) {
    g_updatingCal = true;
    g_calBrightness = brightness;
    g_calContrast = contrast;
    if (ControlText(g_calBrightnessEdit) != std::to_wstring(brightness)) {
        SetWindowTextW(g_calBrightnessEdit, std::to_wstring(brightness).c_str());
    }
    if (ControlText(g_calContrastEdit) != std::to_wstring(contrast)) {
        SetWindowTextW(g_calContrastEdit, std::to_wstring(contrast).c_str());
    }
    SliderSet(g_calBrightnessSlider, brightness, false);
    SliderSet(g_calContrastSlider, contrast, false);
    g_updatingCal = false;
}

// A value changed by the user: from the edit box, the slider or a button.
void ChangeCalibrationValue(bool isBrightness, int value, HWND source) {
    const int low = isBrightness ? grabber::kMinBrightness : grabber::kMinContrast;
    const int high = isBrightness ? grabber::kMaxBrightness : grabber::kMaxContrast;
    value = std::clamp(value, low, high);
    int& target = isBrightness ? g_calBrightness : g_calContrast;
    const HWND edit = isBrightness ? g_calBrightnessEdit : g_calContrastEdit;
    const HWND slider = isBrightness ? g_calBrightnessSlider : g_calContrastSlider;
    if (target == value && source != nullptr) return;
    target = value;
    g_updatingCal = true;
    if (source != edit) SetWindowTextW(edit, std::to_wstring(value).c_str());
    if (source != slider) SliderSet(slider, value, false);
    g_updatingCal = false;
    ShowPendingStatus();
    QueueLiveApply();
    InvalidateChrome();
}

void ShowGrabberSettings(const grabber::VideoSettings& settings) {
    g_lastBrightness = settings.brightness;
    g_lastContrast = settings.contrast;
    SetCalibrationControls(settings.brightness, settings.contrast);
}

// --- Grabber operations run on a worker thread; the result comes back as kDeviceMessage.

template <class Body>
DeviceResult RunDeviceOperation(DeviceOp op, Body body) {
    DeviceResult result;
    result.op = op;
    try {
        body(result);
        result.ok = true;
    } catch (const grabber::Cancelled&) {
        result.cancelled = true;
    } catch (const grabber::CalibrationError& error) {
        result.message = Utf8ToWide(error.what());
    } catch (const std::exception& error) {
        result.lost = true;
        result.message = Utf8ToWide(error.what());
    }
    return result;
}

void StartDeviceJob(bool lockControls, std::function<DeviceResult()> job) {
    if (g_deviceThread.joinable()) g_deviceThread.join();
    g_deviceBusy = true;
    g_deviceLocks = lockControls;
    const HWND window = g_window;
    try {
        g_deviceThread = std::thread([window, job = std::move(job)] {
            auto* result = new DeviceResult(job());
            if (!PostMessageW(window, kDeviceMessage, 0, reinterpret_cast<LPARAM>(result))) delete result;
        });
    } catch (const std::exception&) {
        g_deviceBusy = false;
        g_deviceLocks = false;
        SetStatus(L"Could not start the grabber operation.");
    }
    UpdateCalibrationControls();
}

void ConnectGrabber() {
    if (g_deviceBusy) return;
    std::wstring address = g_ndiSettings.deviceIp;
    const std::wstring user = TrimText(ControlText(g_grabberUserControl));
    const std::wstring password = ControlText(g_grabberPasswordControl);
    if (address.empty()) {
        SetStatus(L"Enter the NDI device IP on the Settings page.");
        return;
    }
    if (user.empty()) {
        SetStatus(L"Enter the grabber user name.");
        return;
    }
    if (password.empty()) {
        SetStatus(L"Enter the grabber password.");
        return;
    }
    g_grabberConnected = false;
    g_connectAttempted = true;
    g_calOutcome.clear();
    SetStatus(L"Connecting to the grabber...");
    StartDeviceJob(true, [address, user, password] {
        return RunDeviceOperation(DeviceOp::Connect, [&](DeviceResult& result) {
            result.settings = g_grabber.Connect(address, password, user);
        });
    });
}

void ReadGrabber() {
    if (g_deviceBusy) return;
    if (!g_grabberConnected) {
        ConnectGrabber();
        return;
    }
    StartDeviceJob(true, [] {
        return RunDeviceOperation(DeviceOp::Read, [](DeviceResult& result) { result.settings = g_grabber.Read(); });
    });
}

void ApplyGrabber(bool live) {
    if (g_deviceBusy || !g_grabberConnected) return;
    if (!live && MessageBoxW(g_window, L"Apply these settings to the connected grabber now?",
                             L"Confirm device change", MB_YESNO | MB_ICONWARNING) != IDYES) {
        return;
    }
    const int brightness = g_calBrightness;
    const int contrast = g_calContrast;
    StartDeviceJob(!live, [brightness, contrast, live] {
        return RunDeviceOperation(DeviceOp::Apply, [&](DeviceResult& result) {
            result.live = live;
            result.settings = g_grabber.Apply(brightness, contrast);
        });
    });
}

void FinishCalibration(const std::wstring& outcome, bool succeeded) {
    g_calOutcome = outcome;
    g_calOutcomeOk = succeeded;
    g_calOutcomeAt = GetTickCount64();
}

std::wstring BrightnessContrastText(const grabber::VideoSettings& settings) {
    return L"brightness " + std::to_wstring(settings.brightness) + L", contrast " + std::to_wstring(settings.contrast);
}

void OnDeviceResult(const DeviceResult& result) {
    if (g_deviceThread.joinable()) g_deviceThread.join();
    g_deviceBusy = false;
    g_deviceLocks = false;
    switch (result.op) {
    case DeviceOp::Connect:
        g_grabberConnected = result.ok;
        if (result.ok) {
            ShowGrabberSettings(result.settings);
            SetStatus(L"Connected. Settings read from grabber.");
        } else {
            SetStatus(L"Connection failed: " + result.message);
        }
        break;
    case DeviceOp::Read:
        if (result.ok) {
            ShowGrabberSettings(result.settings);
            SetStatus(L"Settings read from grabber.");
        } else {
            g_grabberConnected = false;
            SetStatus(L"Read failed: " + result.message);
        }
        break;
    case DeviceOp::Apply:
        if (result.ok && result.live) {
            SetStatus(L"Live: applied " + BrightnessContrastText(result.settings) + L".");
            if (g_calBrightness != result.settings.brightness || g_calContrast != result.settings.contrast) {
                QueueLiveApply();
            }
        } else if (result.ok) {
            ShowGrabberSettings(result.settings);
            SetStatus(L"Settings applied and read back from grabber.");
        } else {
            g_grabberConnected = false;
            SetStatus(std::wstring(result.live ? L"Live apply failed" : L"Apply failed") +
                      L"; device state is unknown. Reconnect and read settings: " + result.message);
        }
        break;
    case DeviceOp::Calibrate:
        g_calibrating = false;
        g_calCancel.store(false);
        if (result.cancelled) {
            FinishCalibration(L"CALIBRATION CANCELLED", false);
            SetStatus(L"Calibration cancelled. The grabber keeps " + BrightnessContrastText(result.settings) +
                      L"; use Revert to restore.");
        } else if (result.ok) {
            FinishCalibration(result.finished ? L"CALIBRATION FINISHED" : L"CALIBRATION INCOMPLETE", result.finished);
            const std::wstring readings = L"black = " + std::to_wstring(result.last.black) +
                                          L", white = " + std::to_wstring(result.last.white) + L".";
            SetStatus(result.finished
                ? L"Calibration finished: " + BrightnessContrastText(result.settings) + L". " + readings
                : L"Calibration stopped at " + BrightnessContrastText(result.settings) + L": " + readings +
                  L" The two targets may not be reachable together; try other points.");
        } else {
            if (result.lost) g_grabberConnected = false;
            FinishCalibration(L"CALIBRATION FAILED", false);
            SetStatus(L"Calibration failed (grabber at " + BrightnessContrastText(result.settings) + L"): " +
                      result.message);
        }
        SetCalibrationControls(result.settings.brightness, result.settings.contrast);
        break;
    }
    UpdateCalibrationControls();
    RefreshCalibrationPage();
}

// Median of three fresh readings, taken from frames that arrived after the grabber settled.
grabber::Measurement MeasureFresh(POINT black, POINT white, std::chrono::steady_clock::time_point notBefore) {
    std::vector<int> blacks;
    std::vector<int> whites;
    auto lastSeen = std::chrono::steady_clock::time_point{};
    const auto deadline = notBefore + std::chrono::seconds(5);
    while (blacks.size() < 3) {
        if (g_calCancel.load()) throw grabber::Cancelled();
        if (std::chrono::steady_clock::now() > deadline) {
            throw grabber::CalibrationError("No fresh video frames arrived; check the video source.");
        }
        const auto frame = CurrentCalibrationFrame();
        if (frame && frame->received >= notBefore && frame->received != lastSeen) {
            if (black.x >= frame->width || black.y >= frame->height || white.x >= frame->width ||
                white.y >= frame->height) {
                throw grabber::CalibrationError("No fresh video frames arrived; the picked points are outside the image.");
            }
            lastSeen = frame->received;
            blacks.push_back(grabber::CorrectValue(frame->At(black.x, black.y)));
            whites.push_back(grabber::CorrectValue(frame->At(white.x, white.y)));
        }
        Sleep(30);
    }
    std::sort(blacks.begin(), blacks.end());
    std::sort(whites.begin(), whites.end());
    return {blacks[1], whites[1]};
}

constexpr int kSettleMilliseconds = 700;

void StartCalibration() {
    if (g_calibrating) {
        g_calCancel.store(true);
        SetStatus(L"Cancelling calibration...");
        return;
    }
    if (g_deviceBusy) return;
    if (!g_grabberConnected) {
        SetStatus(L"Connect to the grabber first.");
        return;
    }
    if (!g_blackPoint || !g_whitePoint) {
        SetStatus(L"Pick both a black point and a white point on the image first.");
        return;
    }
    const POINT black = *g_blackPoint;
    const POINT white = *g_whitePoint;
    const auto frame = FreshCalibrationFrame(std::chrono::milliseconds(1500));
    if (!frame || black.x >= frame->width || black.y >= frame->height || white.x >= frame->width ||
        white.y >= frame->height) {
        SetStatus(L"Start live video from the grabber and pick points inside the image first.");
        return;
    }
    if (MessageBoxW(g_window, L"Calibration changes the grabber's brightness and contrast repeatedly "
                              L"and the video will change during the process. Continue?",
                    L"Confirm calibration", MB_YESNO | MB_ICONWARNING) != IDYES) {
        return;
    }
    KillTimer(g_window, kLiveApplyTimer);
    g_calibrating = true;
    g_calCancel.store(false);
    g_manualReady = false;
    g_pickMode = PickMode::None;
    g_calOutcome.clear();
    const grabber::VideoSettings start{g_calBrightness, g_calContrast};
    StartDeviceJob(true, [black, white, start] {
        return RunDeviceOperation(DeviceOp::Calibrate, [&](DeviceResult& result) {
            result.settings = start;
            grabber::CalibrationState state{start.brightness, start.contrast};
            const auto apply = [&](int brightness, int contrast) {
                if (g_calCancel.load()) throw grabber::Cancelled();
                g_grabber.Apply(brightness, contrast);
                result.settings = {brightness, contrast};
                PostMessageW(g_window, kCalibrationValuesMessage, static_cast<WPARAM>(brightness + 1000),
                             static_cast<LPARAM>(contrast));
            };
            const auto measure = [&] {
                return MeasureFresh(black, white, std::chrono::steady_clock::now() +
                                                  std::chrono::milliseconds(kSettleMilliseconds));
            };
            const auto progress = [&](int round, bool blackPoint) {
                PostStatus(L"Calibrating, round " + std::to_wstring(round) +
                           (blackPoint ? L": black point..." : L": white point..."));
            };
            try {
                const auto outcome = grabber::RunCalibration(state, apply, measure, progress);
                result.finished = outcome.finished;
                result.last = outcome.last;
            } catch (...) {
                result.settings = {state.brightness, state.contrast};
                throw;
            }
        });
    });
    RefreshCalibrationPage();
}

void StartAutoCalibration() {
    if (g_calibrating || g_deviceBusy) return;
    const auto frame = FreshCalibrationFrame(std::chrono::milliseconds(1500));
    if (!frame) {
        SetStatus(L"Start live video from the grabber first.");
        return;
    }
    const auto points = grabber::FindAutoPoints(*frame);
    if (!points) {
        SetStatus(L"Auto calibration: no flat area found in the image.");
        return;
    }
    g_pickMode = PickMode::None;
    g_manualReady = false;
    g_blackPoint = POINT{points->first.x, points->first.y};
    g_whitePoint = POINT{points->second.x, points->second.y};
    RefreshCalibrationPage();
    SetStatus(L"Auto calibration: darkest area at (" + std::to_wstring(points->first.x) + L", " +
              std::to_wstring(points->first.y) + L"), brightest at (" + std::to_wstring(points->second.x) + L", " +
              std::to_wstring(points->second.y) + L").");
    StartCalibration();
}

void SaveCalibrationFrame() {
    const auto frame = FreshCalibrationFrame();
    if (!frame) {
        SetStatus(L"No live frame to save. Start live video first.");
        return;
    }
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t file[MAX_PATH]{};
    swprintf_s(file, L"frame_%04u%02u%02u_%02u%02u%02u.bmp", static_cast<unsigned>(now.wYear),
               static_cast<unsigned>(now.wMonth), static_cast<unsigned>(now.wDay), static_cast<unsigned>(now.wHour),
               static_cast<unsigned>(now.wMinute), static_cast<unsigned>(now.wSecond));
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = g_window;
    dialog.lpstrFilter = L"Bitmap (*.bmp)\0*.bmp\0";
    dialog.lpstrFile = file;
    dialog.nMaxFile = MAX_PATH;
    dialog.lpstrDefExt = L"bmp";
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&dialog)) return;
    const std::vector<uint8_t> bitmap = grabber::EncodeBmp8(*frame);
    HANDLE handle = CreateFileW(file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD written = 0;
    const bool saved = handle != INVALID_HANDLE_VALUE &&
        WriteFile(handle, bitmap.data(), static_cast<DWORD>(bitmap.size()), &written, nullptr) &&
        written == bitmap.size();
    if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
    SetStatus(saved ? L"Saved 8-bit monochrome BMP (" + std::to_wstring(frame->width) + L" x " +
                          std::to_wstring(frame->height) + L"): " + file
                    : std::wstring(L"Saving failed: ") + file);
}

// The grabber login changed, so the session is no longer valid for the new user or password.
void GrabberLoginChanged() {
    g_connectAttempted = false;
    g_calOutcome.clear();
    if (!g_grabberConnected) return;
    g_grabberConnected = false;
    SetStatus(L"Grabber user or password changed. Connect again.");
    UpdateCalibrationControls();
    RefreshCalibrationPage();
}

void OnCalibrationEdit(HWND control, int code) {
    if (control == g_grabberUserControl || control == g_grabberPasswordControl) {
        if (code == EN_CHANGE) GrabberLoginChanged();
        return;
    }
    const bool brightness = control == g_calBrightnessEdit;
    if (!brightness && control != g_calContrastEdit) return;
    if (code == EN_CHANGE && !g_updatingCal) {
        if (const auto value = grabber::ParseInt(WideToUtf8(TrimText(ControlText(control))))) {
            ChangeCalibrationValue(brightness, *value, control);
        }
    } else if (code == EN_KILLFOCUS) {
        const int value = brightness ? g_calBrightness : g_calContrast;
        if (ControlText(control) != std::to_wstring(value)) {
            g_updatingCal = true;
            SetWindowTextW(control, std::to_wstring(value).c_str());
            g_updatingCal = false;
        }
    }
}

// Buttons and sliders of the Calibrate page and the grabber login. Returns true when handled.
bool HandleCalibrationCommand(int id, int code, HWND control) {
    switch (id) {
    case kGrabberConnectControl: ConnectGrabber(); return true;
    case kCalBrightnessSlider:
    case kCalContrastSlider:
        if (code == static_cast<int>(kSliderChanged)) {
            ChangeCalibrationValue(id == kCalBrightnessSlider, SliderValue(control), control);
        }
        return true;
    case kCalBrightnessMinus: ChangeCalibrationValue(true, g_calBrightness - 1, nullptr); return true;
    case kCalBrightnessPlus: ChangeCalibrationValue(true, g_calBrightness + 1, nullptr); return true;
    case kCalContrastMinus: ChangeCalibrationValue(false, g_calContrast - 1, nullptr); return true;
    case kCalContrastPlus: ChangeCalibrationValue(false, g_calContrast + 1, nullptr); return true;
    case kCalBrightnessRevert: ChangeCalibrationValue(true, g_lastBrightness, nullptr); return true;
    case kCalContrastRevert: ChangeCalibrationValue(false, g_lastContrast, nullptr); return true;
    case kCalLiveControl:
        SendMessageW(control, BM_SETCHECK, CalibrationLiveEnabled() ? BST_UNCHECKED : BST_CHECKED, 0);
        ShowPendingStatus();
        QueueLiveApply();
        InvalidateChrome();
        return true;
    case kCalResetControl:
        ChangeCalibrationValue(true, grabber::kDefaultBrightness, nullptr);
        ChangeCalibrationValue(false, grabber::kDefaultContrast, nullptr);
        return true;
    case kCalPickBlackControl: StartPicking(PickMode::Black); return true;
    case kCalPickWhiteControl: StartPicking(PickMode::White); return true;
    case kCalManualControl: StartCalibration(); return true;
    case kCalAutoControl: StartAutoCalibration(); return true;
    case kCalReadControl: ReadGrabber(); return true;
    case kCalApplyControl: ApplyGrabber(false); return true;
    case kCalSaveControl: SaveCalibrationFrame(); return true;
    default: return false;
    }
}

// Buttons that repeat when clicked quickly instead of ignoring the second click.
bool RepeatsOnDoubleClick(int id) {
    return id == kZoomInPreviewControl || id == kZoomOutPreviewControl || id == kCalBrightnessMinus ||
           id == kCalBrightnessPlus || id == kCalContrastMinus || id == kCalContrastPlus;
}

void UpdateCalibrationControls() {
    if (!g_controlsReady || !g_window) return;
    const bool locked = CalibrationControlsLocked();
    const bool values = g_grabberConnected && !locked;
    const auto enable = [](HWND control, bool on) {
        if (control && (IsWindowEnabled(control) != FALSE) != on) EnableWindow(control, on);
    };
    const auto item = [](int id) { return GetDlgItem(g_window, id); };
    for (const HWND control : {g_calBrightnessEdit, g_calContrastEdit, g_calBrightnessSlider, g_calContrastSlider,
                               item(kCalBrightnessMinus), item(kCalBrightnessPlus), item(kCalContrastMinus),
                               item(kCalContrastPlus), item(kCalBrightnessRevert), item(kCalContrastRevert),
                               item(kCalResetControl), item(kCalApplyControl)}) {
        enable(control, values);
    }
    enable(item(kCalReadControl), !locked);
    enable(item(kCalLiveControl), !locked);
    enable(item(kCalPickBlackControl), !locked);
    enable(item(kCalPickWhiteControl), !locked);
    enable(item(kCalManualControl), g_grabberConnected && (!locked || g_calibrating));
    enable(item(kCalAutoControl), values);
    enable(item(kGrabberConnectControl), !locked);
    const wchar_t* manual = g_calibrating ? L"Cancel calibration" : L"Manual calibration";
    if (ControlText(item(kCalManualControl)) != manual) SetWindowTextW(item(kCalManualControl), manual);
    InvalidateChrome();
}

void EnterCalibratePage() {
    SyncCalibrationSource();
    if (!g_grabberConnected && !g_connectAttempted && !g_deviceBusy) ConnectGrabber();
    UpdateCalibrationControls();
}

void LeaveCalibratePage() {
    g_pickMode = PickMode::None;
    StopCalibrationReceiver();
}

// Stops the grabber thread and the video receiver when the application closes.
void ShutDownCalibration() {
    g_calCancel.store(true);
    if (g_deviceThread.joinable()) g_deviceThread.join();
    StopCalibrationReceiver();
}

// Called every 250 ms while the Calibrate page is shown: repaints when video arrives or goes stale.
void TickCalibrationPage() {
    static const grabber::GrayFrame* lastFrame = nullptr;
    static bool lastFresh = false;
    const auto frame = CurrentCalibrationFrame();
    const bool fresh = FreshCalibrationFrame() != nullptr;
    const bool overlay = g_calibrating || (!g_calOutcome.empty() && GetTickCount64() - g_calOutcomeAt < kOutcomeShownMs + 300);
    if (frame.get() != lastFrame || fresh != lastFresh || overlay) {
        lastFrame = frame.get();
        lastFresh = fresh;
        InvalidateRect(g_calPreviewControl, nullptr, FALSE);
        InvalidateRect(g_window, &g_layout.histogram, FALSE);
        InvalidateRect(g_window, &g_layout.calInstruction, FALSE);
        InvalidateRect(g_window, &g_layout.calPoints, FALSE);
        InvalidateRect(g_window, &g_layout.calHint, FALSE);
    }
}

bool OtherSegmentOpen(int group) {
    return group == kSegmentFormat ? g_otherFormatsOpen : group == kSegmentFrameRate && g_otherFpsOpen;
}

// A choice is listed when it is the default, the "Other" button is open, or it is the active choice.
bool SegmentListed(int group, int index) {
    if (!g_developerMode && index == kOtherSegment) return false;
    if (!g_developerMode && group == kSegmentFormat && index == kFormatHevc) return false;
    if (index == kOtherSegment) return true;
    if (group == kSegmentFormat) {
        return index == kFormatLagarith || g_otherFormatsOpen ||
               SendMessageW(g_formatControl, CB_GETCURSEL, 0, 0) != kFormatLagarith;
    }
    if (group == kSegmentFrameRate) {
        return index == kDefaultFrameRate || g_otherFpsOpen ||
               SendMessageW(g_frameRateControl, CB_GETCURSEL, 0, 0) != kDefaultFrameRate;
    }
    return true;
}

bool SegmentSelected(int group, int index) {
    if (index == kOtherSegment) return false;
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
    if (!g_developerMode || g_recording) return;
    if (index == kOtherSegment) {
        const bool format = group == kSegmentFormat;
        bool& open = format ? g_otherFormatsOpen : g_otherFpsOpen;
        open = !open;
        if (open) SetStatus(L"Unsupported for mode detection.");
        if (g_window) {
            LayoutControls(g_window);
            InvalidateChrome();
        }
        return;
    }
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
    return g_recording && page != Page::Record;
}

void CancelMaskDrawing() {
    if (g_drawingRoi) {
        g_drawingRoi = false;
        g_dragPrivacyMask.reset();
        if (GetCapture() == g_previewControl) ReleaseCapture();
        InvalidateRect(g_previewControl, nullptr, FALSE);
    }
    if (!g_drawingPrivacyMask) return;
    g_drawingPrivacyMask = false;
    g_dragPrivacyMask.reset();
    if (GetCapture() == g_previewControl) ReleaseCapture();
    UpdatePrivacyMaskControls();
    InvalidateRect(g_previewControl, nullptr, FALSE);
}

void SetPage(Page page) {
    if (PageLocked(page)) return;
    if (g_calibrating && page != Page::Calibrate) {
        SetStatus(L"Cancel the calibration before leaving the Calibrate page.");
        return;
    }
    if (page != Page::Settings) CancelMaskDrawing();
    const Page previous = g_page;
    g_page = page;
    if (previous == Page::Calibrate && page != Page::Calibrate) LeaveCalibratePage();
    if (page == Page::Settings) RefreshLagarithOptions();
    LayoutControls(g_window);
    if (page == Page::Calibrate && previous != Page::Calibrate) EnterCalibratePage();
    for (HWND rail : g_railControls) InvalidateRect(rail, nullptr, FALSE);
    InvalidateChrome();
}

void EnableRecordingControls(bool enabled) {
    for (HWND control : {g_sourceListControl, GetDlgItem(g_window, kRefreshControl), g_discoveryIpControl,
                         GetDlgItem(g_window, kApplyIpControl), g_groupsControl,
                         GetDlgItem(g_window, kApplyGroupsControl), GetDlgItem(g_window, kDefaultGroupsControl),
                         g_pathControl, GetDlgItem(g_window, kBrowseControl),
                         GetDlgItem(g_window, kDefaultSettingsControl),
                         GetDlgItem(g_window, kDeveloperModeControl),
                         GetDlgItem(g_window, kDurationControl), g_roiControls[0], g_roiControls[1],
                         g_roiControls[2], g_roiControls[3], GetDlgItem(g_window, kDrawRoiControl),
                         GetDlgItem(g_window, kClearRoiControl)}) {
        EnableWindow(control, enabled);
    }
    for (HWND segment : g_segmentControls) EnableWindow(segment, enabled && g_developerMode);
    EnableWindow(g_railControls[static_cast<size_t>(Page::Settings)], enabled);
    EnableWindow(g_railControls[static_cast<size_t>(Page::Calibrate)], enabled);
    if (PageLocked(g_page)) {
        CancelMaskDrawing();
        if (g_page == Page::Calibrate) LeaveCalibratePage();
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

void SetDeveloperMode(bool enabled) {
    if (g_recording) return;
    g_developerMode = enabled;
    if (!enabled) {
        g_durationSelection = 0;
        SetWindowTextW(GetDlgItem(g_window, kDurationControl), L"Auto stop: No limit");
        ApplyUserRecordingSettings();
    }
    SendMessageW(GetDlgItem(g_window, kDeveloperModeControl), BM_SETCHECK,
                 enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    EnableRecordingControls(true);
    LayoutControls(g_window);
    for (HWND rail : g_railControls) InvalidateRect(rail, nullptr, FALSE);
    InvalidateChrome();
}

void ChooseRecordingDuration() {
    if (!g_developerMode || g_recording) return;
    HMENU menu = CreatePopupMenu();
    if (!menu) {
        SetStatus(L"Could not open the recording duration menu.");
        return;
    }
    bool populated = true;
    for (size_t i = 0; i < kRecordingDurationLabels.size(); ++i) {
        if (!AppendMenuW(menu, MF_STRING | (i == g_durationSelection ? MF_CHECKED : 0),
                         static_cast<UINT_PTR>(i + 1), kRecordingDurationLabels[i])) {
            populated = false;
            break;
        }
    }
    if (!populated) {
        DestroyMenu(menu);
        SetStatus(L"Could not create the recording duration menu.");
        return;
    }
    RECT button{};
    GetWindowRect(GetDlgItem(g_window, kDurationControl), &button);
    const UINT command = static_cast<UINT>(TrackPopupMenu(
        menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_NONOTIFY,
        button.left, button.bottom, 0, g_window, nullptr));
    DestroyMenu(menu);
    if (command > 0 && command <= kRecordingDurationLabels.size()) {
        g_durationSelection = command - 1;
        const std::wstring text = L"Auto stop: " + std::wstring(kRecordingDurationLabels[g_durationSelection]);
        SetWindowTextW(GetDlgItem(g_window, kDurationControl), text.c_str());
    }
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
        {L"MP4 (H.264)", L"AVI (uncompressed)", L"AVI (compressed Lagarith)", L"MP4 (H.265)"}, kDefaultFormat);
    g_bitrateControl = CreateStateCombo(window, kBitrateControl, CBS_DROPDOWN | CBS_AUTOHSCROLL,
        {kAutoBitrateLabel, kBitratePresets[0].label, kBitratePresets[1].label, kBitratePresets[2].label,
         kBitratePresets[3].label}, kDefaultBitrate);
    g_frameRateControl = CreateStateCombo(window, kFrameRateControl, CBS_DROPDOWNLIST,
        {L"Same as source", L"30 FPS", L"15 FPS", L"7.5 FPS", L"Custom FPS"}, kDefaultFrameRate);
    g_colorControl = CreateStateCombo(window, kColorControl, CBS_DROPDOWNLIST,
        {L"Source color", L"Monochrome 8-bit (green channel)"}, kDefaultColor);

    const wchar_t* const railLabels[] = {L"Record", L"Calibrate", L"Settings"};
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
    CreateUiButton(window, L"Auto stop: No limit", kDurationControl, ButtonKind::Normal, kWindowColor);

    // Source page
    g_discoveryIpControl = CreateUiEdit(window, g_ndiSettings.deviceIp.c_str(), kDiscoveryIpControl, 45);
    CreateUiButton(window, L"Apply IP", kApplyIpControl, ButtonKind::Normal, kCardColor);
    g_groupsControl = CreateUiEdit(window, g_ndiSettings.groups.c_str(), kGroupsControl, 1023);
    CreateUiButton(window, L"Apply", kApplyGroupsControl, ButtonKind::Normal, kCardColor);
    CreateUiButton(window, L"Use default groups", kDefaultGroupsControl, ButtonKind::Ghost, kCardColor);
    g_sourceListControl = CreateUiButton(window, L"", kSourceListControl, ButtonKind::SourcePicker, kCardColor);
    CreateUiButton(window, L"Refresh", kRefreshControl, ButtonKind::Normal, kCardColor);
    CreateUiButton(window, L"NDI web setting", kDevicePageControl, ButtonKind::Normal, kCardColor);
    g_streamInfoControl = CreateUiStatic(window, L"Video: unavailable", kStreamInfoControl, g_fonts.normal,
                                         kCardColor, SS_LEFT | SS_ENDELLIPSIS);
    g_addressInfoControl = CreateUiStatic(window, L"Source IP: unavailable", kAddressInfoControl, g_fonts.normal,
                                          kCardColor, SS_LEFT | SS_ENDELLIPSIS);

    // Output page
    g_pathControl = CreateUiEdit(window, (GenerateRecordingFileName() + L".avi").c_str(), kPathControl, 0);
    CreateUiButton(window, L"Browse...", kBrowseControl, ButtonKind::Normal, kCardColor);
    CreateUiButton(window, L"Recording folder", kOpenFolderControl, ButtonKind::Normal, kWindowColor);
    CreateSegments(window, kSegmentFormat, {{L"AVI (compressed Lagarith)", kFormatLagarith},
                                            {L"AVI (uncompressed)", kFormatAvi},
                                            {L"MP4 H.264", 0},
                                            {L"MP4 H.265", kFormatHevc},
                                            {L"Other formats", kOtherSegment}});
    CreateSegments(window, kSegmentBitrate, {{L"Auto", 0}, {L"4 Mbps", 1}, {L"8 Mbps", 2}, {L"16 Mbps", 3},
                                             {L"40 Mbps", 4}, {L"Custom", kBitratePresetCount}});
    g_customBitrateControl = CreateUiEdit(window, L"", kCustomBitrateControl, 4);
    g_variableBitrateControl = CreateUiButton(window, L"Variable", kVariableBitrateControl,
                                              ButtonKind::Check, kCardColor);
    g_buttonProcedure = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(
        g_variableBitrateControl, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(CheckProcedure)));
    SendMessageW(g_variableBitrateControl, BM_SETCHECK, kDefaultVariableBitrate ? BST_CHECKED : BST_UNCHECKED, 0);
    g_codecSettingsControl = CreateUiButton(window, L"Codec settings...", kCodecSettingsControl,
                                            ButtonKind::Normal, kCardColor);
    CreateSegments(window, kSegmentFrameRate, {{L"15", 2}, {L"Source", 0}, {L"30", 1}, {L"7.5", 3},
                                               {L"Custom", kCustomFrameRate},
                                               {L"Other FPS", kOtherSegment}});
    g_customFrameRateControl = CreateUiEdit(window, kDefaultCustomFrameRate, kCustomFrameRateControl, 16);
    CreateSegments(window, kSegmentColor, {{L"Source", 0}, {L"Monochrome", kColorMonochrome}});
    CreateUiButton(window, L"Default settings", kDefaultSettingsControl, ButtonKind::Ghost, kWindowColor);
    const HWND developer = CreateUiButton(window, L"Developer mode", kDeveloperModeControl,
                                           ButtonKind::Check, kWindowColor);
    SetWindowLongPtrW(developer, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(CheckProcedure));
    for (int i = 0; i < 4; ++i) {
        g_roiControls[i] = CreateUiEdit(window, L"", kRoiXControl + i, 5);
        SetWindowLongPtrW(g_roiControls[i], GWL_STYLE, GetWindowLongPtrW(g_roiControls[i], GWL_STYLE) | ES_NUMBER);
    }
    CreateUiButton(window, L"Draw ROI", kDrawRoiControl, ButtonKind::Normal, kCardColor);
    CreateUiButton(window, L"Clear ROI", kClearRoiControl, ButtonKind::Normal, kCardColor);

    // Preview tools on the Settings page
    g_privacyMaskControl = CreateUiButton(window, L"Draw mask", kPrivacyMaskControl, ButtonKind::Normal, kCardColor);
    g_clearPrivacyMasksControl = CreateUiButton(window, L"Clear masks", kClearPrivacyMasksControl,
                                                ButtonKind::Danger, kCardColor);
    CreateUiButton(window, L"\u2212", kZoomOutPreviewControl, ButtonKind::Normal, kCardColor);
    CreateUiButton(window, L"+", kZoomInPreviewControl, ButtonKind::Normal, kCardColor);
    CreateUiButton(window, L"Fit", kZoomFitPreviewControl, ButtonKind::Normal, kCardColor);

    // Grabber login on the Calibrate page
    g_grabberUserControl = CreateUiEdit(window, L"Admin", kGrabberUserControl, 64);
    g_grabberPasswordControl = CreateUiEdit(window, L"Admin", kGrabberPasswordControl, 64);
    SendMessageW(g_grabberPasswordControl, EM_SETPASSWORDCHAR, 0x25CF, 0);
    CreateUiButton(window, L"Connect", kGrabberConnectControl, ButtonKind::Accent, kCardColor);

    // Calibrate page
    g_calPreviewControl = CreateWindowExW(0, kCalibratePreviewClass, L"", WS_CHILD, 0, 0, 0, 0, window, nullptr,
                                          GetModuleHandleW(nullptr), nullptr);
    g_pageControls.push_back(g_calPreviewControl);
    g_calBrightnessEdit = CreateUiEdit(window, L"0", kCalBrightnessEdit, 4);
    g_calContrastEdit = CreateUiEdit(window, L"100", kCalContrastEdit, 3);
    g_calBrightnessSlider = CreateSlider(window, kCalBrightnessSlider, grabber::kMinBrightness,
                                         grabber::kMaxBrightness, grabber::kDefaultBrightness);
    g_calContrastSlider = CreateSlider(window, kCalContrastSlider, grabber::kMinContrast,
                                       grabber::kMaxContrast, grabber::kDefaultContrast);
    CreateUiButton(window, L"-", kCalBrightnessMinus, ButtonKind::Normal, kCardColor);
    CreateUiButton(window, L"+", kCalBrightnessPlus, ButtonKind::Normal, kCardColor);
    CreateUiButton(window, L"-", kCalContrastMinus, ButtonKind::Normal, kCardColor);
    CreateUiButton(window, L"+", kCalContrastPlus, ButtonKind::Normal, kCardColor);
    CreateUiButton(window, L"Revert", kCalBrightnessRevert, ButtonKind::Normal, kCardColor);
    CreateUiButton(window, L"Revert", kCalContrastRevert, ButtonKind::Normal, kCardColor);
    const HWND live = CreateUiButton(window, L"Apply changes live", kCalLiveControl, ButtonKind::Check, kCardColor);
    SetWindowLongPtrW(live, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(CheckProcedure));
    SendMessageW(live, BM_SETCHECK, BST_CHECKED, 0);
    CreateUiButton(window, L"Reset to defaults", kCalResetControl, ButtonKind::Normal, kCardColor);
    CreateUiButton(window, L"Pick black point", kCalPickBlackControl, ButtonKind::Normal, kCardColor);
    CreateUiButton(window, L"Pick white point", kCalPickWhiteControl, ButtonKind::Normal, kCardColor);
    CreateUiButton(window, L"Manual calibration", kCalManualControl, ButtonKind::Accent, kCardColor);
    CreateUiButton(window, L"Auto calibration", kCalAutoControl, ButtonKind::Accent, kCardColor);
    CreateUiButton(window, L"Read settings", kCalReadControl, ButtonKind::Normal, kCardColor);
    CreateUiButton(window, L"Apply to grabber", kCalApplyControl, ButtonKind::Accent, kCardColor);
    CreateUiButton(window, L"Save frame (BMP)", kCalSaveControl, ButtonKind::Normal, kCardColor);

    g_controlsReady = true;
    UpdatePathExtension();
    UpdateCompressionControls();
    UpdateFrameRateControls();
    RefreshLagarithOptions();
    UpdatePrivacyMaskControls();
    UpdateCalibrationControls();
    EnableRecordingControls(true);
}

int SideWidth(int available) {
    if (g_sideCollapsed) return 0;
    const int maximum = std::max(kMinSideWidth, std::min(kMaxSideWidth, available - 360));
    return std::clamp(g_sideWidth, kMinSideWidth, maximum);
}

// Moves a control without copying its old pixels to the new spot, then repaints it. The default
// copy leaves stale pieces of owner-drawn buttons, sliders and edit boxes behind when the window
// is resized.
void MoveControl(HWND control, int x, int y, int width, int height) {
    SetWindowPos(control, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
    InvalidateRect(control, nullptr, FALSE);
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
        MoveControl(control, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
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
        std::vector<HWND> items;
        for (HWND item : g_segments[static_cast<size_t>(group)]) {
            if (SegmentListed(group, (GetDlgCtrlID(item) - kSegmentControl) % 10)) items.push_back(item);
        }
        const int count = static_cast<int>(items.size());
        for (int i = 0; i < count; ++i) {
            const int x0 = rect.left + (rect.right - rect.left) * i / count;
            const int x1 = rect.left + (rect.right - rect.left) * (i + 1) / count;
            place(items[static_cast<size_t>(i)], {x0, rect.top, x1 + (i + 1 < count ? 1 : 0), rect.bottom});
        }
    };

    for (int i = 0; i < kRailPages; ++i) {
        MoveControl(g_railControls[static_cast<size_t>(i)], (kRailWidth - kRailButtonWidth) / 2,
                    8 + i * (kRailButtonHeight + 6), kRailButtonWidth, kRailButtonHeight);
    }
    MoveControl(g_railControls[kRailPages], (kRailWidth - kRailButtonWidth) / 2,
                client.bottom - kRailButtonHeight - 8, kRailButtonWidth, kRailButtonHeight);
    MoveControl(g_statusControl, layout.status.left + kMargin + 26, layout.status.top + 7,
                layout.status.right - layout.status.left - 2 * kMargin - 26, kStatusHeight - 12);

    switch (g_page) {
    case Page::Record: {
        if (g_developerMode) button(kDurationControl, {right - 190, kHeaderHeight + 4, right, top - 4});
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
            layout.summary = card({sideRect.left, top + 270, sideRect.right, top + 270 + 9 * 22 + 24}, L"");
            button(kOpenFolderControl, {sideRect.left, layout.summary.bottom + 10, sideRect.right,
                                        layout.summary.bottom + 10 + 34});
        }
        break;
    }
    case Page::Calibrate: {
        const int gap = 10;
        const int cLeft = kRailWidth + gap;
        const int cRight = std::max(static_cast<int>(client.right) - gap, cLeft + 700);
        const int cTop = kHeaderHeight + kAccentHeight + 30;
        const int cBottom = std::max(static_cast<int>(layout.status.top) - gap, cTop + 500);
        const int panelLeft = std::max(cRight - 380, cLeft + 340);
        const int videoRight = panelLeft - gap;

        // Left: live video, hint line and histogram.
        layout.histogram = {cLeft, cBottom - 130, videoRight, cBottom};
        layout.calHint = {cLeft, layout.histogram.top - 24, videoRight, layout.histogram.top - 2};
        layout.previewFrame = {cLeft, cTop, videoRight, layout.calHint.top - 2};
        place(g_calPreviewControl, {layout.previewFrame.left + 1, layout.previewFrame.top + 1,
                                    layout.previewFrame.right - 1, layout.previewFrame.bottom - 1});

        // Right: brightness, contrast, calibration and grabber cards.
        int y = cTop;
        const auto adjustment = [&](const wchar_t* title, HWND edit, int minusId, int plusId, HWND slider, int revertId) {
            const RECT c = card({panelLeft, y, cRight, y + 72}, title);
            const int cl = c.left + 14;
            const int cr = c.right - 14;
            const int row = c.top + 34;
            field(edit, {cl, row, cl + 56, row + 30});
            button(minusId, {cl + 62, row, cl + 90, row + 30});
            place(slider, {cl + 94, row, cr - 108, row + 30});
            button(plusId, {cr - 104, row, cr - 76, row + 30});
            button(revertId, {cr - 70, row, cr, row + 30});
            y = c.bottom + 8;
        };
        adjustment(L"Brightness", g_calBrightnessEdit, kCalBrightnessMinus, kCalBrightnessPlus,
                   g_calBrightnessSlider, kCalBrightnessRevert);
        adjustment(L"Contrast", g_calContrastEdit, kCalContrastMinus, kCalContrastPlus,
                   g_calContrastSlider, kCalContrastRevert);

        const RECT calibration = card({panelLeft, y, cRight, y + 286}, L"Calibration");
        {
            const int cl = calibration.left + 14;
            const int cr = calibration.right - 14;
            const int mid = (cl + cr) / 2;
            int row = calibration.top + 34;
            button(kCalLiveControl, {cl, row, cl + 180, row + 26});
            button(kCalResetControl, {cr - 150, row - 2, cr, row + 28});
            label(L"Manual calibration:\n1. Select Pick black point, then click a black pixel.\n"
                  L"2. Select Pick white point, then click a white pixel.\n"
                  L"3. Select Manual calibration and confirm.\nAuto calibration selects both points for you.",
                  {cl, row + 34, cr, row + 34 + 82}, g_fonts.note, kMutedColor, DT_LEFT | DT_TOP | DT_WORDBREAK);
            row += 118;
            button(kCalPickBlackControl, {cl, row, mid - 3, row + 30});
            button(kCalPickWhiteControl, {mid + 3, row, cr, row + 30});
            row += 36;
            button(kCalManualControl, {cl, row, mid - 3, row + 30});
            button(kCalAutoControl, {mid + 3, row, cr, row + 30});
            row += 38;
            layout.calInstruction = {cl, row, cr, row + 34};
            layout.calPoints = {cl, row + 36, cr, row + 56};
        }
        y = calibration.bottom + 8;

        const RECT device = card({panelLeft, y, cRight, y + 128}, L"Grabber");
        {
            const int cl = device.left + 14;
            const int cr = device.right - 14;
            int row = device.top + 30;
            // User and password for the grabber login; the grabber address is the NDI device IP.
            const int userLabel = 34;
            const int passwordLabel = 58;
            const int connectWidth = 84;
            const int fieldWidth = (cr - cl - userLabel - passwordLabel - connectWidth - 24) / 2;
            const int userLeft = cl + userLabel;
            label(L"User", {cl, row, userLeft, row + 28}, g_fonts.note, kMutedColor);
            field(g_grabberUserControl, {userLeft, row, userLeft + fieldWidth, row + 28});
            const int passwordLeft = userLeft + fieldWidth + 8 + passwordLabel;
            label(L"Password", {passwordLeft - passwordLabel, row, passwordLeft, row + 28}, g_fonts.note, kMutedColor);
            field(g_grabberPasswordControl, {passwordLeft, row, passwordLeft + fieldWidth, row + 28});
            button(kGrabberConnectControl, {cr - connectWidth, row, cr, row + 28});
            row += 32;
            button(kCalReadControl, {cl, row, cl + 100, row + 28});
            button(kCalApplyControl, {cl + 106, row, cl + 230, row + 28});
            button(kCalSaveControl, {cl + 236, row, cr, row + 28});
            row += 32;
            button(kDevicePageControl, {cl, row, cr, row + 28});
        }
        y = device.bottom + 8;
        if (y + 30 <= cBottom) {
            label(L"To change brightness and contrast in the NDI device, enter the User and Password and "
                  L"select Connect (default: Admin / Admin).",
                  {panelLeft, y, cRight, y + 32}, g_fonts.note, kAmberColor, DT_LEFT | DT_TOP | DT_WORDBREAK);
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

        // Left column: NDI settings (device IP and groups) and the source.
        const RECT device = card({l0, sTop, l1, sTop + 186}, L"NDI settings");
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

        button(kDeveloperModeControl, {l0 + 8, sBottom - 70, l1, sBottom - 42});
        button(kDefaultSettingsControl, {l0, sBottom - 34, l1, sBottom});

        const RECT source = card({l0, device.bottom + gap, l1, sBottom - 70 - gap}, L"Source");
        layout.sourceHint = {source.left + 16, source.top + 10, source.right - 16, source.top + 30};
        place(g_sourceListControl, {source.left + 16, source.top + 34, source.right - 16, source.top + 68});
        layout.sourceInfo = {source.left + 16, source.top + 76, source.right - 16, source.bottom - 50};
        button(kRefreshControl, {source.left + 16, source.bottom - 44, source.right - 16, source.bottom - 14});

        // Right column: compact recording options at the bottom, preview above them.
        const int r0 = l1 + gap;
        const int r1 = sRight;
        const int format = static_cast<int>(SendMessageW(g_formatControl, CB_GETCURSEL, 0, 0));
        const bool mp4 = !IsAviFormatIndex(format);
        const bool customFps = SendMessageW(g_frameRateControl, CB_GETCURSEL, 0, 0) == kCustomFrameRate;
        // With the extra frame rates listed there is no room beside them, so Color gets its own row.
        const bool colorOwnRow = SegmentListed(kSegmentFrameRate, 0);
        const int rows = 2 + (mp4 ? 1 : 0) + (colorOwnRow ? 1 : 0);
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
                field(g_customBitrateControl, {segmentsRight - 110, y, segmentsRight - 40, y + rowHeight});
                label(L"Mbps", {segmentsRight - 36, y, segmentsRight, y + rowHeight}, g_fonts.note, kMutedColor);
                segmentsRight -= 118;
            }
            segments(kSegmentBitrate, {valueLeft, y, segmentsRight, y + rowHeight});
            place(g_variableBitrateControl, {extraLeft + 8, y, options.right - 16, y + rowHeight});
            y += rowHeight + rowGap;
        }
        key(L"RECORD FPS", keyLeft, 92);
        const int colorRight = options.right - 16;
        const int colorLeft = colorRight - 240;
        int fpsRight = colorOwnRow ? colorRight : colorLeft - 72;
        if (!colorOwnRow) key(L"COLOR", colorLeft - 62, 56);
        if (customFps) {
            field(g_customFrameRateControl, {fpsRight - 64, y, fpsRight, y + rowHeight});
            fpsRight -= 72;
        }
        segments(kSegmentFrameRate, {valueLeft, y, fpsRight, y + rowHeight});
        if (colorOwnRow) {
            y += rowHeight + rowGap;
            key(L"COLOR", keyLeft, 92);
            segments(kSegmentColor, {valueLeft, y, valueLeft + 240, y + rowHeight});
        } else {
            segments(kSegmentColor, {colorLeft, y, colorRight, y + rowHeight});
        }
        // Output file, above the recording options.
        const int saveHeight = 76;
        const RECT save = card({r0, options.top - gap - saveHeight, r1, options.top - gap}, L"Save to");
        const RECT pathBox{save.left + 16, save.top + 34, save.right - 16 - 92 - 8, save.top + 66};
        field(g_pathControl, pathBox);
        button(kBrowseControl, {pathBox.right + 8, pathBox.top, save.right - 16, pathBox.bottom});

        const RECT preview = card({r0, sTop, r1, save.top - gap}, L"Preview");
        const int roiRow = g_developerMode ? 36 : 0;
        layout.previewFrame = {preview.left + 14, preview.top + 32, preview.right - 14, preview.bottom - 54 - roiRow};
        place(g_previewControl, {layout.previewFrame.left + 1, layout.previewFrame.top + 1,
                                 layout.previewFrame.right - 1, layout.previewFrame.bottom - 1});
        const int toolsTop = preview.bottom - 44 - roiRow;
        if (g_developerMode) {
            // Region of interest, under the mask tools.
            const int ry = toolsTop + 36;
            label(L"ROI (px)", {preview.left + 14, ry, preview.left + 80, ry + 28}, g_fonts.note, kMutedColor);
            static const wchar_t* const names[] = {L"X", L"Y", L"W", L"H"};
            int x = preview.left + 84;
            for (int i = 0; i < 4; ++i) {
                label(names[i], {x, ry, x + 16, ry + 28}, g_fonts.note, kMutedColor);
                field(g_roiControls[i], {x + 16, ry, x + 82, ry + 28});
                x += 90;
            }
            button(kDrawRoiControl, {x + 4, ry, x + 104, ry + 28});
            button(kClearRoiControl, {x + 110, ry, x + 210, ry + 28});
        }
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
        // Calibrate: a ring with the left half filled.
        circle(9.5);
        graphics.FillPie(&brush, cx - s(9.5), cy - s(9.5), s(19), s(19), 90.0f, 180.0f);
        break;
    }
    case 2: {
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
        const COLORREF color = disabled ? RGB(85, 85, 85) :
            (selected ? RGB(255, 255, 255) : RGB(170, 170, 170));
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
        // After Stop the button stays disabled and amber until the video file is complete.
        const bool saving = g_recording && g_stopRequested.load();
        const COLORREF inner = saving ? kAmberColor : (disabled ? RGB(90, 90, 90) : kRedColor);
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
        DrawTextIn(dc, text, caption, g_fonts.normal, saving ? kAmberColor : (disabled ? kMutedColor : kTextColor),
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
        const bool open = button.index == kOtherSegment && OtherSegmentOpen(button.group);
        const COLORREF fill = disabled ? (on ? kSelectedColor : RGB(23, 23, 23)) :
            (on ? kSelectedColor : (pressed ? RGB(45, 45, 45) : (open ? RGB(58, 58, 58) : RGB(34, 34, 34))));
        const COLORREF border = on ? RGB(42, 122, 146) : (disabled ? RGB(40, 40, 40) : RGB(51, 51, 51));
        const COLORREF color = on ? kSelectedTextColor : (disabled ? RGB(85, 85, 85) : RGB(187, 187, 187));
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
    case ButtonKind::Accent:
        fill = pressed ? RGB(20, 80, 98) : kSelectedColor;
        color = RGB(255, 255, 255);
        border = RGB(42, 122, 146);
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
    const int controlId = GetDlgCtrlID(control);
    if (!disabled && ((controlId == kCalPickBlackControl && g_pickMode == PickMode::Black) ||
                      (controlId == kCalPickWhiteControl && g_pickMode == PickMode::White) ||
                      (controlId == kCalManualControl && CalibrationReady()))) {
        fill = kGreenColor;
        color = RGB(0, 0, 0);
        border = kGreenColor;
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
        return g_stopRequested.load() ? Badge{L"SAVING VIDEO...", kAmberColor, RGB(40, 28, 0)}
                                      : Badge{L"\u25CF RECORDING", kRedColor, RGB(255, 255, 255)};
    }
    if (g_drawingPrivacyMask) {
        return {L"DRAWING MASK " + std::to_wstring(g_privacyMasks.size() + 1) + L" \u2013 drag on the picture",
                kCyanColor, RGB(6, 38, 47)};
    }
    if (NetworkConnectionLost()) return {L"NO NETWORK CONNECTION", kOrangeColor, RGB(255, 255, 255)};
    if (g_page == Page::Calibrate) {
        if (g_calibrating) return {L"CALIBRATING", kAmberColor, RGB(40, 28, 0)};
        if (!g_calOutcome.empty()) {
            return {g_calOutcome, g_calOutcomeOk ? kGreenColor : kAmberColor,
                    g_calOutcomeOk ? RGB(10, 42, 20) : RGB(40, 28, 0)};
        }
        if (!g_grabberConnected) return {L"NOT CONNECTED", kRedColor, RGB(255, 255, 255)};
    }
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
    std::wstring resolution = L"-";
    if (const auto frame = CurrentPreviewFrame()) {
        resolution = std::to_wstring(frame->sourceWidth) + L" \u00D7 " + std::to_wstring(frame->sourceHeight);
    }
    if (const auto roi = ActiveRegionOfInterest()) {
        resolution += L" \u2192 ROI " + std::to_wstring(roi->width) + L" \u00D7 " + std::to_wstring(roi->height);
    }
    RECT rows = g_layout.summary;
    InflateRect(&rows, -14, -12);
    PaintRows(dc, rows, {{L"Format", FormatName()}, {L"Resolution", resolution},
                         {L"Record FPS", FrameRateName()}, {L"Color", ColorName()},
                         {L"Privacy masks", MaskCountText()},
                         {L"Save to", folder == L"." ? L"Application folder" : folder},
                         {L"Free space", freeSpace},
                         {L"File size", g_recording ? FormatRecordingSize(g_diskStatus.recordingBytes) : L"-"}});
    const uint64_t dropped = g_droppedFrames.load();
    const RECT dropRow{rows.left, rows.top + 8 * 22, rows.right, rows.top + 9 * 22};
    DrawTextIn(dc, L"Dropped frames", {dropRow.left, dropRow.top, dropRow.left + 120, dropRow.bottom},
               g_fonts.note, kMutedColor, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextIn(dc, std::to_wstring(dropped), {dropRow.left + 120, dropRow.top, dropRow.right, dropRow.bottom},
               g_fonts.note, dropped > 0 ? kAmberColor : kTextColor, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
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
    if (frame) {
        wchar_t text[64]{};
        swprintf_s(text, L"%d \u00D7 %d \u00B7 %.2f FPS", frame->sourceWidth, frame->sourceHeight,
                   frame->frameRateD > 0 ? static_cast<double>(frame->frameRateN) / frame->frameRateD : 0.0);
        video = text;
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
                            {L"Connection", connection, connectionColor}};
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

void PaintCalibratePage(HDC dc) {
    FrameColor(dc, g_layout.previewFrame, g_pickMode != PickMode::None ? kCyanColor : RGB(44, 44, 44),
               g_pickMode != PickMode::None ? 2 : 1);

    RECT hint = g_layout.calHint;
    RECT pixel = hint;
    const int split = std::max(hint.left + 200, hint.right - 270);
    hint.right = split;
    pixel.left = split;
    DrawTextIn(dc, L"Wheel zooms \u00B7 drag pans \u00B7 double-click resets \u00B7 click picks a pixel", hint,
               g_fonts.note, kMutedColor, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    DrawTextIn(dc, CalibrationPixelText(), pixel, g_fonts.note, kTextColor,
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    DrawTextIn(dc, CalibrationInstruction(), g_layout.calInstruction, g_fonts.note, kCyanColor,
               DT_LEFT | DT_TOP | DT_WORDBREAK);
    DrawTextIn(dc, CalibrationPointsText(), g_layout.calPoints, g_fonts.note, kTextColor,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    // Histogram of the raw Y values of the live video.
    const RECT& box = g_layout.histogram;
    if (box.right <= box.left || box.bottom - box.top <= 20) return;
    FillColor(dc, box, RGB(0, 70, 45));
    const int width = box.right - box.left;
    const int bottom = box.bottom - 20;
    for (int i = 0; i <= 5; ++i) {
        const int x = box.left + i * (width - 1) / 5;
        FillColor(dc, {x, box.top, x + 1, bottom}, RGB(0, 105, 70));
        const std::wstring text = i == 5 ? L"255" : std::to_wstring(i * 50);
        const int textWidth = TextWidth(g_fonts.note, text);
        const int left = i == 5 ? x - textWidth - 2 : x + 2;
        DrawTextIn(dc, text, {left, bottom + 1, left + textWidth + 4, box.bottom}, g_fonts.note, RGB(255, 255, 255),
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
    const auto frame = FreshCalibrationFrame();
    if (!frame) return;
    const int peak = *std::max_element(frame->histogram.begin(), frame->histogram.end());
    if (peak == 0) return;
    for (int i = 0; i < 256; ++i) {
        const int x = box.left + i * (width - 1) / 255;
        const int height = static_cast<int>(static_cast<int64_t>(frame->histogram[static_cast<size_t>(i)]) *
                                            (bottom - box.top) / peak);
        if (height > 0) FillColor(dc, {x, bottom - height, x + 1, bottom}, RGB(255, 255, 255));
    }
    const int titleWidth = TextWidth(g_fonts.bold, L"Histogram");
    DrawTextIn(dc, L"Histogram", {box.left + (width - titleWidth) / 2, box.top + 2, box.left + (width + titleWidth) / 2 + 4,
               box.top + 22}, g_fonts.bold, RGB(255, 255, 0), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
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
    if (g_developerMode) {
        const int helpTop = g_layout.rail.bottom - kRailButtonHeight - 8;
        const RECT developer{g_layout.rail.left, helpTop - 50, g_layout.rail.right, helpTop - 8};
        DrawTextIn(dc, L"Developer\nmode", developer, g_fonts.bold, kRedColor, DT_CENTER | DT_VCENTER);
    }
    for (const auto& card : g_layout.cards) PaintCard(dc, card);
    for (const auto& field : g_layout.fields) PaintField(dc, field.first, field.second);
    for (const auto& label : g_layout.labels) DrawTextIn(dc, label.text, label.rect, label.font, label.color, label.format);
    switch (g_page) {
    case Page::Record: PaintRecordPage(dc); break;
    case Page::Calibrate: PaintCalibratePage(dc); break;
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
            const ULONGLONG start = g_recordStart.load();
            if (g_recording && !g_stopRequested.load() && !g_recordEnd.load() &&
                RecordingDurationReached(start, GetTickCount64(), g_activeDurationMs)) {
                StopRecording();
                SetStatus(L"Recording duration reached. Saving video...");
            }
            UpdateStreamInformation();
            UpdateConnectionState();
            InvalidateRect(g_previewControl, nullptr, FALSE);
            if (g_page == Page::Calibrate) TickCalibrationPage();
            RECT client{};
            GetClientRect(window, &client);
            const RECT chrome{kRailWidth, 0, client.right, kHeaderHeight + kAccentHeight + 24};
            InvalidateRect(window, &chrome, FALSE);
        } else if (wParam == kLiveApplyTimer) {
            KillTimer(window, kLiveApplyTimer);
            if (g_deviceBusy) {
                SetTimer(window, kLiveApplyTimer, 250, nullptr);
            } else if (g_grabberConnected && !g_calibrating) {
                ApplyGrabber(true);
            }
        }
        return 0;
    case kDeviceMessage: {
        std::unique_ptr<DeviceResult> result(reinterpret_cast<DeviceResult*>(lParam));
        OnDeviceResult(*result);
        return 0;
    }
    case kCalibrationValuesMessage:
        SetCalibrationControls(static_cast<int>(wParam) - 1000, static_cast<int>(lParam));
        return 0;
    case WM_COMMAND: {
        const int id = LOWORD(wParam);
        const int code = HIWORD(wParam);
        const HWND control = reinterpret_cast<HWND>(lParam);
        // Owner-drawn buttons report a quick second click as a double-click. Only the zoom
        // and value buttons repeat; every other button acts once.
        if (code == BN_DOUBLECLICKED && id == kDeveloperModeControl) {
            if (!g_developerMode && GetKeyState(VK_SHIFT) < 0) SetDeveloperMode(true);
            return 0;
        }
        if (code == BN_DOUBLECLICKED && g_buttonStyles.count(control) && !RepeatsOnDoubleClick(id)) {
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
            OnCalibrationEdit(control, code);
            if (code == EN_SETFOCUS || code == EN_KILLFOCUS) {
                for (const auto& field : g_layout.fields) {
                    if (field.first == control) InvalidateRect(window, &field.second, FALSE);
                }
            } else if (code == EN_CHANGE && control == g_customBitrateControl && g_customBitrate) {
                SetWindowTextW(g_bitrateControl, TrimText(ControlText(g_customBitrateControl)).c_str());
            } else if (code == EN_CHANGE && (control == g_customFrameRateControl || control == g_pathControl)) {
                InvalidateRect(window, nullptr, FALSE);
            } else if (code == EN_CHANGE && id >= kRoiXControl && id <= kRoiHeightControl) {
                InvalidateRect(g_previewControl, nullptr, FALSE);
                InvalidateRect(window, nullptr, FALSE);
            }
            return 0;
        }
        if (HandleCalibrationCommand(id, code, control)) return 0;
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
        case kDeveloperModeControl:
            // Enabling needs Shift + double-click (handled above); a single click only turns it off.
            if (g_developerMode) {
                SetDeveloperMode(false);
            } else {
                SendMessageW(GetDlgItem(g_window, kDeveloperModeControl), BM_SETCHECK, BST_UNCHECKED, 0);
            }
            return 0;
        case kDurationControl:
            ChooseRecordingDuration();
            return 0;
        case kDrawRoiControl:
            if (g_drawingRoi) {
                CancelMaskDrawing();
                SetStatus(L"ROI drawing canceled.");
            } else if (g_developerMode && !g_recording) {
                CancelMaskDrawing();
                g_drawingRoi = true;
                SetStatus(L"Drag a rectangle in the preview over the area to record.");
                InvalidateRect(g_previewControl, nullptr, FALSE);
            }
            return 0;
        case kClearRoiControl:
            CancelMaskDrawing();
            SetRegionOfInterest(std::nullopt);
            SetStatus(L"Region of interest cleared. The full frame will be recorded.");
            return 0;
        case kPrivacyMaskControl:
            if (g_drawingRoi) CancelMaskDrawing();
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
        if (status->find(L"Recording video...") != 0 || !g_stopRequested.load()) {
            SetStatus(*status);
        }
        if (status->find(L"Recording failed:") == 0 ||
            *status == L"Recording failed with an unexpected error." ||
            status->find(L"Recording saved.") == 0 ||
            *status == L"Stopped before video arrived; no file was created.") {
            g_recording = false;
            g_diskStatus.recordingBytes.reset();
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
        ShutDownCalibration();
        {
            MSG pending{};
            while (PeekMessageW(&pending, window, kStatusMessage, kStatusMessage, PM_REMOVE)) {
                delete reinterpret_cast<std::wstring*>(pending.lParam);
            }
            while (PeekMessageW(&pending, window, kDeviceMessage, kDeviceMessage, PM_REMOVE)) {
                delete reinterpret_cast<DeviceResult*>(pending.lParam);
            }
        }
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        KillTimer(window, 1);
        KillTimer(window, 2);
        KillTimer(window, kLiveApplyTimer);
        g_performanceMonitor.reset();
        StopPreview();
        ShutDownCalibration();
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
    WNDCLASSEXW calibrateClass{};
    calibrateClass.cbSize = sizeof(calibrateClass);
    calibrateClass.style = CS_DBLCLKS;
    calibrateClass.lpfnWndProc = CalibratePreviewProcedure;
    calibrateClass.hInstance = instance;
    calibrateClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    calibrateClass.lpszClassName = kCalibratePreviewClass;
    WNDCLASSEXW sliderClass{};
    sliderClass.cbSize = sizeof(sliderClass);
    sliderClass.lpfnWndProc = SliderProcedure;
    sliderClass.hInstance = instance;
    sliderClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    sliderClass.lpszClassName = kSliderClass;
    return RegisterClassExW(&windowClass) && RegisterClassExW(&previewClass) &&
           RegisterClassExW(&calibrateClass) && RegisterClassExW(&sliderClass);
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
        if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE && ours && g_pickMode != PickMode::None) {
            g_pickMode = PickMode::None;
            RefreshCalibrationPage();
            continue;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    CoUninitialize();
    return static_cast<int>(message.wParam);
}
