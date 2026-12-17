#include "../src/main.cpp"

#include <fstream>
#include <iostream>
#include <iterator>

namespace {

class TempDirectory {
public:
    TempDirectory() {
        wchar_t tempPath[MAX_PATH]{};
        wchar_t tempFile[MAX_PATH]{};
        if (!GetTempPathW(MAX_PATH, tempPath) ||
            !GetTempFileNameW(tempPath, L"ndr", 0, tempFile)) {
            throw std::runtime_error("Could not allocate a temporary test path.");
        }
        path_ = std::wstring(tempFile) + L".dir";
        DeleteFileW(tempFile);
        if (!CreateDirectoryW(path_.c_str(), nullptr)) {
            throw std::runtime_error("Could not create the temporary test directory.");
        }
    }

    ~TempDirectory() {
        DeleteFileW(File(L"test.mp4").c_str());
        DeleteFileW(File(L"test.avi").c_str());
        DeleteFileW(File(L"overflow.avi").c_str());
        DeleteFileW(File(L"lagarith.avi").c_str());
        DeleteFileW(File(L"bitrate.mp4").c_str());
        DeleteFileW(File(L"low-bitrate.mp4").c_str());
        DeleteFileW(File(L"high-bitrate.mp4").c_str());
        DeleteFileW(File(L"variable-bitrate.mp4").c_str());
        DeleteFileW(File(L"frame-rate.avi").c_str());
        DeleteFileW(File(L"frame-rate.mp4").c_str());
        DeleteFileW(File(L"existing.mp4").c_str());
        DeleteFileW(File(L"existing_1.mp4").c_str());
        DeleteFileW(File(L"existing.avi").c_str());
        DeleteFileW(File(L"drops.txt").c_str());
        DeleteFileW(File(L"size-test.avi").c_str());
        RemoveDirectoryW(File(L"existing_2.mp4").c_str());
        RemoveDirectoryW(path_.c_str());
    }

    std::wstring File(const wchar_t* name) const {
        return path_ + L"\\" + name;
    }

private:
    std::wstring path_;
};

void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void CheckNdiSettings(const TempDirectory& temp) {
    Require(DeviceWebPageUrl("172.22.2.2:5961") == L"http://172.22.2.2/" &&
            DeviceWebPageUrl("[fe80::1]:5961") == L"http://[fe80::1]/" &&
            DeviceWebPageUrl("").empty() && DeviceWebPageUrl("device.local:5961").empty() &&
            DeviceWebPageUrl("172.22.2.2") == L"http://172.22.2.2/" &&
            DeviceWebPageUrl("fe80::1") == L"http://[fe80::1]/",
            "The NDI device web page address is incorrect.");

    const std::wstring path = temp.File(L"settings\\settings.ini");
    NdiSettings settings;
    settings.deviceIp = L"10.0.0.5";
    settings.groups = L"Public,Intrasight_Plus,\u4e2d\u6587";
    SaveAppSettings(path, settings);
    NdiSettings loaded;
    LoadAppSettings(path, loaded);
    Require(loaded.deviceIp == settings.deviceIp, "The NDI device IP was not saved for the next start.");
    Require(loaded.groups == settings.groups, "The NDI receive groups were not saved for the next start.");
    NdiSettings cleared;
    cleared.deviceIp.clear();
    SaveAppSettings(path, cleared);
    LoadAppSettings(path, loaded);
    Require(loaded.deviceIp.empty(), "The cleared NDI device IP was not saved.");
    Require(loaded.groups == kDefaultNdiGroups, "Default NDI receive groups were not saved.");
    Require(WritePrivateProfileStringW(L"NDI", L"DeviceIp", nullptr, path.c_str()) != FALSE,
            "Could not remove the saved NDI device IP.");
    LoadAppSettings(path, loaded);
    Require(loaded.deviceIp == kDefaultDeviceIp, "A missing NDI device IP did not use the default.");
    Require(WritePrivateProfileStringW(L"NDI", L"GroupsUtf16", L"", path.c_str()) != FALSE,
            "Could not write blank NDI groups.");
    LoadAppSettings(path, loaded);
    Require(loaded.groups == kDefaultNdiGroups, "Blank saved NDI groups did not use the default.");
    DeleteFileW(path.c_str());
    LoadAppSettings(path, loaded);
    Require(loaded.groups == kDefaultNdiGroups, "A missing settings file did not use the default NDI groups.");
    bool invalidGroupsRejected = false;
    try { DecodeNdiGroups(L"004"); }
    catch (const std::runtime_error&) { invalidGroupsRejected = true; }
    Require(invalidGroupsRejected, "Invalid saved NDI groups were silently accepted.");
    Require(!AppFolder().empty() && AppSettingsPath() == AppFolder() + L"settings.ini",
            "The settings file is not stored next to the application.");
    DeleteFileW(path.c_str());
    RemoveDirectoryW(temp.File(L"settings").c_str());
}

void CheckNdiGroupDiscovery() {
    Require(NDIlib_initialize(), "Could not initialize NDI for group discovery.");
    struct NdiCleanup {
        NDIlib_find_instance_t finder = nullptr;
        NDIlib_send_instance_t sender = nullptr;
        ~NdiCleanup() {
            if (finder) NDIlib_find_destroy(finder);
            if (sender) NDIlib_send_destroy(sender);
            NDIlib_destroy();
        }
    } cleanup;
    NDIlib_send_create_t settings("NDI Recorder Group Test", "RecorderGroupTest", false, false);
    cleanup.sender = NDIlib_send_create(&settings);
    Require(cleanup.sender != nullptr, "Could not create an NDI group test source.");
    const auto* source = NDIlib_send_get_source_name(cleanup.sender);
    Require(source && source->p_ndi_name, "The NDI group test source has no name.");
    const std::string sourceName = source->p_ndi_name;
    cleanup.finder = CreateNdiFinder(L"", L"Public,RecorderGroupTest");
    Require(cleanup.finder != nullptr, "Could not create an NDI group finder.");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    bool found = false;
    while (std::chrono::steady_clock::now() < deadline && !found) {
        uint32_t count = 0;
        const auto* sources = NDIlib_find_get_current_sources(cleanup.finder, &count);
        for (uint32_t i = 0; sources && i < count; ++i) {
            if (sources[i].p_ndi_name && sourceName == sources[i].p_ndi_name) found = true;
        }
        if (!found) NDIlib_find_wait_for_sources(cleanup.finder, 250);
    }
    Require(found, "The finder did not discover a source in the configured NDI group.");
}

void CheckOutputCollisions(const TempDirectory& temp) {
    const auto path = temp.File(L"existing.mp4");
    Require(AvailableOutputPath(path) == path, "An unused output path should be unchanged.");
    for (const auto& filePath : {path, temp.File(L"existing_1.mp4"), temp.File(L"existing.avi")}) {
        HANDLE file = CreateFileW(filePath.c_str(), GENERIC_WRITE, 0, nullptr,
                                  CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        Require(file != INVALID_HANDLE_VALUE, "Could not create an existing-output test file.");
        const char marker = 'X';
        DWORD written = 0;
        const bool saved = WriteFile(file, &marker, 1, &written, nullptr) && written == 1;
        CloseHandle(file);
        Require(saved, "Could not write an existing-output test file.");
        if (filePath == path) {
            Require(AvailableOutputPath(path) == temp.File(L"existing_1.mp4"),
                    "The first collision should use suffix _1.");
        }
    }
    Require(CreateDirectoryW(temp.File(L"existing_2.mp4").c_str(), nullptr) != FALSE,
            "Could not create an occupied numbered output directory.");
    Require(AvailableOutputPath(path) == temp.File(L"existing_3.mp4") &&
            AvailableOutputPath(temp.File(L"existing.avi")) == temp.File(L"existing_1.avi") &&
            AvailableOutputPath(temp.File(L"capture.avi")) == temp.File(L"capture.avi") &&
            AvailableOutputPath(temp.File(L"capture")) == temp.File(L"capture"),
            "Numbered output did not preserve the extension or skip occupied names.");
    bool rejected = false;
    try { OutputPathAttributes(temp.File(L"invalid<name>.mp4")); }
    catch (const std::runtime_error&) { rejected = true; }
    Require(rejected, "An invalid output path was treated as an unused filename.");

    bool aviRejected = false;
    try { AviContainer existing(path, {}, kAviSegmentBytes); }
    catch (const std::runtime_error&) { aviRejected = true; }
    Require(aviRejected, "The AVI writer should not overwrite an existing file.");
    std::vector<uint8_t> pixels(16 * 16 * 4);
    NDIlib_video_frame_v2_t frame{};
    frame.xres = 16;
    frame.yres = 16;
    frame.FourCC = NDIlib_FourCC_video_type_BGRX;
    frame.frame_rate_N = 15;
    frame.frame_rate_D = 1;
    frame.line_stride_in_bytes = 16 * 4;
    frame.p_data = pixels.data();
    bool mp4Rejected = false;
    try { Mp4Writer existing(path, frame); }
    catch (const std::runtime_error&) { mp4Rejected = true; }
    Require(mp4Rejected, "The MP4 writer should not overwrite an existing file.");
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Require(file != INVALID_HANDLE_VALUE, "Existing recording disappeared during collision handling.");
    char marker = 0;
    DWORD read = 0;
    const bool unchanged = ReadFile(file, &marker, 1, &read, nullptr) && read == 1 &&
        marker == 'X' && GetFileSize(file, nullptr) == 1;
    CloseHandle(file);
    Require(unchanged, "An existing recording was modified during collision handling.");
}

void CheckFrameRateConversion() {
    Require(ParseFrameRate(L"1").numerator == 1 &&
            ParseFrameRate(L"85").numerator == 85 &&
            ParseFrameRate(L"29.970").numerator == 29970 &&
            ParseFrameRate(L"29.970").denominator == 1000 &&
            ParseFrameRate(L"7.5").numerator == 75 &&
            ParseFrameRate(L"7.5").denominator == 10,
            "Custom FPS did not preserve valid integer and fractional rates.");
    for (const wchar_t* invalid : {L"", L"0", L"0.999", L"85.001", L"86", L"-1",
                                   L"NaN", L"1e1", L"1.", L".5", L"1.0001", L"1..2",
                                   L" 30", L"30fps", L"999999999999999999"}) {
        bool rejected = false;
        try { ParseFrameRate(invalid); } catch (const std::runtime_error&) { rejected = true; }
        Require(rejected, "Custom FPS accepted an invalid value.");
    }

    class FrameCollector final : public VideoWriter {
    public:
        void Write(const NDIlib_video_frame_v2_t& frame) override {
            pixels.push_back(frame.p_data[0]);
            rate = {frame.frame_rate_N, frame.frame_rate_D};
        }
        void Finish() override {}
        std::vector<uint8_t> pixels;
        FrameRate rate{};
    };
    const auto makeFrame = [](uint8_t pixel, FrameRate rate) {
        auto frame = std::make_shared<CameraFrame>();
        frame->width = 2;
        frame->height = 2;
        frame->rateN = rate.numerator;
        frame->rateD = rate.denominator;
        frame->pixels.assign(16, pixel);
        return frame;
    };
    const auto start = std::chrono::steady_clock::time_point{};
    struct ConversionCase { FrameRate source; FrameRate target; int frames; };
    for (const auto& test : std::vector<ConversionCase>{
             {{60, 1}, {30, 1}, 120}, {{60, 1}, {15, 1}, 120},
             {{60, 1}, {15, 2}, 120}, {{15, 1}, {85, 1}, 30},
             {{60000, 1001}, {29970, 1000}, 120}, {{60, 1}, {1, 1}, 120}}) {
        FrameCollector writer;
        FrameRateConverter converter(writer, test.target);
        for (int i = 0; i < test.frames; ++i) {
            converter.Write(makeFrame(static_cast<uint8_t>(i), test.source),
                start + std::chrono::nanoseconds(FrameTime(
                    i, test.source.numerator, test.source.denominator, 1'000'000'000)));
        }
        const auto duration = std::chrono::nanoseconds(FrameTime(
            test.frames, test.source.numerator, test.source.denominator, 1'000'000'000));
        converter.Finish(start + duration);
        const int64_t countNumerator =
            int64_t{test.frames} * test.source.denominator * test.target.numerator;
        const int64_t countDenominator =
            int64_t{test.source.numerator} * test.target.denominator;
        Require(writer.pixels.size() ==
                    static_cast<size_t>((countNumerator + countDenominator - 1) / countDenominator) &&
                writer.rate.numerator == test.target.numerator &&
                writer.rate.denominator == test.target.denominator,
                "FPS conversion produced the wrong frame count or output rate.");
        for (size_t i = 0; i < writer.pixels.size(); ++i) {
            const auto expected = i * test.source.numerator * test.target.denominator /
                (int64_t{test.source.denominator} * test.target.numerator);
            Require(writer.pixels[i] == expected,
                    "FPS conversion selected the wrong source frame.");
        }
    }

    {
        // 60 -> 15 fps with arrival jitter must still pick every 4th source frame.
        FrameCollector jittered;
        FrameRateConverter jitterConverter(jittered, {15, 1});
        for (int i = 0; i < 240; ++i) {
            const int64_t jitterNs = (i * 7 % 11 - 5) * 1'000'000;
            const int64_t nominal = FrameTime(i, 60, 1, 1'000'000'000);
            jitterConverter.Write(makeFrame(static_cast<uint8_t>(i), {60, 1}),
                start + std::chrono::nanoseconds(std::max<int64_t>(0, nominal + jitterNs)));
        }
        jitterConverter.Finish(start + std::chrono::seconds(4));
        Require(jittered.pixels.size() == 60, "Jittered FPS conversion wrote the wrong frame count.");
        for (size_t i = 0; i < jittered.pixels.size(); ++i) {
            Require(jittered.pixels[i] == static_cast<uint8_t>(i * 4),
                    "Capture jitter changed which source frame was selected.");
        }
    }

    FrameCollector writer;
    FrameRateConverter converter(writer, {10, 1});
    converter.Write(makeFrame(0, {60, 1}), start);
    converter.Write(makeFrame(1, {60, 1}), start + std::chrono::milliseconds(100));
    converter.Write(makeFrame(2, {60, 1}), start + std::chrono::milliseconds(900));
    converter.Finish(start + std::chrono::seconds(1));
    Require(writer.pixels == std::vector<uint8_t>({0, 1, 1, 1, 1, 1, 1, 1, 1, 2}),
            "FPS conversion did not preserve duration across irregular capture intervals.");
    auto changed = makeFrame(3, {60, 1});
    changed->width = 1;
    bool rejected = false;
    try { converter.Write(changed, start + std::chrono::seconds(1)); }
    catch (const std::runtime_error&) { rejected = true; }
    Require(rejected, "FPS conversion hid a source size change.");
}

void CheckPrivacyMasks() {
    class FrameCollector final : public VideoWriter {
    public:
        void Write(const NDIlib_video_frame_v2_t& frame) override {
            width = frame.xres;
            height = frame.yres;
            stride = VideoStride(frame);
            pixels.resize(static_cast<size_t>(stride) * height);
            for (int y = 0; y < height; ++y) {
                std::copy_n(frame.p_data + static_cast<size_t>(y) * stride,
                            stride, pixels.data() + static_cast<size_t>(y) * stride);
            }
        }
        void Finish() override { finished = true; }
        int width = 0;
        int height = 0;
        int stride = 0;
        bool finished = false;
        std::vector<uint8_t> pixels;
    };

    constexpr int width = 4;
    constexpr int height = 3;
    constexpr int stride = 20;
    std::vector<uint8_t> source(static_cast<size_t>(stride) * height, 99);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            auto* pixel = source.data() + static_cast<size_t>(y) * stride + x * 4;
            pixel[0] = static_cast<uint8_t>(x + 1);
            pixel[1] = static_cast<uint8_t>(y + 2);
            pixel[2] = static_cast<uint8_t>(x + y + 3);
            pixel[3] = 255;
        }
    }
    NDIlib_video_frame_v2_t frame{};
    frame.xres = width;
    frame.yres = height;
    frame.FourCC = NDIlib_FourCC_video_type_BGRX;
    frame.line_stride_in_bytes = stride;
    frame.p_data = source.data();

    auto collector = std::make_unique<FrameCollector>();
    auto* captured = collector.get();
    PrivacyMaskWriter writer(std::move(collector), {
        {0.25, 1.0 / 3.0, 0.75, 2.0 / 3.0},
        {0.75, 0, 1, 1}
    });
    writer.Write(frame);
    writer.Finish();

    Require(captured->finished && captured->width == width && captured->height == height &&
            captured->stride == width * 4,
            "Privacy mask writer did not preserve the frame dimensions or finish.");
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto* output = captured->pixels.data() +
                static_cast<size_t>(y) * captured->stride + x * 4;
            const bool masked = (y == 1 && (x == 1 || x == 2)) || x == 3;
            if (masked) {
                Require(output[0] == 128 && output[1] == 128 &&
                        output[2] == 128 && output[3] == 255,
                        "A selected privacy mask did not produce an opaque gray rectangle.");
            } else {
                const auto* original = source.data() + static_cast<size_t>(y) * stride + x * 4;
                Require(std::equal(output, output + 4, original),
                        "Privacy masking changed pixels outside the selected rectangles.");
            }
        }
    }
    Require(source[static_cast<size_t>(stride) + 4] == 2,
            "Privacy masking modified the original capture frame.");
}

void CheckQueuedFrameRate(const std::wstring& path, RecordingFormat format,
                         std::optional<FrameRate> rate) {
    std::cout << "Checking queued FPS: format " << static_cast<int>(format)
              << ", rate " << (rate ? std::to_string(rate->numerator) + "/" +
                  std::to_string(rate->denominator) : "source") << '\n';
    CameraQueue queue;
    queue.recording = true;
    const auto start = std::chrono::steady_clock::now();
    constexpr int width = 96;
    constexpr int height = 64;
    for (int i = 0; i < 120; ++i) {
        auto frame = std::make_shared<CameraFrame>();
        frame->width = width;
        frame->height = height;
        frame->rateN = 60;
        frame->rateD = 1;
        frame->pixels.assign(static_cast<size_t>(width) * height * 4, static_cast<uint8_t>(i));
        Require(QueueFrame(queue, frame), "FPS test queue rejected a frame.");
        queue.frames.back().received = start + std::chrono::nanoseconds(
            FrameTime(i, 60, 1, 1'000'000'000));
    }
    StopQueue(queue, {}, start + std::chrono::seconds(2));
    RecordingOptions options;
    options.path = path;
    options.format = format;
    options.frameRate = rate;
    g_closing.store(true);
    struct RestoreClosing { ~RestoreClosing() { g_closing.store(false); } } restore;
    Require(WriteQueuedFrames(queue, options), "FPS test did not write a recording.");
    const FrameRate expectedRate = rate.value_or(FrameRate{60, 1});
    const int64_t expectedCount =
        (int64_t{2} * expectedRate.numerator + expectedRate.denominator - 1) /
        expectedRate.denominator;
    if (format == RecordingFormat::UncompressedAvi || format == RecordingFormat::LagarithAvi) {
        AVIFileInit();
        PAVIFILE file = nullptr;
        PAVISTREAM stream = nullptr;
        struct CloseAvi {
            PAVIFILE& file;
            PAVISTREAM& stream;
            ~CloseAvi() {
                if (stream) AVIStreamRelease(stream);
                if (file) AVIFileRelease(file);
                AVIFileExit();
            }
        } close{file, stream};
        CheckAviResult(AVIFileOpen(&file, path.c_str(), OF_READ, nullptr), L"Opening FPS test AVI");
        CheckAviResult(AVIFileGetStream(file, &stream, streamtypeVIDEO, 0), L"Reading FPS test AVI");
        AVISTREAMINFO info{};
        CheckAviResult(AVIStreamInfo(stream, &info, sizeof(info)), L"Reading FPS stream info");
        Require(int64_t{info.dwRate} * expectedRate.denominator ==
                    int64_t{info.dwScale} * expectedRate.numerator &&
                AVIStreamLength(stream) == expectedCount,
                "AVI did not save the selected FPS and duration.");
    } else {
        ComPtr<IMFSourceReader> reader;
        CheckHResult(MFCreateSourceReaderFromURL(path.c_str(), nullptr, &reader),
                     L"Opening FPS test MP4");
        const DWORD stream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
        ComPtr<IMFMediaType> type;
        CheckHResult(reader->GetNativeMediaType(stream, 0, &type), L"Reading FPS test format");
        UINT32 numerator = 0, denominator = 0;
        CheckHResult(MFGetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, &numerator, &denominator),
                     L"Reading recorded FPS");
        Require(numerator > 0 && denominator > 0 &&
                std::abs(10'000'000.0 * denominator / numerator -
                    10'000'000.0 * expectedRate.denominator / expectedRate.numerator) <= 1.0,
                "MP4 FPS differs from the requested rate by more than one 100 ns tick per frame.");
        int64_t count = 0, end = 0;
        for (;;) {
            DWORD flags = 0;
            ComPtr<IMFSample> sample;
            CheckHResult(reader->ReadSample(stream, 0, nullptr, &flags, nullptr, &sample),
                         L"Reading FPS test sample");
            if (sample) {
                LONGLONG time = 0, duration = 0;
                CheckHResult(sample->GetSampleTime(&time), L"Reading FPS sample time");
                CheckHResult(sample->GetSampleDuration(&duration), L"Reading FPS sample duration");
                Require(time >= end, "MP4 FPS sample timestamps overlap.");
                end = time + duration;
                ++count;
            }
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
        }
        const int64_t expectedEnd = FrameTime(expectedCount, expectedRate.numerator,
                                               expectedRate.denominator, 10'000'000);
        Require(count == expectedCount && std::abs(end - expectedEnd) <= 10'000,
                "MP4 FPS conversion changed the frame count or recording duration.");
    }
    Require(DeleteFileW(path.c_str()) != FALSE, "Could not remove the FPS test recording.");
}

void CheckAvi(const std::wstring& path, size_t frameBytes, size_t rowBytes) {
    AVIFileInit();
    PAVIFILE file = nullptr;
    PAVISTREAM stream = nullptr;
    try {
        CheckAviResult(AVIFileOpen(&file, path.c_str(), OF_READ, nullptr), L"Opening test AVI");
        CheckAviResult(AVIFileGetStream(file, &stream, streamtypeVIDEO, 0), L"Reading test AVI stream");
        std::vector<uint8_t> pixels(frameBytes);
        LONG bytes = 0;
        LONG samples = 0;
        CheckAviResult(AVIStreamRead(stream, 0, 1, pixels.data(), static_cast<LONG>(pixels.size()),
                                     &bytes, &samples), L"Reading test AVI frame");
        Require(samples == 1 && bytes == frameBytes, "AVI frame is incomplete.");
        Require(pixels[0] < 20 && pixels[frameBytes - rowBytes] > 230,
                "AVI frame is vertically inverted.");
    } catch (...) {
        if (stream) AVIStreamRelease(stream);
        if (file) AVIFileRelease(file);
        AVIFileExit();
        throw;
    }
    AVIStreamRelease(stream);
    AVIFileRelease(file);
    AVIFileExit();
}

void CheckMp4(const std::wstring& path) {
    ComPtr<IMFAttributes> attributes;
    CheckHResult(MFCreateAttributes(&attributes, 1), L"Creating reader attributes");
    CheckHResult(attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE),
                 L"Enabling video processing");
    ComPtr<IMFSourceReader> reader;
    CheckHResult(MFCreateSourceReaderFromURL(path.c_str(), attributes.Get(), &reader),
                 L"Opening test MP4");
    ComPtr<IMFMediaType> type;
    CheckHResult(MFCreateMediaType(&type), L"Creating decoder type");
    CheckHResult(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video), L"Setting decoder type");
    CheckHResult(type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12), L"Selecting decoded NV12");
    const DWORD videoStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    CheckHResult(reader->SetCurrentMediaType(videoStream, nullptr, type.Get()),
                 L"Configuring decoder");
    ComPtr<IMFMediaType> actualType;
    CheckHResult(reader->GetCurrentMediaType(videoStream, &actualType),
                 L"Getting decoded video format");
    UINT32 width = 0;
    UINT32 height = 0;
    CheckHResult(MFGetAttributeSize(actualType.Get(), MF_MT_FRAME_SIZE, &width, &height),
                 L"Getting decoded frame size");
    Require(width == 96 && height == 64, "Decoded MP4 has the wrong dimensions.");

    ComPtr<IMFSample> sample;
    DWORD flags = 0;
    for (int attempts = 0; attempts < 100 && !sample; ++attempts) {
        CheckHResult(reader->ReadSample(videoStream, 0, nullptr,
                                        &flags, nullptr, &sample), L"Reading test MP4 frame");
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
            break;
        }
    }
    Require(sample != nullptr, "MP4 did not contain a decodable frame.");
    ComPtr<IMFMediaBuffer> buffer;
    CheckHResult(sample->ConvertToContiguousBuffer(&buffer), L"Getting decoded frame");
    BYTE* pixels = nullptr;
    DWORD length = 0;
    CheckHResult(buffer->Lock(&pixels, nullptr, &length), L"Locking decoded frame");
    UINT32 stride = width;
    actualType->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride);
    const bool valid = stride >= width && length >= static_cast<uint64_t>(stride) * height;
    const bool upright = valid && pixels[stride * 8 + width / 2] >
        pixels[stride * (height - 8) + width / 2] + 100;
    CheckHResult(buffer->Unlock(), L"Unlocking decoded frame");
    Require(valid, "Decoded MP4 frame has an unsupported layout.");
    Require(upright, "Decoded MP4 frame is vertically inverted.");
}

// A long AVI recording stays in one OpenDML file made of RIFF segments. Walks the file and checks the
// RIFF sizes, one video chunk per frame, a standard index per segment and a super index that lists them.
void CheckOpenDmlAvi(const std::wstring& path, const NDIlib_video_frame_v2_t& frame) {
    constexpr int frames = 120;
    // Small enough that every few frames start a new segment.
    constexpr ULONGLONG segmentBytes = 60 * 1024;
    {
        AviWriter writer(path, frame, false, {}, false, segmentBytes);
        for (int i = 0; i < frames; ++i) writer.Write(frame);
        writer.Finish();
    }
    std::ifstream stream(path, std::ios::binary);
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    const auto u32 = [&](size_t offset) {
        Require(offset + 4 <= bytes.size(), "The AVI file ends inside a header.");
        uint32_t value = 0;
        std::memcpy(&value, &bytes[offset], 4);
        return value;
    };
    const auto tag = [&](size_t offset) {
        Require(offset + 4 <= bytes.size(), "The AVI file ends inside a chunk tag.");
        return std::string(reinterpret_cast<const char*>(&bytes[offset]), 4);
    };
    size_t position = 0;
    int segments = 0;
    int chunks = 0;
    std::vector<size_t> indexPositions;
    while (position < bytes.size()) {
        Require(tag(position) == "RIFF" && tag(position + 8) == (segments == 0 ? "AVI " : "AVIX"),
                "An AVI segment does not start with the expected RIFF header.");
        const size_t riffEnd = position + 8 + u32(position + 4);
        Require(riffEnd <= bytes.size(), "An AVI segment is larger than the file.");
        int segmentChunks = 0;
        bool hasMovi = false;
        size_t index = position + 12;
        while (index < riffEnd) {
            const size_t size = u32(index + 4);
            if (tag(index) == "LIST" && tag(index + 8) == "movi") {
                hasMovi = true;
                const size_t end = index + 8 + size;
                size_t chunk = index + 12;
                while (chunk < end) {
                    const size_t chunkSize = u32(chunk + 4);
                    if (tag(chunk) == "00db") ++segmentChunks;
                    if (tag(chunk) == "ix00") {
                        indexPositions.push_back(chunk);
                        Require(u32(chunk + 12) == static_cast<uint32_t>(segmentChunks),
                                "A standard index does not list every frame of its segment.");
                    }
                    chunk += 8 + chunkSize + (chunkSize & 1);
                }
                Require(chunk == end, "A movi list size does not match its chunks.");
            }
            index += 8 + size + (size & 1);
        }
        Require(index == riffEnd && hasMovi && segmentChunks > 0, "An AVI segment has an invalid layout.");
        chunks += segmentChunks;
        ++segments;
        position = riffEnd;
    }
    Require(segments > 2 && chunks == frames && static_cast<int>(indexPositions.size()) == segments,
            "The OpenDML AVI does not hold every frame in indexed segments.");

    size_t superIndex = 0;
    for (size_t i = 0; i + 4 < std::min<size_t>(bytes.size(), 200000); ++i) {
        if (tag(i) == "indx") { superIndex = i; break; }
    }
    Require(superIndex != 0 && u32(superIndex + 12) == static_cast<uint32_t>(segments),
            "The AVI super index does not list every segment.");
    uint32_t listedFrames = 0;
    for (int i = 0; i < segments; ++i) {
        const size_t entry = superIndex + 8 + 24 + 16 * static_cast<size_t>(i);
        const uint64_t offset = u32(entry) | (static_cast<uint64_t>(u32(entry + 4)) << 32);
        Require(offset == indexPositions[static_cast<size_t>(i)] && tag(static_cast<size_t>(offset)) == "ix00",
                "A super index entry does not point at its standard index.");
        listedFrames += u32(entry + 12);
    }
    Require(listedFrames == frames, "The super index does not add up to the recorded frames.");
    // The header counts every frame, including those in later segments.
    Require(u32(24 + 8 + 16) == frames, "The AVI header does not count every frame.");
}

void CheckMonochromeRecording(const std::wstring& aviPath, const std::wstring& mp4Path) {
    // Strongly colored pixels prove the output uses only the green channel.
    const auto makeFrame = [](int width, int height, std::vector<uint8_t>& pixels, auto green) {
        pixels.assign(static_cast<size_t>(width) * height * 4, 0);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                auto* pixel = pixels.data() + (static_cast<size_t>(y) * width + x) * 4;
                pixel[0] = 10;
                pixel[1] = green(x, y);
                pixel[2] = 250;
                pixel[3] = 255;
            }
        }
        NDIlib_video_frame_v2_t frame{};
        frame.xres = width;
        frame.yres = height;
        frame.FourCC = NDIlib_FourCC_video_type_BGRX;
        frame.frame_rate_N = 30;
        frame.frame_rate_D = 1;
        frame.line_stride_in_bytes = width * 4;
        frame.p_data = pixels.data();
        return frame;
    };

    constexpr int aviWidth = 98;
    constexpr int aviHeight = 64;
    constexpr size_t aviRowBytes = 100;
    const auto aviGreen = [](int x, int y) { return static_cast<uint8_t>(x * 2 + y); };
    std::vector<uint8_t> aviPixels;
    const auto aviFrame = makeFrame(aviWidth, aviHeight, aviPixels, aviGreen);
    RecordingOptions options;
    options.path = aviPath;
    options.format = RecordingFormat::UncompressedAvi;
    options.monochrome = true;
    {
        auto writer = CreateWriter(options, aviFrame);
        writer->Write(aviFrame);
        writer->Finish();
    }
    AVIFileInit();
    PAVIFILE file = nullptr;
    PAVISTREAM stream = nullptr;
    struct CloseAvi {
        PAVIFILE& file;
        PAVISTREAM& stream;
        ~CloseAvi() {
            if (stream) AVIStreamRelease(stream);
            if (file) AVIFileRelease(file);
            AVIFileExit();
        }
    } close{file, stream};
    CheckAviResult(AVIFileOpen(&file, aviPath.c_str(), OF_READ, nullptr), L"Opening monochrome AVI");
    CheckAviResult(AVIFileGetStream(file, &stream, streamtypeVIDEO, 0), L"Reading monochrome AVI");
    struct {
        BITMAPINFOHEADER header;
        RGBQUAD colors[256];
    } format{};
    LONG formatSize = sizeof(format);
    CheckAviResult(AVIStreamReadFormat(stream, 0, &format, &formatSize), L"Reading monochrome format");
    bool grayPalette = formatSize == sizeof(format);
    for (int level = 0; level < 256 && grayPalette; ++level) {
        const auto& color = format.colors[level];
        grayPalette = color.rgbBlue == level && color.rgbGreen == level && color.rgbRed == level;
    }
    Require(format.header.biBitCount == 8 && format.header.biCompression == BI_RGB &&
            format.header.biClrUsed == 256 && grayPalette,
            "Monochrome AVI is not 8-bit grayscale.");
    std::vector<uint8_t> gray(aviRowBytes * aviHeight);
    LONG bytes = 0;
    LONG samples = 0;
    CheckAviResult(AVIStreamRead(stream, 0, 1, gray.data(), static_cast<LONG>(gray.size()),
                                 &bytes, &samples), L"Reading monochrome AVI frame");
    bool greenLevels = samples == 1 && bytes == static_cast<LONG>(gray.size());
    for (int y = 0; y < aviHeight && greenLevels; ++y) {
        for (int x = 0; x < aviWidth && greenLevels; ++x) {
            greenLevels = gray[static_cast<size_t>(y) * aviRowBytes + x] ==
                          aviGreen(x, aviHeight - 1 - y);
        }
    }
    Require(greenLevels, "Monochrome AVI does not contain the source green levels.");

    constexpr int mp4Width = 96;
    constexpr int mp4Height = 64;
    std::vector<uint8_t> mp4Pixels;
    const auto mp4Frame = makeFrame(mp4Width, mp4Height, mp4Pixels,
        [](int, int y) { return static_cast<uint8_t>(y < mp4Height / 2 ? 200 : 40); });
    options.path = mp4Path;
    options.format = RecordingFormat::H264Mp4;
    {
        auto writer = CreateWriter(options, mp4Frame);
        for (int i = 0; i < 5; ++i) writer->Write(mp4Frame);
        writer->Finish();
    }
    ComPtr<IMFAttributes> attributes;
    CheckHResult(MFCreateAttributes(&attributes, 1), L"Creating monochrome reader attributes");
    CheckHResult(attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE),
                 L"Enabling monochrome video processing");
    ComPtr<IMFSourceReader> reader;
    CheckHResult(MFCreateSourceReaderFromURL(mp4Path.c_str(), attributes.Get(), &reader),
                 L"Opening monochrome MP4");
    ComPtr<IMFMediaType> type;
    CheckHResult(MFCreateMediaType(&type), L"Creating monochrome decoder type");
    CheckHResult(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video), L"Setting monochrome decoder type");
    CheckHResult(type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12), L"Selecting monochrome NV12");
    const DWORD videoStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    CheckHResult(reader->SetCurrentMediaType(videoStream, nullptr, type.Get()),
                 L"Configuring monochrome decoder");
    ComPtr<IMFMediaType> actualType;
    CheckHResult(reader->GetCurrentMediaType(videoStream, &actualType), L"Reading monochrome format");
    UINT32 width = 0, height = 0;
    CheckHResult(MFGetAttributeSize(actualType.Get(), MF_MT_FRAME_SIZE, &width, &height),
                 L"Reading monochrome size");
    ComPtr<IMFSample> sample;
    for (int attempts = 0; attempts < 100 && !sample; ++attempts) {
        DWORD flags = 0;
        CheckHResult(reader->ReadSample(videoStream, 0, nullptr, &flags, nullptr, &sample),
                     L"Reading monochrome MP4 frame");
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
    }
    Require(sample != nullptr && width == mp4Width && height == mp4Height,
            "Monochrome MP4 did not contain a decodable frame.");
    ComPtr<IMFMediaBuffer> buffer;
    CheckHResult(sample->ConvertToContiguousBuffer(&buffer), L"Getting monochrome frame");
    BYTE* pixels = nullptr;
    DWORD length = 0;
    CheckHResult(buffer->Lock(&pixels, nullptr, &length), L"Locking monochrome frame");
    UINT32 stride = width;
    actualType->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride);
    const bool valid = stride >= width && length >= static_cast<uint64_t>(stride) * height * 3 / 2;
    int topLuma = 0, bottomLuma = 0, maxChromaOffset = 255;
    if (valid) {
        topLuma = pixels[stride * 8 + width / 2];
        bottomLuma = pixels[stride * (height - 8) + width / 2];
        maxChromaOffset = 0;
        const BYTE* chroma = pixels + static_cast<size_t>(stride) * height;
        for (UINT32 y = 2; y + 2 < height / 2; ++y) {
            for (UINT32 x = 4; x + 4 < width; ++x) {
                maxChromaOffset = std::max(maxChromaOffset,
                    std::abs(static_cast<int>(chroma[y * stride + x]) - 128));
            }
        }
    }
    CheckHResult(buffer->Unlock(), L"Unlocking monochrome frame");
    Require(valid, "Decoded monochrome MP4 frame has an unsupported layout.");
    // Limited-range BT.601/709 luma for gray levels 200 and 40 is about 188 and 50.
    Require(std::abs(topLuma - 188) <= 10 && std::abs(bottomLuma - 50) <= 10,
            "Monochrome MP4 brightness does not follow the source green channel.");
    Require(maxChromaOffset <= 6, "Monochrome MP4 still contains color.");
}

void CheckWindowTitle() {
    const std::wstring title = kWindowTitle;
    const std::wstring build = APP_BUILD_NUMBER;
    Require(title.rfind(APP_NAME_W L" v" APP_VERSION, 0) == 0 &&
            title.find(L"(Build " + build + L")") != std::wstring::npos &&
            !build.empty() && build != L"0" &&
            build.find_first_not_of(L"0123456789") == std::wstring::npos,
            "The application title does not contain its name, version, and build number.");
}

void CheckNdiPreviewAndRecording(const NDIlib_video_frame_v2_t& frame,
                                 const std::wstring& outputPath) {
    Require(NDIlib_initialize(), "Could not initialize NDI for preview test.");
    NDIlib_send_create_t settings("NDI Recorder Preview Test", nullptr, false, false);
    NDIlib_send_instance_t sender = NDIlib_send_create(&settings);
    if (!sender) {
        NDIlib_destroy();
        throw std::runtime_error("Could not create the NDI test source.");
    }
    const NDIlib_source_t* info = NDIlib_send_get_source_name(sender);
    if (!info || !info->p_ndi_name) {
        NDIlib_send_destroy(sender);
        NDIlib_destroy();
        throw std::runtime_error("NDI test source has no name.");
    }
    NdiSource source;
    source.ndiName = info->p_ndi_name;
    source.address = info->p_url_address ? info->p_url_address : "";
    g_stopPreview.store(false);
    g_stopRequested.store(false);
    g_recordStart.store(0);
    g_recordEnd.store(0);
    try {
        g_previewWorker = std::thread(Preview, source, &g_recordPreview);
        g_worker = std::thread(Record, RecordingOptions{source, outputPath, RecordingFormat::H264Mp4});
    } catch (...) {
        StopPreview();
        NDIlib_send_destroy(sender);
        NDIlib_destroy();
        throw;
    }
    std::shared_ptr<const PreviewFrame> preview;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < deadline) {
        NDIlib_send_send_video_v2(sender, &frame);
        {
            std::lock_guard<std::mutex> lock(g_previewMutex);
            preview = g_previewFrame;
        }
        const ULONGLONG start = g_recordStart.load();
        if (preview && start && GetTickCount64() - start >= 1200) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(33));
    }
    g_stopRequested.store(true);
    g_worker.join();
    StopPreview();
    NDIlib_send_destroy(sender);
    NDIlib_destroy();
    Require(preview != nullptr, "Preview did not receive video from the local NDI source.");
    Require(g_recordStart.load() != 0 && g_recordEnd.load() >= g_recordStart.load() + 1000,
            "The live NDI recording timer did not start or stop correctly.");
    const size_t top = static_cast<size_t>(preview->width) * 4 * (preview->height / 4);
    const size_t bottom = static_cast<size_t>(preview->width) * 4 * (preview->height * 3 / 4);
    Require(preview->pixels[top] > preview->pixels[bottom] + 100,
            "Live NDI preview is vertically inverted.");
}

void CheckDroppedFrameReport(TempDirectory& temp) {
    g_droppedFrames.store(0);
    Require(!UpdateDroppedFrames(0), "A zero NDI drop total was counted.");
    Require(UpdateDroppedFrames(3) && g_droppedFrames.load() == 3,
            "The first NDI drop total was not counted.");
    Require(!UpdateDroppedFrames(3) && UpdateDroppedFrames(5) && g_droppedFrames.load() == 5,
            "The NDI drop total was added up instead of replaced.");
    g_droppedFrames.store(0);
    Require(DroppedFramesStatusText(5) == L"Recording video... 5 frame(s) dropped by NDI.",
            "Dropped frame status text changed.");

    Require(DropReportPath(L"C:\\rec\\video.mp4") == L"C:\\rec\\video.txt" &&
            DropReportPath(L"C:\\rec.v1\\video") == L"C:\\rec.v1\\video.txt",
            "The drop report is not named after the video.");
    const std::wstring report = temp.File(L"drops.txt");
    Require(WriteDropReport(report, DropReportText(L"C:\\rec\\video.mp4", L"CAMERA (Source 1)", 5, 65000, {})),
            "The drop report could not be written.");
    std::ifstream file(report, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    Require(text.find("video.mp4") != std::string::npos &&
            text.find("CAMERA (Source 1)") != std::string::npos &&
            text.find("00:01:05") != std::string::npos &&
            text.find("dropped by the NDI receiver: 5") != std::string::npos,
            "The drop report is missing the file, source, time or count.");
}

void CheckQueueOverflowDrain(const std::wstring& outputPath) {
    CameraQueue queue;
    queue.recording = true;
    constexpr int width = 32;
    constexpr int height = 16;
    auto first = std::make_shared<CameraFrame>();
    first->width = width;
    first->height = height;
    first->rateN = 60;
    first->rateD = 1;
    first->pixels.assign(width * height * 4, 10);
    auto second = std::make_shared<CameraFrame>(*first);
    second->pixels.assign(width * height * 4, 20);
    queue.maxBytes = first->pixels.size() * 2;
    Require(QueueFrame(queue, first) && QueueFrame(queue, second),
            "Recording queue rejected frames within its limit.");
    Require(!QueueFrame(queue, first) && !queue.recording && !queue.error.empty(),
            "Recording queue did not report overflow.");

    g_closing.store(true);
    g_recordStart.store(0);
    g_recordEnd.store(0);
    bool reported = false;
    try {
        WriteQueuedFrames(queue, RecordingOptions{NdiSource{}, outputPath,
                                                    RecordingFormat::UncompressedAvi});
    } catch (const std::runtime_error& error) {
        reported = std::string(error.what()).find("buffer is full") != std::string::npos;
    }
    g_closing.store(false);
    Require(reported, "Queue overflow was not reported after draining.");

    AVIFileInit();
    PAVIFILE file = nullptr;
    PAVISTREAM stream = nullptr;
    try {
        CheckAviResult(AVIFileOpen(&file, outputPath.c_str(), OF_READ, nullptr), L"Opening overflow AVI");
        CheckAviResult(AVIFileGetStream(file, &stream, streamtypeVIDEO, 0), L"Reading overflow AVI");
        Require(AVIStreamLength(stream) == 2, "Overflow discarded accepted frames.");
        std::vector<uint8_t> pixels(width * height * 4);
        for (LONG index = 0; index < 2; ++index) {
            LONG bytes = 0, samples = 0;
            CheckAviResult(AVIStreamRead(stream, index, 1, pixels.data(),
                static_cast<LONG>(pixels.size()), &bytes, &samples), L"Reading overflow frame");
            Require(samples == 1 && bytes == static_cast<LONG>(pixels.size()) &&
                    pixels[0] == (index == 0 ? 10 : 20),
                    "Accepted frames were not saved in order.");
        }
    } catch (...) {
        if (stream) AVIStreamRelease(stream);
        if (file) AVIFileRelease(file);
        AVIFileExit();
        throw;
    }
    AVIStreamRelease(stream);
    AVIFileRelease(file);
    AVIFileExit();
}

void CheckLagarith(const std::wstring& outputPath, HIC codec) {
    Require(ICQueryConfigure(codec) != FALSE, "Lagarith codec settings dialog is unavailable.");
    const LRESULT stateSize = ICGetStateSize(codec);
    Require(stateSize > 0 && stateSize <= 1024 * 1024, "Lagarith state size is invalid.");
    std::vector<uint8_t> state(static_cast<size_t>(stateSize));
    Require(ICGetState(codec, state.data(), static_cast<DWORD>(state.size())) >= 0,
            "Could not retrieve Lagarith state.");
    const LRESULT stateResult = ICSetState(codec, state.data(), static_cast<DWORD>(state.size()));
    std::vector<uint8_t> restored(state.size());
    if (stateResult < 0 ||
        ICGetState(codec, restored.data(), static_cast<DWORD>(restored.size())) < 0 ||
        restored != state) {
        throw std::runtime_error("Lagarith state restore returned " + std::to_string(stateResult));
    }
    constexpr int width = 640;
    constexpr int height = 480;
    std::vector<uint8_t> pixels(width * height * 4);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const size_t offset = static_cast<size_t>(y * width + x) * 4;
            pixels[offset] = static_cast<uint8_t>(x * 200 / width);
            pixels[offset + 1] = static_cast<uint8_t>(y * 200 / height);
            pixels[offset + 2] = static_cast<uint8_t>((x + y) * 200 / (width + height));
            pixels[offset + 3] = 255;
        }
    }
    NDIlib_video_frame_v2_t frame{};
    frame.xres = width;
    frame.yres = height;
    frame.frame_rate_N = 60;
    frame.frame_rate_D = 1;
    frame.FourCC = NDIlib_FourCC_video_type_BGRX;
    frame.line_stride_in_bytes = width * 4;
    frame.p_data = pixels.data();
    RecordingOptions options;
    options.path = outputPath;
    options.format = RecordingFormat::LagarithAvi;
    options.codecState = state;
    {
        auto writer = CreateWriter(options, frame);
        writer->Write(frame);
        writer->Write(frame);
        writer->Finish();
    }

    AVIFileInit();
    PAVIFILE file = nullptr;
    PAVISTREAM stream = nullptr;
    HIC decoder = nullptr;
    bool decompressStarted = false;
    try {
        CheckAviResult(AVIFileOpen(&file, outputPath.c_str(), OF_READ, nullptr), L"Opening Lagarith AVI");
        CheckAviResult(AVIFileGetStream(file, &stream, streamtypeVIDEO, 0), L"Reading Lagarith AVI");
        AVISTREAMINFO info{};
        CheckAviResult(AVIStreamInfo(stream, &info, sizeof(info)), L"Reading Lagarith stream info");
        if (info.fccHandler != kLagarithFourCC || AVIStreamLength(stream) != 2) {
            throw std::runtime_error("Unexpected AVI handler " + std::to_string(info.fccHandler) +
                                     " or frame count " + std::to_string(AVIStreamLength(stream)));
        }
        LONG formatSize = 0;
        CheckAviResult(AVIStreamReadFormat(stream, 0, nullptr, &formatSize), L"Reading compressed format size");
        Require(formatSize >= sizeof(BITMAPINFOHEADER), "Lagarith AVI format is incomplete.");
        std::vector<uint8_t> format(static_cast<size_t>(formatSize));
        CheckAviResult(AVIStreamReadFormat(stream, 0, format.data(), &formatSize), L"Reading compressed format");
        auto* compressed = reinterpret_cast<BITMAPINFOHEADER*>(format.data());
        Require(compressed->biCompression == kLagarithFourCC, "AVI format is not Lagarith.");
        BITMAPINFOHEADER desired{};
        desired.biSize = sizeof(desired);
        desired.biWidth = width;
        desired.biHeight = height;
        desired.biPlanes = 1;
        desired.biBitCount = 32;
        desired.biCompression = BI_RGB;
        desired.biSizeImage = width * height * 4;
        decoder = ICOpen(ICTYPE_VIDEO, kLagarithFourCC, ICMODE_DECOMPRESS);
        Require(decoder != nullptr, "Could not open Lagarith decoder.");
        Require(ICDecompressBegin(decoder, compressed, &desired) == ICERR_OK,
                "Could not start Lagarith decoder.");
        decompressStarted = true;
        std::vector<uint8_t> decoded(static_cast<size_t>(desired.biSizeImage));
        const size_t stride = static_cast<size_t>(width) * 4;
        for (LONG index = 0; index < 2; ++index) {
            LONG compressedBytes = 0, compressedSamples = 0;
            CheckAviResult(AVIStreamRead(stream, index, 1, nullptr, 0, &compressedBytes, &compressedSamples),
                           L"Reading compressed frame size");
            Require(compressedBytes > 0 && compressedSamples == 1, "Lagarith frame is empty.");
            std::vector<uint8_t> encoded(static_cast<size_t>(compressedBytes));
            CheckAviResult(AVIStreamRead(stream, index, 1, encoded.data(), compressedBytes,
                                         &compressedBytes, &compressedSamples), L"Reading Lagarith frame");
            Require(ICDecompress(decoder, 0, compressed, encoded.data(), &desired, decoded.data()) == ICERR_OK,
                    "Could not decode Lagarith frame.");
            for (int y = 0; y < height; ++y) {
                const int row = height - 1 - y;
                for (int x = 0; x < width; ++x) {
                    const auto* actual = decoded.data() + static_cast<size_t>(row) * stride + x * 4;
                    const auto* expected = pixels.data() + static_cast<size_t>(y * width + x) * 4;
                    for (int channel = 0; channel < 3; ++channel) {
                        Require(std::abs(static_cast<int>(actual[channel]) - expected[channel]) <= 4,
                                "Lagarith frame colors or orientation are incorrect.");
                    }
                }
            }
        }
    } catch (...) {
        if (decompressStarted) ICDecompressEnd(decoder);
        if (decoder) ICClose(decoder);
        if (stream) AVIStreamRelease(stream);
        if (file) AVIFileRelease(file);
        AVIFileExit();
        throw;
    }
    ICDecompressEnd(decoder);
    ICClose(decoder);
    AVIStreamRelease(stream);
    AVIFileRelease(file);
    AVIFileExit();
}

void CheckMp4Bitrate(const std::wstring& lowPath, const std::wstring& highPath,
                     const std::wstring& variablePath) {
    constexpr int width = 320;
    constexpr int height = 180;
    std::vector<uint8_t> pixels(width * height * 4);
    NDIlib_video_frame_v2_t frame{};
    frame.xres = width;
    frame.yres = height;
    frame.frame_rate_N = 30;
    frame.frame_rate_D = 1;
    frame.FourCC = NDIlib_FourCC_video_type_BGRX;
    frame.line_stride_in_bytes = width * 4;
    frame.p_data = pixels.data();
    const auto writeRecording = [&](const std::wstring& path, UINT32 bitrate, bool variable) {
        RecordingOptions options;
        options.path = path;
        options.bitrate = bitrate;
        options.variableBitrate = variable;
        auto writer = CreateWriter(options, frame);
        uint32_t random = 1234567;
        for (int i = 0; i < 90; ++i) {
            for (auto& pixel : pixels) {
                random ^= random << 13;
                random ^= random >> 17;
                random ^= random << 5;
                pixel = static_cast<uint8_t>(random);
            }
            writer->Write(frame);
        }
        writer->Finish();
        WIN32_FILE_ATTRIBUTE_DATA attributes{};
        Require(GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attributes) != FALSE,
                "Could not inspect bitrate test recording.");
        return (static_cast<uint64_t>(attributes.nFileSizeHigh) << 32) | attributes.nFileSizeLow;
    };
    const uint64_t low = writeRecording(lowPath, 2'000'000, false);
    const uint64_t high = writeRecording(highPath, 8'000'000, false);
    Require(high > low * 3 / 2, "MP4 encoder did not respond to the configured bitrate.");
    const uint64_t variable = writeRecording(variablePath, 8'000'000, true);
    Require(variable > low * 3 / 2, "MP4 encoder did not respond to the variable bitrate setting.");
}

void CheckUserGuide(const std::wstring& guide) {
    std::ifstream stream(guide, std::ios::binary);
    Require(stream.good(), "The user guide was not copied next to the application.");
    const std::string html((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    const std::wstring folder = guide.substr(0, guide.find_last_of(L"\\/") + 1);
    Require(html.find("<title>" APP_NAME_A " User Guide</title>") != std::string::npos,
            "The user guide is not titled for this edition.");
    Require(html.find("<!--") == std::string::npos, "The user guide still contains edition markers.");
    for (const char* other : {"Multi-Recorder", "Epiphan", "Datapath", "USB settings"}) {
        Require(html.find(other) == std::string::npos,
                (std::string("The user guide mentions another edition: ") + other).c_str());
    }

    int images = 0;
    for (size_t at = html.find("src=\""); at != std::string::npos; at = html.find("src=\"", at + 5)) {
        const size_t start = at + 5;
        const std::string source = html.substr(start, html.find('"', start) - start);
        std::wstring path = folder;
        for (const char character : source) path.push_back(character == '/' ? L'\\' : static_cast<wchar_t>(character));
        Require(GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES,
                ("The user guide references a missing image: " + source).c_str());
        ++images;
    }
    Require(images >= 5, "The user guide should include screenshots.");

    for (size_t at = html.find("href=\"#"); at != std::string::npos; at = html.find("href=\"#", at + 7)) {
        const size_t start = at + 7;
        const std::string anchor = html.substr(start, html.find('"', start) - start);
        Require(html.find("id=\"" + anchor + "\"") != std::string::npos,
                ("The user guide links to a missing section: " + anchor).c_str());
    }
}

// A minimal Magewell-style HTTP endpoint on the loopback adapter.
class FakeGrabber {
public:
    FakeGrabber() {
        WSADATA data{};
        Require(WSAStartup(MAKEWORD(2, 2), &data) == 0, "Could not start Winsock for the fake grabber.");
        listener_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        Require(listener_ != INVALID_SOCKET, "Could not create the fake grabber socket.");
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        Require(bind(listener_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 &&
                listen(listener_, 8) == 0, "Could not listen with the fake grabber.");
        int length = sizeof(address);
        getsockname(listener_, reinterpret_cast<sockaddr*>(&address), &length);
        port = ntohs(address.sin_port);
        worker_ = std::thread([this] { Serve(); });
    }

    ~FakeGrabber() {
        stop_.store(true);
        worker_.join();
        closesocket(listener_);
        WSACleanup();
    }

    unsigned short port = 0;
    std::atomic<int> brightness{0};
    std::atomic<int> contrast{100};

private:
    static std::string Param(const std::string& query, const std::string& name) {
        const size_t at = query.find("&" + name + "=");
        if (at == std::string::npos) return {};
        const size_t start = at + name.size() + 2;
        return query.substr(start, query.find('&', start) - start);
    }

    std::string Respond(const std::string& request) {
        const size_t start = request.find("/mwapi?method=");
        if (start == std::string::npos) return R"({"status":1})";
        const std::string query = request.substr(start + 14, request.find(' ', start) - start - 14);
        const bool signedIn = request.find("Cookie: sid=TESTSID") != std::string::npos;
        if (query.rfind("login", 0) == 0) {
            return Param(query, "id") == "Admin" && Param(query, "pass") == "e3afed0047b08059d0fada10f400c1e5"
                ? R"({"status":0,"sid":"TESTSID"})" : R"({"status":36})";
        }
        if (!signedIn) return R"({"status":2})";
        if (query.rfind("get-video-config", 0) == 0) {
            return R"({"status":0,"extra":{"a":[1,"}"]},"brightness":)" + std::to_string(brightness.load()) +
                   R"(,"contrast":)" + std::to_string(contrast.load()) + "}";
        }
        if (query.rfind("set-video-config", 0) == 0) {
            brightness = std::stoi(Param(query, "brightness"));
            contrast = std::stoi(Param(query, "contrast"));
            return R"({"status":0})";
        }
        return R"({"status":1})";
    }

    void Serve() {
        while (!stop_.load()) {
            fd_set readable;
            FD_ZERO(&readable);
            FD_SET(listener_, &readable);
            timeval wait{0, 50'000};
            if (select(0, &readable, nullptr, nullptr, &wait) <= 0) continue;
            SOCKET client = accept(listener_, nullptr, nullptr);
            if (client == INVALID_SOCKET) continue;
            char buffer[4096]{};
            const int received = recv(client, buffer, sizeof(buffer) - 1, 0);
            if (received > 0) {
                const std::string body = Respond(std::string(buffer, static_cast<size_t>(received)));
                const std::string reply = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                    std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
                send(client, reply.data(), static_cast<int>(reply.size()), 0);
            }
            closesocket(client);
        }
    }

    SOCKET listener_ = INVALID_SOCKET;
    std::atomic<bool> stop_{false};
    std::thread worker_;
};

template <class Function>
bool Throws(Function function) {
    try {
        function();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

void CheckGrabberAndCalibration() {
    Require(grabber::Md5Hex("Admin") == "e3afed0047b08059d0fada10f400c1e5", "The grabber password hash is wrong.");
    Require(grabber::ParseEndpoint(L" 172.22.2.2 ").host == L"172.22.2.2" &&
            grabber::ParseEndpoint(L"172.22.2.2").port == 80 && grabber::ParseEndpoint(L"host-1:8080").port == 8080,
            "Grabber addresses were not parsed.");
    for (const wchar_t* bad : {L"", L"a b", L"1.2.3.4:0", L"1.2.3.4:70000", L"1.2.3.4:80:81", L"http://1.2.3.4", L"1.2.3.4/x"}) {
        Require(Throws([&] { grabber::ParseEndpoint(bad); }), "An invalid grabber address was accepted.");
    }
    Require(grabber::UserQueryValue(L"Admin") == "Admin" && Throws([] { grabber::UserQueryValue(L""); }) &&
            Throws([] { grabber::UserQueryValue(L"a&b"); }), "The grabber user name was not validated.");
    const auto json = grabber::ParseJsonObject(R"({ "status": 0, "sid": "ab1", "nested": {"x": ["}", 1]}, "brightness": -5 })");
    Require(json.at("status") == "0" && json.at("sid") == "ab1" && json.at("brightness") == "-5" && !json.count("x"),
            "The grabber JSON was not parsed.");
    Require(Throws([] { grabber::ParseJsonObject("{\"a\":"); }) && Throws([] { grabber::ParseJsonObject("[]"); }),
            "Malformed grabber JSON was accepted.");

    // UYVY: U Y0 V Y1 per two pixels; only Y is kept.
    std::vector<uint8_t> uyvy(4 * 2 * 2);
    for (size_t i = 0; i < uyvy.size(); i += 2) uyvy[i] = 128, uyvy[i + 1] = static_cast<uint8_t>(i);
    const auto gray = grabber::ExtractUyvy(uyvy.data(), uyvy.size(), 4, 2, 8);
    Require(gray->At(0, 0) == 0 && gray->At(3, 0) == 6 && gray->At(1, 1) == 10 && gray->stride == 4 &&
            gray->histogram[0] == 1 && gray->histogram[14] == 1,
            "UYVY luma extraction is wrong.");
    Require(Throws([&] { grabber::ExtractUyvy(uyvy.data(), uyvy.size(), 3, 2, 8); }) &&
            Throws([&] { grabber::ExtractUyvy(uyvy.data(), uyvy.size() - 1, 4, 2, 8); }),
            "Invalid UYVY frames were accepted.");
    Require(grabber::CorrectValue(128) == 128 && grabber::CorrectValue(129) == 130 &&
            grabber::CorrectValue(254) == 255 && grabber::CorrectValue(255) == 255 && grabber::CorrectValue(0) == 0,
            "The +1 display correction is wrong.");
    const auto bmp = grabber::EncodeBmp8(*gray);
    Require(bmp.size() == 14 + 40 + 1024 + 8 && bmp[0] == 'B' && bmp[1] == 'M' && bmp[1078] == 8 && bmp.back() == 6,
            "The 8-bit BMP encoding is wrong.");

    // Dark left half, bright right half, each flat.
    constexpr int width = 64, height = 48;
    std::vector<uint8_t> picture(static_cast<size_t>(width) * height * 2);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            picture[(static_cast<size_t>(y) * width + x) * 2] = 128;
            picture[(static_cast<size_t>(y) * width + x) * 2 + 1] = x < width / 2 ? 12 : 235;
        }
    }
    const auto scene = grabber::ExtractUyvy(picture.data(), picture.size(), width, height, width * 2);
    const auto points = grabber::FindAutoPoints(*scene);
    Require(points && points->first.x < width / 2 - 2 && points->second.x > width / 2 + 2,
            "Auto calibration did not find the dark and bright areas.");

    // The search assumes a monotonic grabber: output = (raw - 128) * contrast + 128 + brightness.
    const auto reading = [](int raw, int brightness, int contrast) {
        return std::clamp(static_cast<int>(std::lround((raw - 128) * contrast / 100.0 + 128 + brightness)), 0, 255);
    };
    grabber::CalibrationState state{0, 100};
    grabber::VideoSettings device{0, 100};
    int applies = 0;
    const auto outcome = grabber::RunCalibration(state,
        [&](int b, int c) { device = {b, c}; ++applies; },
        [&] { return grabber::Measurement{reading(20, device.brightness, device.contrast),
                                          reading(230, device.brightness, device.contrast)}; },
        [](int, bool) {});
    Require(outcome.finished && outcome.last.black == 0 && outcome.last.white == 255 &&
            state.brightness == device.brightness && state.contrast == device.contrast && applies > 2,
            "Calibration did not reach black 0 and white 255.");
    grabber::CalibrationState unreachable{0, 100};
    Require(Throws([&] {
                grabber::RunCalibration(unreachable, [](int, int) {},
                    [&] { return grabber::Measurement{reading(200, unreachable.brightness, unreachable.contrast), 255}; },
                    [](int, bool) {});
            }), "An unreachable black point was not reported.");
    int calls = 0;
    bool cancelled = false;
    try {
        grabber::CalibrationState stopping{0, 100};
        grabber::RunCalibration(stopping, [&](int, int) { if (++calls == 3) throw grabber::Cancelled(); },
                                [] { return grabber::Measurement{0, 0}; }, [](int, bool) {});
    } catch (const grabber::Cancelled&) {
        cancelled = true;
    }
    Require(cancelled && calls == 3, "Cancelling a calibration did not stop it.");

    FakeGrabber fake;
    const std::wstring address = L"127.0.0.1:" + std::to_wstring(fake.port);
    grabber::MagewellClient client;
    bool rejected = false;
    try {
        client.Connect(address, L"wrong");
    } catch (const grabber::DeviceError& error) {
        rejected = std::string(error.what()).find("Authentication failed") != std::string::npos;
    }
    Require(rejected, "A wrong grabber password was not rejected.");
    Require(Throws([&] { client.Read(); }), "The grabber client worked without a session.");
    fake.brightness = 7;
    fake.contrast = 120;
    const auto connected = client.Connect(address, L"Admin");
    Require(connected == grabber::VideoSettings{7, 120}, "Connecting did not read the grabber settings.");
    Require(client.Apply(-13, 109) == grabber::VideoSettings{-13, 109} && fake.brightness == -13 &&
            fake.contrast == 109, "Applying settings did not reach the grabber.");
    Require(Throws([&] { client.Apply(101, 100); }) && Throws([&] { client.Apply(0, 49); }),
            "Out-of-range grabber settings were accepted.");
    Require(client.Read() == grabber::VideoSettings{-13, 109}, "Reading the grabber settings failed.");
    client.Disconnect();
    Require(Throws([&] { client.Read(); }), "A disconnected grabber client still worked.");
}

bool Shown(HWND control) {
    return (GetWindowLongPtrW(control, GWL_STYLE) & WS_VISIBLE) != 0;
}

void CheckRecordingFileSize(const TempDirectory& temp) {
    g_recordingPath = temp.File(L"size-test.avi");
    g_recording = true;
    g_recordStart.store(0);
    Require(!RecordingFileSize(), "The file size should be unavailable before recording starts.");
    g_recordStart.store(GetTickCount64());
    Require(!RecordingFileSize(), "A missing recording file should have no size.");
    {
        std::ofstream file(g_recordingPath, std::ios::binary);
        Require(static_cast<bool>(file), "Could not create the file size test recording.");
        file.write("12345", 5);
        file.flush();
        Require(static_cast<bool>(file), "Could not write the file size test recording.");
        Require(RecordingFileSize() == 5, "The active recording file size was not read correctly.");
        file.write("6789", 4);
        file.flush();
        Require(static_cast<bool>(file) && RecordingFileSize() == 9,
                "The active recording file size did not reflect growth.");
    }
    g_recordStart.store(GetTickCount64() - 15000);
    g_stopRequested.store(false);
    Require(RecordingBytesPerSecond(RecordingFileSize()).has_value() &&
            !RecordingBytesPerSecond(std::nullopt),
            "The recording write rate should require an available file size.");
    g_stopRequested.store(true);
    Require(!RecordingBytesPerSecond(RecordingFileSize()),
            "The recording write-rate estimate should stop during finalization.");
    g_stopRequested.store(false);
    Require(FormatRecordingSize(std::nullopt) == L"N/A" && FormatRecordingSize(5) == L"5 B" &&
            FormatRecordingSize(1536) == L"1.5 KB" &&
            FormatRecordingSize(5 * kGigabyte) == L"5.0 GB",
            "The recording file size was not formatted correctly.");
    g_recording = false;
    Require(!RecordingFileSize(), "The file size should not be read while idle.");
    g_recordStart.store(0);
    g_recordingPath.clear();
}

void Click(HWND window, int id) {
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), reinterpret_cast<LPARAM>(GetDlgItem(window, id)));
}

int Width(HWND control) {
    RECT rect{};
    GetWindowRect(control, &rect);
    return rect.right - rect.left;
}

void CheckUserInterface() {
    Require(NDIlib_initialize(), "Could not initialize NDI for the user interface check.");
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    Require(RegisterWindowClasses(GetModuleHandleW(nullptr)), "Could not register the application windows.");
    const HWND window = CreateWindowExW(0, kWindowClass, kWindowTitle, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                        0, 0, 1180, 820, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    Require(window != nullptr, "Could not create the application window.");

    Require(g_page == Page::Record && Shown(g_previewControl) && Shown(g_recordControl) &&
            Shown(GetDlgItem(window, kOpenFolderControl)) &&
            !Shown(g_privacyMaskControl) && !Shown(g_pathControl),
            "The Record page should show the preview, record button and Recording folder button, without mask tools.");
    Click(window, kRailControl + static_cast<int>(Page::Settings));
    Require(g_page == Page::Settings && Shown(g_pathControl) && Shown(g_discoveryIpControl) &&
            Shown(g_sourceListControl) && Shown(g_codecSettingsControl) &&
            Shown(g_previewControl) && Shown(g_privacyMaskControl) &&
            !Shown(GetDlgItem(window, kOpenFolderControl)) && !Shown(g_recordControl) &&
            !Shown(GetDlgItem(window, kSegmentControl + kSegmentBitrate * 10)),
            "The Settings page should show all source and output settings and the preview.");
    Require(!Shown(g_grabberUserControl) && !Shown(g_grabberPasswordControl) &&
            !Shown(GetDlgItem(window, kGrabberConnectControl)) && !Shown(g_calPreviewControl),
            "The Settings page should not show the grabber login.");
    Require(!g_developerMode && Shown(GetDlgItem(window, kDeveloperModeControl)) &&
            !IsWindowEnabled(GetDlgItem(window, kSegmentControl + kSegmentColor * 10)) &&
            !Shown(GetDlgItem(window, kSegmentControl + kSegmentFormat * 10 + kOtherSegment)),
            "User mode should lock recording choices and hide the other formats button.");
    Click(window, kSegmentControl + kSegmentColor * 10);
    Require(SendMessageW(g_colorControl, CB_GETCURSEL, 0, 0) == kDefaultColor,
            "User mode must reject changes to the recording color.");
    const auto shiftDoubleClick = [&](bool shift) {
        BYTE keys[256]{};
        GetKeyboardState(keys);
        keys[VK_SHIFT] = shift ? 0x80 : 0;
        SetKeyboardState(keys);
        SendMessageW(window, WM_COMMAND, MAKEWPARAM(kDeveloperModeControl, BN_DOUBLECLICKED),
                     reinterpret_cast<LPARAM>(GetDlgItem(window, kDeveloperModeControl)));
        keys[VK_SHIFT] = 0;
        SetKeyboardState(keys);
    };
    Click(window, kDeveloperModeControl);
    shiftDoubleClick(false);
    Require(!g_developerMode, "Developer mode must need Shift + double-click.");
    shiftDoubleClick(true);
    Require(g_developerMode && IsWindowEnabled(GetDlgItem(window, kSegmentControl + kSegmentColor * 10)),
            "Developer mode did not enable recording choices.");

    g_connectAttempted = true;  // keeps the check off the network
    Click(window, kRailControl + static_cast<int>(Page::Calibrate));
    Require(g_page == Page::Calibrate && Shown(g_calPreviewControl) && Shown(g_calBrightnessSlider) &&
            Shown(g_calContrastEdit) && Shown(GetDlgItem(window, kCalManualControl)) && !Shown(g_previewControl) &&
            !Shown(g_recordControl),
            "The Calibrate page should show the calibration video and controls.");
    Require(Shown(g_grabberUserControl) && Shown(g_grabberPasswordControl) &&
            ControlText(g_grabberUserControl) == L"Admin" &&
            Shown(GetDlgItem(window, kGrabberConnectControl)) && Shown(GetDlgItem(window, kDevicePageControl)),
            "The Calibrate page should show the grabber login and the NDI web setting button.");
    Require(!IsWindowEnabled(GetDlgItem(window, kCalManualControl)) && !IsWindowEnabled(g_calBrightnessSlider),
            "The calibration controls should be locked until the grabber is connected.");
    Click(window, kCalBrightnessPlus);
    Require(g_calBrightness == 1 && ControlText(g_calBrightnessEdit) == L"1" && SliderValue(g_calBrightnessSlider) == 1,
            "The brightness + button did not update the value, box and slider.");
    SetWindowTextW(g_calContrastEdit, L"300");
    Require(g_calContrast == grabber::kMaxContrast && SliderValue(g_calContrastSlider) == grabber::kMaxContrast,
            "A contrast typed above the range was not limited.");
    SliderSet(g_calContrastSlider, 120, true);
    Require(g_calContrast == 120 && ControlText(g_calContrastEdit) == L"120",
            "Moving the contrast slider did not update the value and box.");
    Click(window, kCalResetControl);
    Require(g_calBrightness == 0 && g_calContrast == 100 && ControlText(g_calContrastEdit) == L"100",
            "Reset to defaults did not restore brightness 0 and contrast 100.");
    Click(window, kCalPickBlackControl);
    Require(g_pickMode == PickMode::Black, "Pick black point did not start picking.");
    Click(window, kRailControl + static_cast<int>(Page::Settings));
    Require(g_page == Page::Settings && g_pickMode == PickMode::None && !g_calSession.worker.joinable(),
            "Leaving the Calibrate page did not stop picking and the calibration video.");

    g_networkUp = false;
    Require(CurrentBadge().text == L"NO NETWORK CONNECTION" && AccentColor() == kOrangeColor,
            "A lost network connection was not shown in the header.");
    g_networkUp = true;
    g_connectionLost = true;
    Require(CurrentBadge().text == L"NO NETWORK CONNECTION", "A lost NDI source was not shown in the header.");
    g_connectionLost = false;
    Require(CurrentBadge().text == L"NO SOURCE", "The header did not recover after the connection returned.");

    Require(ControlText(GetDlgItem(window, kSegmentControl + kSegmentFormat * 10 + kFormatLagarith)) ==
                L"AVI (compressed Lagarith)" &&
            ControlText(GetDlgItem(window, kSegmentControl + kSegmentFormat * 10 + kFormatAvi)) ==
                L"AVI (uncompressed)",
            "The AVI format options should identify their compression.");
    Click(window, kSegmentControl + kSegmentFormat * 10 + 0);
    Require(SendMessageW(g_formatControl, CB_GETCURSEL, 0, 0) == 0 &&
            ControlText(g_pathControl).find(L".mp4") != std::wstring::npos &&
            Shown(GetDlgItem(window, kSegmentControl + kSegmentBitrate * 10)) && !Shown(g_codecSettingsControl),
            "Choosing MP4 did not show the bitrate options and hide Codec settings.");
    Click(window, kSegmentControl + kSegmentBitrate * 10 + kBitratePresetCount);
    SetWindowTextW(g_customBitrateControl, L"12");
    Require(g_customBitrate && ReadBitrateSelection(ControlText(g_bitrateControl)) == 12'000'000u,
            "A custom MP4 bitrate was not used.");
    Click(window, kSegmentControl + kSegmentBitrate * 10 + 2);
    Require(!g_customBitrate && ReadBitrateSelection(ControlText(g_bitrateControl)) == 8'000'000u,
            "The 8 Mbps preset was not selected.");
    Click(window, kSegmentControl + kSegmentFormat * 10 + kFormatLagarith);
    Require(!Shown(GetDlgItem(window, kSegmentControl + kSegmentBitrate * 10)) &&
            Shown(g_codecSettingsControl) &&
            ControlText(g_pathControl).find(L".avi") != std::wstring::npos,
            "Choosing Lagarith did not disable the MP4 options.");
    Click(window, kSegmentControl + kSegmentFrameRate * 10 + kCustomFrameRate);
    SetWindowTextW(g_customFrameRateControl, L"12.5");
    const auto rate = SelectedFrameRate();
    Require(Shown(g_customFrameRateControl) && rate && rate->numerator == 125 && rate->denominator == 10,
            "A custom recording frame rate was not used.");
    Click(window, kSegmentControl + kSegmentColor * 10 + 0);
    Require(!g_monochromePreview && SendMessageW(g_colorControl, CB_GETCURSEL, 0, 0) == 0,
            "Choosing source color did not update the selection.");
    const LRESULT variable = SendMessageW(g_variableBitrateControl, BM_GETCHECK, 0, 0);
    Click(window, kVariableBitrateControl);
    Require(SendMessageW(g_variableBitrateControl, BM_GETCHECK, 0, 0) != variable,
            "The variable bitrate box did not toggle.");

    Click(window, kRailControl + static_cast<int>(Page::Record));
    Require(Shown(GetDlgItem(window, kDurationControl)) &&
            ControlText(GetDlgItem(window, kDurationControl)) == L"Auto stop: No limit",
            "Developer mode should show the unlimited-by-default recording timer.");
    Require(!RecordingDurationReached(0, 50000, 30000) &&
            !RecordingDurationReached(1000, 30999, 30000) &&
            RecordingDurationReached(1000, 31000, 30000) &&
            !RecordingDurationReached(1000, 999999, 0),
            "The recording duration threshold or unlimited mode is incorrect.");
    const std::array<ULONGLONG, 6> expectedDurations{{0, 30000, 60000, 300000, 600000, 1800000}};
    Require(kRecordingDurationsMs == expectedDurations, "The available recording durations are incorrect.");
    for (size_t i = 1; i < expectedDurations.size(); ++i) {
        Require(!RecordingDurationReached(1000, 1000 + expectedDurations[i] - 1, kRecordingDurationsMs[i]) &&
                RecordingDurationReached(1000, 1000 + expectedDurations[i], kRecordingDurationsMs[i]),
                "A recording duration did not stop at its selected threshold.");
    }
    g_recording = true;
    g_stopRequested.store(false);
    g_recordStart.store(GetTickCount64() - 30000);
    g_recordEnd.store(0);
    g_activeDurationMs = 30000;
    EnableRecordingControls(false);
    Require(!IsWindowEnabled(GetDlgItem(window, kDurationControl)),
            "The recording duration should be locked during recording.");
    SendMessageW(window, WM_TIMER, 2, 0);
    Require(g_stopRequested.load() && g_recordEnd.load() != 0,
            "The selected duration did not stop the recording.");
    g_recording = false;
    g_stopRequested.store(false);
    g_recordStart.store(0);
    g_recordEnd.store(0);
    g_activeDurationMs = 0;
    EnableWindow(g_recordControl, TRUE);
    EnableRecordingControls(true);
    Click(window, kRailControl + static_cast<int>(Page::Settings));
    g_durationSelection = 3;
    Click(window, kDeveloperModeControl);
    Require(!g_developerMode && g_durationSelection == 0 &&
            SendMessageW(g_formatControl, CB_GETCURSEL, 0, 0) == kDefaultFormat &&
            SendMessageW(g_frameRateControl, CB_GETCURSEL, 0, 0) == kDefaultFrameRate &&
            SendMessageW(g_colorControl, CB_GETCURSEL, 0, 0) == kDefaultColor &&
            g_monochromePreview && ControlText(g_pathControl).find(L".avi") != std::wstring::npos,
            "Returning to User mode did not enforce its recording settings.");
    shiftDoubleClick(true);
    Require(g_developerMode && SendMessageW(g_frameRateControl, CB_GETCURSEL, 0, 0) == kDefaultFrameRate &&
            SendMessageW(g_colorControl, CB_GETCURSEL, 0, 0) == kDefaultColor,
            "Developer mode should keep the User mode settings until changed.");
    Click(window, kRailControl + static_cast<int>(Page::Record));
    const int before = Width(g_previewControl);
    const POINT grip{(g_layout.splitter.left + g_layout.splitter.right) / 2,
                     (g_layout.splitter.top + g_layout.splitter.bottom) / 2};
    SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(grip.x, grip.y));
    SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(grip.x - 80, grip.y));
    SendMessageW(window, WM_LBUTTONUP, 0, MAKELPARAM(grip.x - 80, grip.y));
    const int narrower = Width(g_previewControl);
    Require(narrower > before - 100 && narrower < before - 60, "Dragging the splitter did not resize the preview.");
    SendMessageW(window, WM_LBUTTONDBLCLK, MK_LBUTTON,
                 MAKELPARAM((g_layout.splitter.left + g_layout.splitter.right) / 2, grip.y));
    Require(g_sideCollapsed && !Shown(g_recordControl) && Width(g_previewControl) > before,
            "Double-clicking the splitter did not hide the side panel.");
    SendMessageW(window, WM_LBUTTONDBLCLK, MK_LBUTTON,
                 MAKELPARAM((g_layout.splitter.left + g_layout.splitter.right) / 2, grip.y));
    Require(!g_sideCollapsed && Shown(g_recordControl) && Width(g_previewControl) == narrower,
            "Double-clicking the splitter again did not restore the side panel.");

    g_privacyMasks = {{0.1, 0.1, 0.2, 0.2}, {0.3, 0.3, 0.4, 0.4}};
    UpdatePrivacyMaskControls();
    Require(ControlText(g_privacyMaskControl) == L"Draw mask (2/5)", "The mask button did not show the mask count.");
    NdiSource demo;
    demo.name = L"Demo source";
    demo.ndiName = "Demo source";
    g_sources = {demo};
    SendMessageW(g_sourceControl, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(demo.name.c_str()));
    SendMessageW(g_sourceControl, CB_SETCURSEL, 0, 0);
    g_privacyMaskSource = demo;
    Click(window, kRailControl + static_cast<int>(Page::Settings));
    Click(window, kPrivacyMaskControl);
    Require(g_drawingPrivacyMask, "Draw mask did not start drawing on the Settings page.");
    Click(window, kRailControl + static_cast<int>(Page::Record));
    Require(!g_drawingPrivacyMask, "Leaving the Settings page did not cancel mask drawing.");

    g_recording = true;
    EnableRecordingControls(false);
    Require(g_page == Page::Record && !IsWindowEnabled(g_railControls[static_cast<size_t>(Page::Settings)]) &&
            !IsWindowEnabled(g_railControls[static_cast<size_t>(Page::Calibrate)]),
            "Recording should lock the Settings and Calibrate pages.");
    Click(window, kRailControl + static_cast<int>(Page::Settings));
    Require(g_page == Page::Record, "The locked Settings page opened during recording.");
    Click(window, kRailControl + static_cast<int>(Page::Calibrate));
    Require(g_page == Page::Record, "The locked Calibrate page opened during recording.");
    g_recording = false;
    EnableRecordingControls(true);
    Require(IsWindowEnabled(g_railControls[static_cast<size_t>(Page::Settings)]) &&
            IsWindowEnabled(g_railControls[static_cast<size_t>(Page::Calibrate)]),
            "The Settings and Calibrate pages were not unlocked after recording.");
    ClearPrivacyMasks();
    DestroyWindow(window);
}

} // namespace

int main(int argc, char** argv) {
    try {
        ComApartment apartment;
        CheckHResult(MFStartup(MF_VERSION), L"Starting Media Foundation");
        try {
            TempDirectory temp;
            if (argc > 2 && std::string(argv[1]) == "--user-guide") {
                const std::string path = argv[2];
                CheckUserGuide(std::wstring(path.begin(), path.end()));
                MFShutdown();
                std::cout << "User guide and screenshot checks passed.\n";
                return 0;
            }
            if (argc > 1 && std::string(argv[1]) == "--ndi-settings") {
                CheckNdiSettings(temp);
                CheckNdiGroupDiscovery();
                MFShutdown();
                std::cout << "NDI device page and settings checks passed.\n";
                return 0;
            }
            if (argc > 1 && std::string(argv[1]) == "--ui") {
                CheckRecordingFileSize(temp);
                CheckUserInterface();
                MFShutdown();
                std::cout << "User interface checks passed.\n";
                return 0;
            }
            if (argc > 1 && std::string(argv[1]) == "--frame-rate") {
                CheckFrameRateConversion();
                for (const auto& rate : std::vector<std::optional<FrameRate>>{
                         std::nullopt, FrameRate{30, 1}, FrameRate{15, 1},
                         FrameRate{15, 2}, FrameRate{29970, 1000}, FrameRate{1, 1}, FrameRate{85, 1}}) {
                    CheckQueuedFrameRate(temp.File(L"frame-rate.avi"),
                                         RecordingFormat::UncompressedAvi, rate);
                    CheckQueuedFrameRate(temp.File(L"frame-rate.mp4"), RecordingFormat::H264Mp4, rate);
                }
                MFShutdown();
                std::cout << "Recording FPS parsing, resampling, AVI and MP4 checks passed.\n";
                return 0;
            }
            if (argc > 1 && std::string(argv[1]) == "--monochrome") {
                CheckMonochromeRecording(temp.File(L"monochrome.avi"), temp.File(L"monochrome.mp4"));
                MFShutdown();
                std::cout << "Monochrome AVI and MP4 recording checks passed.\n";
                return 0;
            }
            if (argc > 1 && std::string(argv[1]) == "--privacy-masks") {
                CheckPrivacyMasks();
                MFShutdown();
                std::cout << "Privacy mask frame checks passed.\n";
                return 0;
            }
            if (argc > 1 && std::string(argv[1]) == "--calibration") {
                CheckGrabberAndCalibration();
                MFShutdown();
                std::cout << "Grabber protocol and calibration checks passed.\n";
                return 0;
            }
            if (argc > 1 && std::string(argv[1]) == "--lagarith") {
                HIC codec = ICOpen(ICTYPE_VIDEO, kLagarithFourCC, ICMODE_COMPRESS);
                if (!codec) {
                    MFShutdown();
                    std::cout << "Lagarith check skipped: 64-bit encoder unavailable.\n";
                    return 77;
                }
                try {
                    CheckLagarith(temp.File(L"lagarith.avi"), codec);
                    CheckQueuedFrameRate(temp.File(L"frame-rate.avi"),
                                         RecordingFormat::LagarithAvi, FrameRate{15, 2});
                } catch (...) {
                    ICClose(codec);
                    throw;
                }
                ICClose(codec);
                MFShutdown();
                std::cout << "Lagarith encoding and decoding check passed.\n";
                return 0;
            }
            if (argc > 1 && std::string(argv[1]) == "--bitrate") {
                CheckMp4Bitrate(temp.File(L"low-bitrate.mp4"), temp.File(L"high-bitrate.mp4"),
                                temp.File(L"variable-bitrate.mp4"));
                MFShutdown();
                std::cout << "MP4 bitrate configuration check passed.\n";
                return 0;
            }
            constexpr int width = 96;
            constexpr int height = 64;
            constexpr int stride = width * 4 + 16;
            std::vector<uint8_t> pixels(stride * height, 0);
            for (int y = 0; y < height; ++y) {
                for (int x = 0; x < width; ++x) {
                    auto* pixel = pixels.data() + y * stride + x * 4;
                    pixel[0] = pixel[1] = pixel[2] = y < height / 2 ? 255 : 0;
                    pixel[3] = 255;
                }
            }
            NDIlib_video_frame_v2_t frame;
            frame.xres = width;
            frame.yres = height;
            frame.FourCC = NDIlib_FourCC_video_type_BGRX;
            frame.frame_rate_N = 30;
            frame.frame_rate_D = 1;
            frame.line_stride_in_bytes = stride;
            frame.p_data = pixels.data();

            const auto preview = MakePreviewFrame(frame);
            CheckWindowTitle();
            CheckOutputCollisions(temp);
            CheckDroppedFrameReport(temp);
            Require(!ParseBitrate(L"").has_value() &&
                    ParseBitrate(L"1") == 1'000'000u &&
                    ParseBitrate(L"1000") == 1'000'000'000u,
                "MP4 bitrate parsing failed for valid values.");
            Require(!ReadBitrateSelection(L"Auto").has_value() &&
                    !ReadBitrateSelection(L"").has_value() &&
                    ReadBitrateSelection(L"Medium (8 Mbps)") == 8'000'000u &&
                    ReadBitrateSelection(L"Very high (40 Mbps)") == 40'000'000u &&
                    ReadBitrateSelection(L"12") == 12'000'000u,
                    "MP4 bitrate dropdown selection failed.");
            Require(ClassifyDiskSpace(std::nullopt) == DiskSpaceLevel::Unknown &&
                    ClassifyDiskSpace(14 * kGigabyte) == DiskSpaceLevel::Critical &&
                    ClassifyDiskSpace(15 * kGigabyte) == DiskSpaceLevel::Low &&
                    ClassifyDiskSpace(19 * kGigabyte) == DiskSpaceLevel::Low &&
                    ClassifyDiskSpace(20 * kGigabyte) == DiskSpaceLevel::Ok,
                "Disk space classification failed at the warning and stop thresholds.");
            for (const wchar_t* invalid : {L"0", L"1001", L"-1", L"1.5", L"999999999999"}) {
                bool rejected = false;
                try { ParseBitrate(invalid); } catch (const std::runtime_error&) { rejected = true; }
                Require(rejected, "MP4 bitrate parsing accepted an invalid value.");
            }
            Require(preview->sourceWidth == width && preview->sourceHeight == height &&
                    preview->frameRateN == 30 && preview->frameRateD == 1,
                    "Preview did not preserve source video information.");
            Require(NumericSourceAddress("192.168.1.23:5960") == L"192.168.1.23" &&
                    NumericSourceAddress("tcp://[2001:db8::1]:5960") == L"2001:db8::1" &&
                    NumericSourceAddress("tcp://camera.local:5960").empty() &&
                    NumericSourceAddress("").empty(),
                    "Source IP parsing accepted an invalid address or rejected a numeric address.");
            Require(IsNumericIp(L"192.168.1.23") && IsNumericIp(L"2001:db8::1") &&
                    !IsNumericIp(L"camera.local") && !IsNumericIp(L"192.168.1.23:5960") &&
                    !IsNumericIp(L"999.1.2.3") && !IsNumericIp(L""),
                    "NDI discovery IP validation failed.");
            Require(preview->pixels[0] == 255 &&
                    preview->pixels[static_cast<size_t>(width) * (height - 1) * 4] == 0,
                    "Preview frame is vertically inverted or has an incorrect stride.");
            Require(FormatRecordingTime(0, 0, 100000) == L"Recording time: 00:00:00",
                    "Timer should not run before the first frame.");
            Require(FormatRecordingTime(1000, 0, 3'662'000) == L"Recording time: 01:01:01",
                    "Timer did not show elapsed recording time.");
            Require(FormatRecordingTime(1000, 5000, 100000) == L"Recording time: 00:00:04",
                    "Timer did not retain the stopped recording time.");

            const auto aviPath = temp.File(L"test.avi");
            {
                AviWriter writer(aviPath, frame);
                writer.Write(frame);
                writer.Finish();
            }
            CheckAvi(aviPath, static_cast<size_t>(width) * height * 4, width * 4);
            CheckOpenDmlAvi(temp.File(L"opendml.avi"), frame);
            CheckQueueOverflowDrain(temp.File(L"overflow.avi"));

            RecordingOptions configuredMp4;
            configuredMp4.path = temp.File(L"bitrate.mp4");
            configuredMp4.bitrate = ParseBitrate(L"4");
            {
                auto writer = CreateWriter(configuredMp4, frame);
                for (int i = 0; i < 30; ++i) writer->Write(frame);
                writer->Finish();
            }
            CheckMp4(configuredMp4.path);

            const auto mp4Path = temp.File(L"test.mp4");
            CheckNdiPreviewAndRecording(frame, mp4Path);
            CheckMp4(mp4Path);
        } catch (...) {
            MFShutdown();
            throw;
        }
        MFShutdown();
        std::cout << "Preview, AVI and MP4 orientation checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
