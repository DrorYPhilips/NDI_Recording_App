// Renders the user-guide screenshots from the application's own window code.
// Usage: guide-screenshots <output-directory>
// Writes main-screen.png, calibrate.png, calibrating.png, settings.png, masking.png and recording.png.
#include "../src/main.cpp"

#include <iostream>

using std::max;
using std::min;
#include <gdiplus.h>

#pragma comment(lib, "gdiplus.lib")

namespace {

void Pump(int milliseconds) {
    const ULONGLONG end = GetTickCount64() + milliseconds;
    MSG message{};
    while (GetTickCount64() < end) {
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        Sleep(10);
    }
}

CLSID PngEncoder() {
    UINT count = 0, bytes = 0;
    Gdiplus::GetImageEncodersSize(&count, &bytes);
    std::vector<uint8_t> buffer(bytes);
    auto* encoders = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buffer.data());
    Gdiplus::GetImageEncoders(count, bytes, encoders);
    for (UINT i = 0; i < count; ++i) {
        if (std::wstring(encoders[i].MimeType) == L"image/png") return encoders[i].Clsid;
    }
    throw std::runtime_error("The PNG encoder is unavailable.");
}

// A synthetic 1280x720 source picture: gradient, clock, circle and a QR-like pattern.
std::shared_ptr<PreviewFrame> MakeSampleFrame() {
    constexpr int width = 1280;
    constexpr int height = 720;
    Gdiplus::Bitmap bitmap(width, height, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics graphics(&bitmap);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
        Gdiplus::LinearGradientBrush background(Gdiplus::Point(0, 0), Gdiplus::Point(width, height),
                                                Gdiplus::Color(255, 38, 64, 110), Gdiplus::Color(255, 150, 182, 210));
        graphics.FillRectangle(&background, 0, 0, width, height);
        Gdiplus::SolidBrush orange(Gdiplus::Color(255, 255, 165, 0));
        graphics.FillEllipse(&orange, 170, 210, 330, 330);
        Gdiplus::FontFamily family(L"Segoe UI");
        Gdiplus::Font font(&family, 96, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush white(Gdiplus::Color(255, 255, 255, 255));
        graphics.DrawString(L"12:34:56", -1, &font, Gdiplus::PointF(560, 90), &white);
        Gdiplus::SolidBrush black(Gdiplus::Color(255, 0, 0, 0));
        for (int y = 0; y < 9; ++y) {
            for (int x = 0; x < 9; ++x) {
                if ((x * 7 + y * 3 + x * y) % 3 != 0) graphics.FillRectangle(&black, 1080 + x * 16, 540 + y * 16, 16, 16);
            }
        }
    }
    Gdiplus::BitmapData data{};
    const Gdiplus::Rect area(0, 0, width, height);
    if (bitmap.LockBits(&area, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &data) != Gdiplus::Ok) {
        throw std::runtime_error("Could not draw the sample frame.");
    }
    auto frame = std::make_shared<PreviewFrame>();
    frame->width = width;
    frame->height = height;
    frame->sourceWidth = 1920;
    frame->sourceHeight = 1080;
    frame->frameRateN = 60;
    frame->frameRateD = 1;
    frame->pixels.resize(static_cast<size_t>(width) * height * 4);
    for (int y = 0; y < height; ++y) {
        std::copy_n(static_cast<const uint8_t*>(data.Scan0) + static_cast<ptrdiff_t>(y) * data.Stride,
                    static_cast<size_t>(width) * 4,
                    frame->pixels.data() + static_cast<size_t>(y) * width * 4);
    }
    bitmap.UnlockBits(&data);
    return frame;
}

void ShowFrame(const std::shared_ptr<PreviewFrame>& source) {
    auto frame = std::make_shared<PreviewFrame>(*source);
    frame->received = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(g_previewMutex);
        g_previewFrame = frame;
        g_previewError.clear();
    }
    UpdateStreamInformation();
    InvalidateRect(g_previewControl, nullptr, FALSE);
}

// The same picture as the calibration video: its green channel as luma, like a monochrome grabber.
std::shared_ptr<grabber::GrayFrame> MakeGrayFrame(const PreviewFrame& source) {
    auto gray = std::make_shared<grabber::GrayFrame>();
    gray->width = source.width;
    gray->height = source.height;
    gray->stride = (source.width + 3) & ~3;
    gray->pixels.assign(static_cast<size_t>(gray->stride) * source.height, 0);
    for (int y = 0; y < source.height; ++y) {
        for (int x = 0; x < source.width; ++x) {
            const uint8_t value = source.pixels[(static_cast<size_t>(y) * source.width + x) * 4 + 1];
            gray->pixels[static_cast<size_t>(y) * gray->stride + x] = value;
            ++gray->histogram[value];
        }
    }
    return gray;
}

void ShowCalibrationFrame(const std::shared_ptr<grabber::GrayFrame>& source) {
    auto frame = std::make_shared<grabber::GrayFrame>(*source);
    frame->received = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(g_calSession.mutex);
        g_calSession.frame = frame;
        g_calSession.error.clear();
    }
    InvalidateRect(g_calPreviewControl, nullptr, FALSE);
}

void SaveWindow(HWND window, const std::wstring& path, const CLSID& png) {
    RECT outer{}, visible{};
    GetWindowRect(window, &outer);
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof(visible)))) {
        visible = outer;
    }
    const int outerWidth = outer.right - outer.left;
    const int outerHeight = outer.bottom - outer.top;
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, outerWidth, outerHeight);
    HGDIOBJ previous = SelectObject(memory, bitmap);
    const BOOL printed = PrintWindow(window, memory, PW_RENDERFULLCONTENT);
    SelectObject(memory, previous);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    if (!printed) {
        DeleteObject(bitmap);
        throw std::runtime_error("Could not capture the application window.");
    }
    {
        Gdiplus::Bitmap full(bitmap, nullptr);
        std::unique_ptr<Gdiplus::Bitmap> cropped(full.Clone(
            Gdiplus::Rect(visible.left - outer.left, visible.top - outer.top,
                          visible.right - visible.left, visible.bottom - visible.top),
            PixelFormat24bppRGB));
        if (!cropped || cropped->Save(path.c_str(), &png, nullptr) != Gdiplus::Ok) {
            DeleteObject(bitmap);
            throw std::runtime_error("Could not save a screenshot.");
        }
    }
    DeleteObject(bitmap);
    std::wcout << L"Saved " << path << L'\n';
}

void Capture(HWND window, const std::shared_ptr<PreviewFrame>& frame,
             const std::wstring& path, const CLSID& png) {
    ShowFrame(frame);
    Pump(400);
    ShowFrame(frame);
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    Pump(400);
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    Pump(400);
    SaveWindow(window, path, png);
}

// Fixed system figures, so the screenshots do not show the load of the build machine.
void ShowDemoSystemStatus(std::optional<double> bytesPerSecond) {
    g_systemLoad = {22.0, 35.0, 4.0, 6.0};
    g_diskStatus.root = L"D:\\";
    g_diskStatus.freeBytes = 412 * kGigabyte;
    g_diskStatus.totalBytes = 931 * kGigabyte;
    g_diskStatus.level = DiskSpaceLevel::Ok;
    g_diskStatus.recordingBytes = bytesPerSecond ? std::optional<ULONGLONG>(2 * kGigabyte) : std::nullopt;
    g_diskStatus.bytesPerSecond = bytesPerSecond;
}

void Run(const std::wstring& outputDirectory) {
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    if (!RegisterWindowClasses(instance)) {
        throw std::runtime_error("Could not register the screenshot window classes.");
    }
    g_ndiSettings.deviceIp = L"172.22.2.2";
    g_ndiSettings.groups = kDefaultNdiGroups;
    HWND window = CreateWindowExW(0, kWindowClass, kWindowTitle, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                  60, 40, 1180, 820, nullptr, nullptr, instance, nullptr);
    if (!window) throw std::runtime_error("Could not create the screenshot window.");
    // Keep the demonstration figures instead of sampling this PC.
    KillTimer(window, 1);
    ShowWindow(window, SW_SHOWNOACTIVATE);

    NdiSource source;
    source.name = L"PRO CONVERT (External NDI Frame Grabber)";
    source.ndiName = "PRO CONVERT (External NDI Frame Grabber)";
    source.address = "172.22.2.2:5961";
    NdiSource other;
    other.name = L"INTRASIGHT-PLUS (Cath Lab 1)";
    other.ndiName = "INTRASIGHT-PLUS (Cath Lab 1)";
    other.address = "172.22.1.2:5961";
    g_sources = {source, other};
    for (const auto& item : g_sources) {
        SendMessageW(g_sourceControl, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.name.c_str()));
    }
    SendMessageW(g_sourceControl, CB_SETCURSEL, 0, 0);
    SyncSourceList();
    g_previewName = source.ndiName;
    g_previewAddress = source.address;
    SetWindowTextW(g_pathControl, L"D:\\Recordings\\Rec_021226_1325.avi");
    ShowDemoSystemStatus(std::nullopt);

    const auto frame = MakeSampleFrame();
    const CLSID png = PngEncoder();
    const auto output = [&](const wchar_t* name) { return outputDirectory + L"\\" + name; };

    SetPage(Page::Record);
    SetStatus(L"Press Start recording. Video only.");
    Capture(window, frame, output(L"main-screen.png"), png);

    SetPage(Page::Settings);
    Capture(window, frame, output(L"settings.png"), png);

    // Calibrate: connected to the grabber, black and white points picked on the dark and bright areas.
    g_connectAttempted = true;
    g_grabberConnected = true;
    ShowGrabberSettings({-13, 109});
    SetPage(Page::Calibrate);
    // The sample picture replaces any live video that a real source on this network might send.
    StopCalibrationReceiver();
    const auto gray = MakeGrayFrame(*frame);
    ShowCalibrationFrame(gray);
    if (const auto points = grabber::FindAutoPoints(*gray)) {
        g_blackPoint = POINT{points->first.x, points->first.y};
        g_whitePoint = POINT{points->second.x, points->second.y};
        g_manualReady = true;
    }
    g_selectedPixel = POINT{640, 360};
    UpdateCalibrationControls();
    const auto captureCalibration = [&](const wchar_t* name) {
        ShowFrame(frame);
        ShowCalibrationFrame(gray);
        Pump(400);
        ShowFrame(frame);
        ShowCalibrationFrame(gray);
        RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
        Pump(400);
        RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW | RDW_ALLCHILDREN);
        Pump(400);
        SaveWindow(window, output(name), png);
    };
    SetStatus(L"Connected. Settings read from grabber.");
    captureCalibration(L"calibrate.png");

    // The same page while a calibration runs: amber badge and overlay, controls locked except Cancel.
    g_calibrating = true;
    g_pickMode = PickMode::None;
    g_manualReady = false;
    g_deviceBusy = true;
    g_deviceLocks = true;
    ShowGrabberSettings({-27, 131});
    UpdateCalibrationControls();
    SetStatus(L"Calibrating, round 2: white point...");
    captureCalibration(L"calibrating.png");
    g_calibrating = false;
    g_deviceBusy = false;
    g_deviceLocks = false;
    ShowGrabberSettings({-13, 109});
    UpdateCalibrationControls();

    // Two masks over the clock and the QR-like pattern, and a third one being drawn.
    SetPage(Page::Settings);
    g_privacyMaskSource = source;
    g_privacyMasks = {{0.42, 0.10, 0.83, 0.30}, {0.83, 0.73, 0.97, 0.96}};
    g_drawingPrivacyMask = true;
    g_dragPrivacyMask = PrivacyMask{0.12, 0.27, 0.40, 0.77};
    UpdatePrivacyMaskControls();
    SetStatus(L"Drag a rectangle over a private area in the preview. Up to 5 masks. Right-drag pans, wheel zooms.");
    Capture(window, frame, output(L"masking.png"), png);
    g_dragPrivacyMask.reset();
    CancelMaskDrawing();

    SetPage(Page::Record);
    g_recordStart.store(GetTickCount64() - 761'000);
    g_recordingPath = L"D:\\Recordings\\Rec_021226_1312.avi";
    g_recording = true;
    EnableRecordingControls(false);
    SetWindowTextW(g_recordControl, L"Stop recording");
    ShowDemoSystemStatus(3.2 * 1024 * 1024);
    UpdateRecordingTimer();
    SetStatus(L"Recording video...");
    Capture(window, frame, output(L"recording.png"), png);

    g_recording = false;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: guide-screenshots <output-directory>\n";
        return 2;
    }
    const std::string output = argv[1];
    Gdiplus::GdiplusStartupInput startup;
    ULONG_PTR token = 0;
    Gdiplus::GdiplusStartup(&token, &startup, nullptr);
    int result = 0;
    try {
        Run(std::wstring(output.begin(), output.end()));
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    Gdiplus::GdiplusShutdown(token);
    // The demonstration window owns no NDI resources; skip WM_DESTROY, which shuts NDI down.
    std::_Exit(result);
}
