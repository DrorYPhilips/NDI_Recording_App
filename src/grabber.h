#pragma once
// Magewell frame-grabber control and the calibration math, ported from Video Configuration Lite
// (NDI_VideoCalibration). Include after <windows.h>.

#include <winhttp.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cwctype>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")

namespace grabber {

constexpr int kMinBrightness = -100;
constexpr int kMaxBrightness = 100;
constexpr int kMinContrast = 50;
constexpr int kMaxContrast = 200;
constexpr int kDefaultBrightness = 0;
constexpr int kDefaultContrast = 100;

// The grabber could not be reached or answered unexpectedly.
class DeviceError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// The calibration targets cannot be reached; the grabber itself still works.
class CalibrationError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class Cancelled : public std::exception {
public:
    const char* what() const noexcept override { return "Calibration cancelled."; }
};

struct VideoSettings {
    int brightness = kDefaultBrightness;
    int contrast = kDefaultContrast;
    bool operator==(const VideoSettings& other) const {
        return brightness == other.brightness && contrast == other.contrast;
    }
};

// ---------------------------------------------------------------------------
// Grabber protocol helpers

inline std::string Md5Hex(std::string bytes) {
    std::array<uint8_t, 16> hash{};
    const NTSTATUS status = BCryptHash(BCRYPT_MD5_ALG_HANDLE, nullptr, 0,
        reinterpret_cast<PUCHAR>(bytes.data()), static_cast<ULONG>(bytes.size()),
        hash.data(), static_cast<ULONG>(hash.size()));
    SecureZeroMemory(bytes.data(), bytes.size());
    if (!BCRYPT_SUCCESS(status)) throw std::runtime_error("Could not compute the password hash.");
    static const char digits[] = "0123456789abcdef";
    std::string hex;
    for (const uint8_t byte : hash) {
        hex.push_back(digits[byte >> 4]);
        hex.push_back(digits[byte & 15]);
    }
    return hex;
}

// The grabber hashes the password as Latin-1 bytes.
inline std::string PasswordBytes(const std::wstring& password) {
    std::string bytes;
    for (const wchar_t character : password) {
        if (character > 255) {
            throw std::invalid_argument("The password must contain only characters supported by the grabber.");
        }
        bytes.push_back(static_cast<char>(character));
    }
    return bytes;
}

// The user name goes into the login query, so only unreserved ASCII characters are accepted.
inline std::string UserQueryValue(const std::wstring& user) {
    if (user.empty()) throw std::invalid_argument("Enter the grabber user name.");
    std::string value;
    for (const wchar_t character : user) {
        const bool plain = (character >= L'0' && character <= L'9') || (character >= L'A' && character <= L'Z') ||
                           (character >= L'a' && character <= L'z') || character == L'-' || character == L'_' ||
                           character == L'.';
        if (!plain) throw std::invalid_argument("The user name may contain only letters, digits, '-', '_' and '.'.");
        value.push_back(static_cast<char>(character));
    }
    return value;
}

struct Endpoint {
    std::wstring host;
    INTERNET_PORT port = 80;
};

inline Endpoint ParseEndpoint(const std::wstring& text) {
    const auto invalid = [] {
        return std::invalid_argument("Enter a valid grabber IP address or hostname, optionally with a port.");
    };
    size_t first = 0;
    size_t last = text.size();
    while (first < last && iswspace(text[first])) ++first;
    while (last > first && iswspace(text[last - 1])) --last;
    const std::wstring trimmed = text.substr(first, last - first);
    const size_t colon = trimmed.find(L':');
    if (colon != std::wstring::npos && trimmed.find(L':', colon + 1) != std::wstring::npos) throw invalid();
    Endpoint endpoint;
    endpoint.host = trimmed.substr(0, colon);
    if (endpoint.host.empty()) throw invalid();
    for (const wchar_t character : endpoint.host) {
        const bool ok = (character >= L'0' && character <= L'9') || (character >= L'a' && character <= L'z') ||
                        (character >= L'A' && character <= L'Z') || character == L'.' || character == L'-' ||
                        character == L'_';
        if (!ok) throw invalid();
    }
    if (colon != std::wstring::npos) {
        const std::wstring port = trimmed.substr(colon + 1);
        if (port.empty() || port.size() > 5) throw invalid();
        unsigned value = 0;
        for (const wchar_t character : port) {
            if (character < L'0' || character > L'9') throw invalid();
            value = value * 10 + static_cast<unsigned>(character - L'0');
        }
        if (value == 0 || value > 65535) throw invalid();
        endpoint.port = static_cast<INTERNET_PORT>(value);
    }
    return endpoint;
}

// Reads the top-level members of a JSON object. Strings and numbers are returned as text;
// nested objects and arrays are skipped.
inline std::map<std::string, std::string> ParseJsonObject(const std::string& text) {
    const auto bad = [] { return DeviceError("The grabber returned an invalid response."); };
    size_t i = 0;
    const auto skipSpace = [&] { while (i < text.size() && static_cast<unsigned char>(text[i]) <= 0x20) ++i; };
    const auto readString = [&] {
        if (i >= text.size() || text[i] != '"') throw bad();
        ++i;
        std::string value;
        while (i < text.size() && text[i] != '"') {
            if (text[i] == '\\') {
                if (++i >= text.size()) throw bad();
            }
            value.push_back(text[i++]);
        }
        if (i >= text.size()) throw bad();
        ++i;
        return value;
    };
    std::map<std::string, std::string> members;
    skipSpace();
    if (i >= text.size() || text[i] != '{') throw bad();
    ++i;
    skipSpace();
    if (i < text.size() && text[i] == '}') return members;
    while (true) {
        skipSpace();
        const std::string key = readString();
        skipSpace();
        if (i >= text.size() || text[i] != ':') throw bad();
        ++i;
        skipSpace();
        if (i >= text.size()) throw bad();
        if (text[i] == '"') {
            members[key] = readString();
        } else if (text[i] == '{' || text[i] == '[') {
            int depth = 0;
            do {
                if (text[i] == '"') {
                    readString();
                    continue;
                }
                if (text[i] == '{' || text[i] == '[') ++depth;
                if (text[i] == '}' || text[i] == ']') --depth;
                ++i;
            } while (depth > 0 && i < text.size());
            if (depth != 0) throw bad();
        } else {
            const size_t start = i;
            while (i < text.size() && text[i] != ',' && text[i] != '}') ++i;
            size_t end = i;
            while (end > start && static_cast<unsigned char>(text[end - 1]) <= 0x20) --end;
            members[key] = text.substr(start, end - start);
        }
        skipSpace();
        if (i >= text.size()) throw bad();
        if (text[i] == ',') {
            ++i;
            continue;
        }
        if (text[i] == '}') break;
        throw bad();
    }
    return members;
}

inline std::optional<int> ParseInt(const std::string& text) {
    int value = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || result.ec != std::errc() || result.ptr != text.data() + text.size()) return std::nullopt;
    return value;
}

class MagewellClient {
public:
    // Logs in (as Admin unless another user is given) and returns the current video settings.
    VideoSettings Connect(const std::wstring& address, const std::wstring& password,
                          const std::wstring& user = L"Admin") {
        Disconnect();
        if (password.empty()) throw std::invalid_argument("Enter the frame grabber password.");
        const std::string userName = UserQueryValue(user);
        const Endpoint endpoint = ParseEndpoint(address);
        std::string hash = Md5Hex(PasswordBytes(password));
        host_ = endpoint.host;
        port_ = endpoint.port;
        try {
            const auto login = ParseJsonObject(Send("login&id=" + userName + "&pass=" + hash, false));
            CheckStatus(login);
            const auto sid = login.find("sid");
            if (sid == login.end() || sid->second.empty() ||
                std::any_of(sid->second.begin(), sid->second.end(), [](char c) {
                    return c <= 0x20 || c >= 0x7f || c == '"' || c == ',' || c == ';' || c == '\\';
                })) {
                throw DeviceError("The grabber did not return a valid session ID.");
            }
            session_ = sid->second;
            return Read();
        } catch (...) {
            Disconnect();
            throw;
        }
    }

    VideoSettings Read() {
        const auto config = ParseJsonObject(Send("get-video-config", true));
        CheckStatus(config);
        const auto brightness = config.find("brightness");
        const auto contrast = config.find("contrast");
        const auto b = brightness == config.end() ? std::nullopt : ParseInt(brightness->second);
        const auto c = contrast == config.end() ? std::nullopt : ParseInt(contrast->second);
        if (!b || !c || *b < kMinBrightness || *b > kMaxBrightness || *c < kMinContrast || *c > kMaxContrast) {
            throw DeviceError("The grabber returned invalid or unsupported video settings.");
        }
        return {*b, *c};
    }

    VideoSettings Apply(int brightness, int contrast) {
        if (brightness < kMinBrightness || brightness > kMaxBrightness ||
            contrast < kMinContrast || contrast > kMaxContrast) {
            throw std::out_of_range("Video settings are outside the supported range.");
        }
        CheckStatus(ParseJsonObject(Send("set-video-config&brightness=" + std::to_string(brightness) +
                                         "&contrast=" + std::to_string(contrast), true)));
        const VideoSettings result = Read();
        if (!(result == VideoSettings{brightness, contrast})) {
            throw DeviceError("The grabber did not report the requested settings after applying them.");
        }
        return result;
    }

    void Disconnect() {
        host_.clear();
        session_.clear();
    }

private:
    struct Handle {
        HINTERNET handle = nullptr;
        explicit Handle(HINTERNET value) : handle(value) {}
        Handle(const Handle&) = delete;
        Handle& operator=(const Handle&) = delete;
        ~Handle() { if (handle) WinHttpCloseHandle(handle); }
    };

    static void CheckStatus(const std::map<std::string, std::string>& response) {
        const auto status = response.find("status");
        const auto code = status == response.end() ? std::nullopt : ParseInt(status->second);
        if (!code) throw DeviceError("The grabber returned an invalid response.");
        if (*code == 36) throw DeviceError("Authentication failed. Check the user name and password.");
        if (*code != 0) throw DeviceError("The grabber returned error " + std::to_string(*code) + ".");
    }

    std::string Send(const std::string& query, bool authenticated) {
        if (host_.empty() || (authenticated && session_.empty())) {
            throw DeviceError("Connect to the grabber first.");
        }
        const auto failure = [](const char* what) {
            const DWORD error = GetLastError();
            if (error == ERROR_WINHTTP_TIMEOUT) return DeviceError("The grabber did not respond in time.");
            return DeviceError(std::string(what) + " (error " + std::to_string(error) + ").");
        };
        Handle session(WinHttpOpen(L"NDI-Recorder", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                   WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
        if (!session.handle) throw failure("Could not start the grabber connection");
        WinHttpSetTimeouts(session.handle, 5000, 5000, 5000, 5000);
        Handle connection(WinHttpConnect(session.handle, host_.c_str(), port_, 0));
        if (!connection.handle) throw failure("Could not reach the grabber");
        const std::wstring path = L"/mwapi?method=" + std::wstring(query.begin(), query.end());
        Handle request(WinHttpOpenRequest(connection.handle, L"GET", path.c_str(), nullptr,
                                          WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0));
        if (!request.handle) throw failure("Could not reach the grabber");
        DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(request.handle, WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof(redirect));
        DWORD features = WINHTTP_DISABLE_COOKIES;
        WinHttpSetOption(request.handle, WINHTTP_OPTION_DISABLE_FEATURE, &features, sizeof(features));
        if (authenticated) {
            const std::wstring cookie = L"Cookie: sid=" + std::wstring(session_.begin(), session_.end());
            WinHttpAddRequestHeaders(request.handle, cookie.c_str(), static_cast<DWORD>(-1L),
                                     WINHTTP_ADDREQ_FLAG_ADD);
        }
        if (!WinHttpSendRequest(request.handle, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !WinHttpReceiveResponse(request.handle, nullptr)) {
            throw failure("Could not reach the grabber");
        }
        DWORD status = 0;
        DWORD size = sizeof(status);
        if (!WinHttpQueryHeaders(request.handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX)) {
            throw failure("The grabber returned an invalid response");
        }
        if (status != 200) throw DeviceError("The grabber returned HTTP status " + std::to_string(status) + ".");
        std::string body;
        while (true) {
            DWORD available = 0;
            if (!WinHttpQueryDataAvailable(request.handle, &available)) throw failure("The grabber connection failed");
            if (available == 0) break;
            std::string chunk(available, '\0');
            DWORD read = 0;
            if (!WinHttpReadData(request.handle, chunk.data(), available, &read)) {
                throw failure("The grabber connection failed");
            }
            body.append(chunk, 0, read);
            if (body.size() > 1024 * 1024) throw DeviceError("The grabber returned an invalid response.");
        }
        return body;
    }

    std::wstring host_;
    INTERNET_PORT port_ = 80;
    std::string session_;
};

// ---------------------------------------------------------------------------
// Video frames

struct PixelPoint {
    int x = 0;
    int y = 0;
};

// Luma (Y) of an NDI UYVY frame. Rows are padded to a multiple of four bytes for Windows bitmaps.
struct GrayFrame {
    int width = 0;
    int height = 0;
    int stride = 0;
    std::vector<uint8_t> pixels;
    std::array<int, 256> histogram{};
    std::chrono::steady_clock::time_point received;

    uint8_t At(int x, int y) const {
        return pixels[static_cast<size_t>(y) * static_cast<size_t>(stride) + static_cast<size_t>(x)];
    }
};

// The grabber shows values 129-254 one level lower than the video carries them.
inline int CorrectValue(uint8_t value) {
    return value > 128 && value < 255 ? value + 1 : value;
}

inline std::shared_ptr<GrayFrame> ExtractUyvy(const uint8_t* data, size_t size, int width, int height, int stride) {
    if (!data || width <= 0 || height <= 0 || width % 2 != 0 || width > 8192 || height > 8192 ||
        stride < width * 2 || static_cast<uint64_t>(stride) * static_cast<uint64_t>(height) > size ||
        static_cast<uint64_t>(stride) * static_cast<uint64_t>(height) > 128ULL * 1024 * 1024) {
        throw std::invalid_argument("Invalid UYVY frame dimensions or stride.");
    }
    auto frame = std::make_shared<GrayFrame>();
    frame->width = width;
    frame->height = height;
    frame->stride = (width + 3) & ~3;
    frame->pixels.assign(static_cast<size_t>(frame->stride) * static_cast<size_t>(height), 0);
    for (int y = 0; y < height; ++y) {
        const uint8_t* row = data + static_cast<size_t>(y) * static_cast<size_t>(stride);
        uint8_t* output = frame->pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(frame->stride);
        for (int x = 0; x < width; ++x) {
            output[x] = row[x * 2 + 1];
            ++frame->histogram[output[x]];
        }
    }
    return frame;
}

// 8-bit grayscale BMP, bottom-up as the format requires.
inline std::vector<uint8_t> EncodeBmp8(const GrayFrame& frame) {
    const uint32_t imageSize = static_cast<uint32_t>(frame.stride) * static_cast<uint32_t>(frame.height);
    const uint32_t offset = 14 + 40 + 256 * 4;
    std::vector<uint8_t> bmp;
    bmp.reserve(offset + imageSize);
    const auto put16 = [&](uint32_t value) { bmp.push_back(value & 255); bmp.push_back((value >> 8) & 255); };
    const auto put32 = [&](uint32_t value) { put16(value & 0xFFFF); put16(value >> 16); };
    bmp.push_back('B');
    bmp.push_back('M');
    put32(offset + imageSize);
    put32(0);
    put32(offset);
    put32(40);
    put32(static_cast<uint32_t>(frame.width));
    put32(static_cast<uint32_t>(frame.height));
    put16(1);
    put16(8);
    put32(0);
    put32(imageSize);
    put32(2835);
    put32(2835);
    put32(256);
    put32(256);
    for (int i = 0; i < 256; ++i) {
        bmp.push_back(static_cast<uint8_t>(i));
        bmp.push_back(static_cast<uint8_t>(i));
        bmp.push_back(static_cast<uint8_t>(i));
        bmp.push_back(0);
    }
    for (int y = frame.height - 1; y >= 0; --y) {
        const auto* row = frame.pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(frame.stride);
        bmp.insert(bmp.end(), row, row + frame.stride);
    }
    return bmp;
}

// Picks the darkest and brightest flat areas of the image as the black and white points.
inline std::optional<std::pair<PixelPoint, PixelPoint>> FindAutoPoints(const GrayFrame& frame) {
    constexpr int R = 2;
    constexpr int N = (2 * R + 1) * (2 * R + 1);
    const int w = frame.width;
    const int h = frame.height;
    if (w < 2 * R + 1 || h < 2 * R + 1) return std::nullopt;
    const size_t row = static_cast<size_t>(w) + 1;
    // Integral images give the 5x5 mean and variance of every pixel in constant time.
    std::vector<int64_t> sum(row * (static_cast<size_t>(h) + 1));
    std::vector<int64_t> square(sum.size());
    for (int y = 0; y < h; ++y) {
        int64_t rowSum = 0;
        int64_t rowSquare = 0;
        for (int x = 0; x < w; ++x) {
            const int64_t value = frame.At(x, y);
            rowSum += value;
            rowSquare += value * value;
            sum[(static_cast<size_t>(y) + 1) * row + static_cast<size_t>(x) + 1] = sum[static_cast<size_t>(y) * row + static_cast<size_t>(x) + 1] + rowSum;
            square[(static_cast<size_t>(y) + 1) * row + static_cast<size_t>(x) + 1] = square[static_cast<size_t>(y) * row + static_cast<size_t>(x) + 1] + rowSquare;
        }
    }
    const auto box = [&](const std::vector<int64_t>& a, int x, int y) {
        const auto at = [&](int yy, int xx) { return a[static_cast<size_t>(yy) * row + static_cast<size_t>(xx)]; };
        return at(y + R + 1, x + R + 1) - at(y - R, x + R + 1) - at(y + R + 1, x - R) + at(y - R, x - R);
    };
    std::vector<int64_t> sums(static_cast<size_t>(w) * static_cast<size_t>(h));
    std::vector<uint8_t> flat(sums.size());
    int64_t minSum = INT64_MAX;
    int64_t maxSum = -1;
    for (int y = R; y < h - R; ++y) {
        for (int x = R; x < w - R; ++x) {
            const int64_t s = box(sum, x, y);
            const int64_t q = box(square, x, y);
            const size_t index = static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);
            sums[index] = s;
            // Variance below 4 means a flat area, not an edge or a noise spike.
            flat[index] = q * N - s * s < 4LL * N * N;
            if (!flat[index]) continue;
            minSum = std::min(minSum, s);
            maxSum = std::max(maxSum, s);
        }
    }
    if (maxSum < 0) return std::nullopt;

    // Among flat areas within one level of the extreme, take the one nearest the centre of that group.
    const auto pick = [&](auto accept) {
        double cx = 0, cy = 0;
        int count = 0;
        for (int y = R; y < h - R; ++y) {
            for (int x = R; x < w - R; ++x) {
                const size_t index = static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);
                if (flat[index] && accept(sums[index])) { cx += x; cy += y; ++count; }
            }
        }
        cx /= count;
        cy /= count;
        PixelPoint best;
        double bestDistance = 1e300;
        for (int y = R; y < h - R; ++y) {
            for (int x = R; x < w - R; ++x) {
                const size_t index = static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);
                if (!flat[index] || !accept(sums[index])) continue;
                const double distance = (x - cx) * (x - cx) + (y - cy) * (y - cy);
                if (distance < bestDistance) { bestDistance = distance; best = {x, y}; }
            }
        }
        return best;
    };
    return std::make_pair(pick([&](int64_t s) { return s <= minSum + N; }),
                          pick([&](int64_t s) { return s >= maxSum - N; }));
}

// ---------------------------------------------------------------------------
// Calibration search. Both searches assume the measured value never decreases as the control value increases.

// Highest control value whose measurement is at or below target; nullopt if even the lowest exceeds it.
template <class Measure>
std::optional<int> FindHighestAtOrBelow(int low, int high, int target, Measure measure) {
    if (measure(low) > target) return std::nullopt;
    int lo = low;
    int hi = high;
    while (lo < hi) {
        const int mid = lo + (hi - lo + 1) / 2;
        if (measure(mid) <= target) lo = mid; else hi = mid - 1;
    }
    return lo;
}

// Lowest control value whose measurement is at or above target; nullopt if even the highest falls short.
template <class Measure>
std::optional<int> FindLowestAtOrAbove(int low, int high, int target, Measure measure) {
    if (measure(high) < target) return std::nullopt;
    int lo = low;
    int hi = high;
    while (lo < hi) {
        const int mid = lo + (hi - lo) / 2;
        if (measure(mid) >= target) hi = mid; else lo = mid + 1;
    }
    return hi;
}

struct Measurement {
    int black = -1;
    int white = -1;
};

struct CalibrationState {
    int brightness = kDefaultBrightness;
    int contrast = kDefaultContrast;
};

struct CalibrationOutcome {
    bool finished = false;
    Measurement last;
};

constexpr int kMaxCalibrationRounds = 5;

// Raises brightness until the black point reads 0, then contrast until the white point reads 255,
// repeating because the two controls interact. apply(b, c) writes the values to the grabber and
// measure() returns the fresh black and white readings. state always holds the last applied values.
template <class Apply, class Measure, class Progress>
CalibrationOutcome RunCalibration(CalibrationState& state, Apply apply, Measure measure, Progress progress) {
    const auto attempt = [&](int brightness, int contrast) {
        apply(brightness, contrast);
        state.brightness = brightness;
        state.contrast = contrast;
        return measure();
    };
    CalibrationOutcome outcome;
    for (int round = 1; round <= kMaxCalibrationRounds && !outcome.finished; ++round) {
        progress(round, true);
        const auto brightness = FindHighestAtOrBelow(kMinBrightness, kMaxBrightness, 0,
            [&](int value) { return attempt(value, state.contrast).black; });
        if (!brightness) {
            throw CalibrationError("The black point cannot reach 0 even at minimum brightness. Pick a darker pixel.");
        }
        state.brightness = *brightness;
        progress(round, false);
        const auto contrast = FindLowestAtOrAbove(kMinContrast, kMaxContrast, 255,
            [&](int value) { return attempt(state.brightness, value).white; });
        if (!contrast) {
            throw CalibrationError("The white point cannot reach 255 even at maximum contrast. Pick a brighter pixel.");
        }
        outcome.last = attempt(*brightness, *contrast);
        outcome.finished = outcome.last.black == 0 && outcome.last.white == 255;
    }
    return outcome;
}

} // namespace grabber
