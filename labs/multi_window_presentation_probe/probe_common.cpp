#include "probe_common.h"

#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"

#include <SDL3/SDL_properties.h>
#include <dwmapi.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <iomanip>
#include <limits>
#include <sstream>
#include <system_error>
#include <thread>
#include <utility>

namespace duct::multi_window_probe {

namespace {

[[nodiscard]] auto MakeSdlError(const char* operation) -> Error {
    return Error(ErrorCode::PlatformFailure, std::string(operation) + " failed: " + SDL_GetError(),
                 ErrorSubsystem::Platform);
}

[[nodiscard]] auto MakeWin32Error(const char* operation, DWORD errorCode) -> Error {
    return Error(ErrorCode::PlatformFailure,
                 std::string(operation) + " failed with Win32 error " + std::to_string(errorCode),
                 ErrorSubsystem::Platform,
                 NativeErrorCode{.domain = NativeErrorDomain::Win32,
                                 .value = static_cast<std::int64_t>(errorCode)});
}

[[nodiscard]] auto ExecutableDirectory() -> Result<std::filesystem::path> {
    std::wstring buffer(32768, L'\0');
    const DWORD length =
        GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) {
        return Result<std::filesystem::path>::Err(ErrorCode::PlatformFailure,
                                                  "GetModuleFileNameW failed for probe executable",
                                                  ErrorSubsystem::Platform);
    }
    buffer.resize(length);
    return Result<std::filesystem::path>::Ok(std::filesystem::path{buffer}.parent_path());
}

[[nodiscard]] auto WideToUtf8(std::wstring_view text) -> Result<std::string> {
    if (text.empty()) {
        return Result<std::string>::Ok({});
    }
    if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return Result<std::string>::Err(ErrorCode::InvalidData, "probe argument is too long",
                                        ErrorSubsystem::Tooling);
    }
    const int length = static_cast<int>(text.size());
    const int required = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length,
                                             nullptr, 0, nullptr, nullptr);
    if (required <= 0) {
        return Result<std::string>::Err(
            ErrorCode::InvalidData, "probe argument is not valid Unicode", ErrorSubsystem::Tooling);
    }
    std::string result(static_cast<std::size_t>(required), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, result.data(),
                            required, nullptr, nullptr) != required) {
        return Result<std::string>::Err(ErrorCode::PlatformFailure,
                                        "WideCharToMultiByte returned an inconsistent length",
                                        ErrorSubsystem::Platform);
    }
    return Result<std::string>::Ok(std::move(result));
}

template <typename Integer>
[[nodiscard]] auto ParseUnsigned(std::wstring_view text, std::string_view option, Integer minimum,
                                 Integer maximum) -> Result<Integer> {
    auto utf8 = WideToUtf8(text);
    if (utf8.IsErr()) {
        return Result<Integer>::Err(std::move(utf8).TakeError());
    }
    std::uint64_t parsed = 0;
    const std::string& value = utf8.Unwrap();
    const auto conversion = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (conversion.ec != std::errc{} || conversion.ptr != value.data() + value.size() ||
        parsed < static_cast<std::uint64_t>(minimum) ||
        parsed > static_cast<std::uint64_t>(maximum)) {
        return Result<Integer>::Err(ErrorCode::InvalidData,
                                    std::string(option) + " must be an integer in [" +
                                        std::to_string(minimum) + ", " + std::to_string(maximum) +
                                        "]",
                                    ErrorSubsystem::Tooling);
    }
    return Result<Integer>::Ok(static_cast<Integer>(parsed));
}

[[nodiscard]] auto JsonEscape(std::string_view input) -> std::string {
    std::string output;
    output.reserve(input.size() + 8);
    for (const unsigned char character : input) {
        switch (character) {
        case '"':
            output += "\\\"";
            break;
        case '\\':
            output += "\\\\";
            break;
        case '\b':
            output += "\\b";
            break;
        case '\f':
            output += "\\f";
            break;
        case '\n':
            output += "\\n";
            break;
        case '\r':
            output += "\\r";
            break;
        case '\t':
            output += "\\t";
            break;
        default:
            if (character < 0x20U) {
                std::ostringstream escaped;
                escaped << "\\u" << std::hex << std::setw(4) << std::setfill('0')
                        << static_cast<unsigned int>(character);
                output += escaped.str();
            } else {
                output.push_back(static_cast<char>(character));
            }
            break;
        }
    }
    return output;
}

[[nodiscard]] auto CsvEscape(std::string_view input) -> std::string {
    if (input.find_first_of(",\"\r\n") == std::string_view::npos) {
        return std::string{input};
    }
    std::string output{"\""};
    for (char character : input) {
        if (character == '"') {
            output += "\"\"";
        } else {
            output.push_back(character);
        }
    }
    output += '"';
    return output;
}

[[nodiscard]] auto UtcTimestamp() -> std::string {
    const auto now = std::chrono::system_clock::now();
    const std::time_t time = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
    gmtime_s(&utc, &time);
    std::ostringstream stream;
    stream << std::put_time(&utc, "%Y-%m-%dT%H:%M:%SZ");
    return stream.str();
}

[[nodiscard]] auto CheckedExtent(int width, int height, const char* operation)
    -> Result<PixelExtent> {
    if (width <= 0 || height <= 0) {
        return Result<PixelExtent>::Err(ErrorCode::InvalidState,
                                        std::string(operation) + " returned a non-positive extent",
                                        ErrorSubsystem::Platform);
    }
    return Result<PixelExtent>::Ok(PixelExtent{.width = static_cast<std::uint32_t>(width),
                                               .height = static_cast<std::uint32_t>(height)});
}

[[nodiscard]] auto IsSafeRunId(std::string_view runId) noexcept -> bool {
    if (runId.empty() || runId == "." || runId == "..") {
        return false;
    }
    for (unsigned char character : runId) {
        const bool accepted = std::isalnum(character) != 0 || character == '-' ||
                              character == '_' || character == '.';
        if (!accepted) {
            return false;
        }
    }
    return true;
}

class GdiCapture final {
  public:
    GdiCapture() = default;
    GdiCapture(const GdiCapture&) = delete;
    auto operator=(const GdiCapture&) -> GdiCapture& = delete;

    ~GdiCapture() {
        if (memoryDc_ != nullptr && previousBitmap_ != nullptr) {
            SelectObject(memoryDc_, previousBitmap_);
        }
        if (bitmap_ != nullptr) {
            DeleteObject(bitmap_);
        }
        if (memoryDc_ != nullptr) {
            DeleteDC(memoryDc_);
        }
        if (screenDc_ != nullptr) {
            ReleaseDC(nullptr, screenDc_);
        }
    }

    [[nodiscard]] auto Initialize(std::int32_t width, std::int32_t height) -> Result<void> {
        screenDc_ = GetDC(nullptr);
        if (screenDc_ == nullptr) {
            return Result<void>::Err(MakeWin32Error("GetDC(desktop capture)", GetLastError()));
        }
        memoryDc_ = CreateCompatibleDC(screenDc_);
        if (memoryDc_ == nullptr) {
            return Result<void>::Err(MakeWin32Error("CreateCompatibleDC", GetLastError()));
        }
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        bitmap_ = CreateDIBSection(screenDc_, &info, DIB_RGB_COLORS,
                                   reinterpret_cast<void**>(&pixels_), nullptr, 0);
        if (bitmap_ == nullptr || pixels_ == nullptr) {
            return Result<void>::Err(MakeWin32Error("CreateDIBSection", GetLastError()));
        }
        previousBitmap_ = SelectObject(memoryDc_, bitmap_);
        if (previousBitmap_ == nullptr || previousBitmap_ == HGDI_ERROR) {
            return Result<void>::Err(MakeWin32Error("SelectObject", GetLastError()));
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto Capture(POINT source, std::int32_t width, std::int32_t height)
        -> Result<void> {
        if (!BitBlt(memoryDc_, 0, 0, width, height, screenDc_, source.x, source.y,
                    SRCCOPY | CAPTUREBLT)) {
            return Result<void>::Err(MakeWin32Error("BitBlt", GetLastError()));
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto Pixels() const noexcept -> const std::byte* { return pixels_; }

  private:
    HDC screenDc_ = nullptr;
    HDC memoryDc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ previousBitmap_ = nullptr;
    std::byte* pixels_ = nullptr;
};

[[nodiscard]] auto WriteBitmap(const std::filesystem::path& path, const std::byte* pixels,
                               std::int32_t width, std::int32_t height) -> Result<void> {
    const std::uint64_t pixelBytes =
        static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height) * 4ULL;
    const std::uint64_t fileBytes =
        sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER) + pixelBytes;
    if (fileBytes > std::numeric_limits<DWORD>::max()) {
        return Result<void>::Err(ErrorCode::InvalidData, "captured BMP exceeds DWORD capacity",
                                 ErrorSubsystem::Tooling);
    }
    BITMAPFILEHEADER fileHeader{};
    fileHeader.bfType = 0x4D42U;
    fileHeader.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    fileHeader.bfSize = static_cast<DWORD>(fileBytes);
    BITMAPINFOHEADER infoHeader{};
    infoHeader.biSize = sizeof(BITMAPINFOHEADER);
    infoHeader.biWidth = width;
    infoHeader.biHeight = -height;
    infoHeader.biPlanes = 1;
    infoHeader.biBitCount = 32;
    infoHeader.biCompression = BI_RGB;
    infoHeader.biSizeImage = static_cast<DWORD>(pixelBytes);
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        return Result<void>::Err(ErrorCode::PermissionDenied,
                                 "failed to open captured BMP: " + path.string(),
                                 ErrorSubsystem::IO);
    }
    output.write(reinterpret_cast<const char*>(&fileHeader), sizeof(fileHeader));
    output.write(reinterpret_cast<const char*>(&infoHeader), sizeof(infoHeader));
    output.write(reinterpret_cast<const char*>(pixels), static_cast<std::streamsize>(pixelBytes));
    output.flush();
    if (!output) {
        return Result<void>::Err(ErrorCode::DiskFull, "failed while writing captured BMP",
                                 ErrorSubsystem::IO);
    }
    return Result<void>::Ok();
}

} // namespace

auto Utf8FromWide(std::wstring_view text) -> Result<std::string> {
    return WideToUtf8(text);
}

auto ParseProbeOptions(int argc, wchar_t** argv) -> Result<ProbeOptions> {
    auto executableDirectory = ExecutableDirectory();
    if (executableDirectory.IsErr()) {
        return Result<ProbeOptions>::Err(std::move(executableDirectory).TakeError());
    }

    ProbeOptions options;
    options.outputDirectory = executableDirectory.Unwrap() / L"evidence";

    for (int index = 1; index < argc; ++index) {
        const std::wstring_view argument{argv[index]};
        const auto requireValue = [&](std::wstring_view option) -> Result<std::wstring_view> {
            if (index + 1 >= argc) {
                auto name = WideToUtf8(option);
                if (name.IsErr()) {
                    return Result<std::wstring_view>::Err(std::move(name).TakeError());
                }
                return Result<std::wstring_view>::Err(ErrorCode::InvalidData,
                                                      name.Unwrap() + " requires a value",
                                                      ErrorSubsystem::Tooling);
            }
            return Result<std::wstring_view>::Ok(argv[++index]);
        };

        if (argument == L"--backend") {
            auto value = requireValue(argument);
            if (value.IsErr()) {
                return Result<ProbeOptions>::Err(std::move(value).TakeError());
            }
            if (value.Unwrap() == L"vulkan") {
                options.backend = ProbeBackend::Vulkan;
            } else if (value.Unwrap() == L"d3d12") {
                options.backend = ProbeBackend::D3D12;
            } else {
                return Result<ProbeOptions>::Err(ErrorCode::InvalidData,
                                                 "--backend must be vulkan or d3d12",
                                                 ErrorSubsystem::Tooling);
            }
        } else if (argument == L"--windows") {
            auto value = requireValue(argument);
            if (value.IsErr()) {
                return Result<ProbeOptions>::Err(std::move(value).TakeError());
            }
            auto parsed = ParseUnsigned<std::uint32_t>(value.Unwrap(), "--windows", 1U, 4U);
            if (parsed.IsErr()) {
                return Result<ProbeOptions>::Err(std::move(parsed).TakeError());
            }
            options.windowCount = parsed.Unwrap();
        } else if (argument == L"--frames" || argument == L"--recreate-cycles") {
            auto value = requireValue(argument);
            if (value.IsErr()) {
                return Result<ProbeOptions>::Err(std::move(value).TakeError());
            }
            const bool parsesFrames = argument == L"--frames";
            auto parsed = ParseUnsigned<std::uint32_t>(
                value.Unwrap(), parsesFrames ? "--frames" : "--recreate-cycles", 1U,
                parsesFrames ? 100000U : 1000U);
            if (parsed.IsErr()) {
                return Result<ProbeOptions>::Err(std::move(parsed).TakeError());
            }
            if (parsesFrames) {
                options.steadyFrames = parsed.Unwrap();
            } else {
                options.recreateCycles = parsed.Unwrap();
            }
        } else if (argument == L"--width" || argument == L"--height") {
            auto value = requireValue(argument);
            if (value.IsErr()) {
                return Result<ProbeOptions>::Err(std::move(value).TakeError());
            }
            auto parsed = ParseUnsigned<std::uint32_t>(
                value.Unwrap(), argument == L"--width" ? "--width" : "--height", 64U, 16384U);
            if (parsed.IsErr()) {
                return Result<ProbeOptions>::Err(std::move(parsed).TakeError());
            }
            if (argument == L"--width") {
                options.extent.width = parsed.Unwrap();
            } else {
                options.extent.height = parsed.Unwrap();
            }
        } else if (argument == L"--output") {
            auto value = requireValue(argument);
            if (value.IsErr()) {
                return Result<ProbeOptions>::Err(std::move(value).TakeError());
            }
            options.outputDirectory = std::filesystem::path{value.Unwrap()};
        } else if (argument == L"--run-id" || argument == L"--repo-commit") {
            auto value = requireValue(argument);
            if (value.IsErr()) {
                return Result<ProbeOptions>::Err(std::move(value).TakeError());
            }
            auto utf8 = WideToUtf8(value.Unwrap());
            if (utf8.IsErr()) {
                return Result<ProbeOptions>::Err(std::move(utf8).TakeError());
            }
            if (argument == L"--run-id") {
                options.runId = std::move(utf8).Unwrap();
            } else {
                options.repoCommit = std::move(utf8).Unwrap();
            }
        } else if (argument == L"--repo-dirty") {
            auto value = requireValue(argument);
            if (value.IsErr()) {
                return Result<ProbeOptions>::Err(std::move(value).TakeError());
            }
            if (value.Unwrap() == L"true") {
                options.repoDirty = true;
            } else if (value.Unwrap() == L"false") {
                options.repoDirty = false;
            } else {
                return Result<ProbeOptions>::Err(ErrorCode::InvalidData,
                                                 "--repo-dirty must be true or false",
                                                 ErrorSubsystem::Tooling);
            }
        } else if (argument == L"--no-validation") {
            options.enableValidation = false;
        } else if (argument == L"--no-lifecycle") {
            options.exerciseLifecycle = false;
        } else if (argument == L"--show-recreate-soak") {
            options.showRecreateSoak = true;
        } else if (argument == L"--help" || argument == L"-h") {
            PrintProbeUsage();
            return Result<ProbeOptions>::Err(ErrorCode::InvalidState, "help requested",
                                             ErrorSubsystem::Tooling);
        } else {
            auto invalid = WideToUtf8(argument);
            if (invalid.IsErr()) {
                return Result<ProbeOptions>::Err(std::move(invalid).TakeError());
            }
            return Result<ProbeOptions>::Err(ErrorCode::InvalidData,
                                             "unknown probe argument: " + invalid.Unwrap(),
                                             ErrorSubsystem::Tooling);
        }
    }

    if (options.windowCount != 1 && options.windowCount != 2 && options.windowCount != 4) {
        return Result<ProbeOptions>::Err(ErrorCode::InvalidData,
                                         "--windows must be exactly 1, 2, or 4",
                                         ErrorSubsystem::Tooling);
    }
    if (!IsSafeRunId(options.runId)) {
        return Result<ProbeOptions>::Err(
            ErrorCode::InvalidData,
            "--run-id must contain only letters, digits, dot, underscore, or hyphen",
            ErrorSubsystem::Tooling);
    }
    if (options.repoCommit.empty()) {
        return Result<ProbeOptions>::Err(ErrorCode::InvalidData, "--repo-commit must not be empty",
                                         ErrorSubsystem::Tooling);
    }
    return Result<ProbeOptions>::Ok(std::move(options));
}

auto ProbeBackendName(ProbeBackend backend) noexcept -> const char* {
    switch (backend) {
    case ProbeBackend::Vulkan:
        return "vulkan";
    case ProbeBackend::D3D12:
        return "d3d12";
    }
    return "unknown";
}

void PrintProbeUsage() {
    std::fputs("usage: multi_window_presentation_probe --backend vulkan|d3d12 "
               "--windows 1|2|4 [--frames <count>] [--recreate-cycles <1..1000>] "
               "[--width <pixels>] [--height <pixels>] "
               "[--output <directory>] [--run-id <id>] [--repo-commit <sha>] "
               "[--repo-dirty true|false] [--no-validation] [--no-lifecycle] "
               "[--show-recreate-soak]\n",
               stderr);
}

ProbeEvidence::ProbeEvidence(std::filesystem::path runDirectory, std::ofstream events,
                             std::ofstream timings, ProbeOptions options)
    : runDirectory_(std::move(runDirectory)), events_(std::move(events)),
      timings_(std::move(timings)), options_(std::move(options)) {}

auto ProbeEvidence::Create(const ProbeOptions& options) -> Result<ProbeEvidence> {
    const std::filesystem::path runDirectory = options.outputDirectory / options.runId;
    std::error_code error;
    if (std::filesystem::exists(runDirectory, error)) {
        if (error) {
            return Result<ProbeEvidence>::Err(ErrorCode::PermissionDenied,
                                              "failed to inspect probe evidence directory: " +
                                                  error.message(),
                                              ErrorSubsystem::IO);
        }
        const bool empty = std::filesystem::is_empty(runDirectory, error);
        if (error) {
            return Result<ProbeEvidence>::Err(ErrorCode::PermissionDenied,
                                              "failed to inspect probe evidence directory: " +
                                                  error.message(),
                                              ErrorSubsystem::IO);
        }
        if (!empty) {
            return Result<ProbeEvidence>::Err(
                ErrorCode::AlreadyExists,
                "refusing to overwrite non-empty probe run directory: " + runDirectory.string(),
                ErrorSubsystem::IO);
        }
    }
    std::filesystem::create_directories(runDirectory, error);
    if (error) {
        return Result<ProbeEvidence>::Err(
            ErrorCode::PermissionDenied,
            "failed to create probe evidence directory: " + error.message(), ErrorSubsystem::IO);
    }

    const std::filesystem::path eventsPath = runDirectory / "events.jsonl";
    const std::filesystem::path timingsPath = runDirectory / "timings.csv";
    std::ofstream events(eventsPath, std::ios::binary | std::ios::trunc);
    std::ofstream timings(timingsPath, std::ios::binary | std::ios::trunc);
    if (!events || !timings) {
        return Result<ProbeEvidence>::Err(ErrorCode::PermissionDenied,
                                          "failed to open probe evidence streams",
                                          ErrorSubsystem::IO);
    }
    timings << "phase,frame,target,operation,duration_ns,result\n";
    if (!timings) {
        return Result<ProbeEvidence>::Err(
            ErrorCode::DiskFull, "failed to initialize timing evidence", ErrorSubsystem::IO);
    }

    ProbeEvidence evidence{runDirectory, std::move(events), std::move(timings), options};
    auto metadata = evidence.Record("probe.created",
                                    {{"backend", ProbeBackendName(options.backend)},
                                     {"windowCount", std::to_string(options.windowCount)},
                                     {"steadyFrames", std::to_string(options.steadyFrames)},
                                     {"recreateCycles", std::to_string(options.recreateCycles)},
                                     {"requestedExtent", ToString(options.extent)},
                                     {"repoCommit", options.repoCommit},
                                     {"repoDirty", ToString(options.repoDirty)},
                                     {"validation", ToString(options.enableValidation)},
                                     {"lifecycle", ToString(options.exerciseLifecycle)},
                                     {"showRecreateSoak", ToString(options.showRecreateSoak)},
                                     {"compilerId", DUCT_M1_PROBE_COMPILER_ID},
                                     {"compilerVersion", DUCT_M1_PROBE_COMPILER_VERSION},
                                     {"windowsSdkVersion", DUCT_M1_PROBE_WINDOWS_SDK_VERSION},
#if defined(_MSC_VER)
                                     {"msvcVersion", std::to_string(_MSC_VER)},
                                     {"msvcFullVersion", std::to_string(_MSC_FULL_VER)},
                                     {"msvcLanguage", std::to_string(_MSVC_LANG)},
#endif
                                     {"cplusplusMacro", std::to_string(__cplusplus)}});
    if (metadata.IsErr()) {
        return Result<ProbeEvidence>::Err(std::move(metadata).TakeError());
    }
    return Result<ProbeEvidence>::Ok(std::move(evidence));
}

auto ProbeEvidence::Record(std::string_view event, std::initializer_list<EvidenceField> fields)
    -> Result<void> {
    if (!events_.is_open() || event.empty()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "probe event stream is closed or event name is empty",
                                 ErrorSubsystem::IO);
    }
    ++sequence_;
    events_ << "{\"sequence\":" << sequence_ << ",\"utc\":\"" << UtcTimestamp() << "\",\"event\":\""
            << JsonEscape(event) << '"';
    for (const EvidenceField& field : fields) {
        if (field.name.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "probe evidence field name must not be empty",
                                     ErrorSubsystem::Tooling);
        }
        events_ << ",\"" << JsonEscape(field.name) << "\":\"" << JsonEscape(field.value) << '"';
    }
    events_ << "}\n";
    events_.flush();
    if (!events_) {
        return Result<void>::Err(ErrorCode::DiskFull, "failed while writing probe event",
                                 ErrorSubsystem::IO);
    }
    return Result<void>::Ok();
}

auto ProbeEvidence::RecordTiming(std::string_view phase, std::uint64_t frame, std::uint32_t target,
                                 std::string_view operation, std::chrono::nanoseconds duration,
                                 std::string_view result) -> Result<void> {
    if (!timings_.is_open()) {
        return Result<void>::Err(ErrorCode::InvalidState, "probe timing stream is not open",
                                 ErrorSubsystem::IO);
    }
    timings_ << CsvEscape(phase) << ',' << frame << ',' << target << ',' << CsvEscape(operation)
             << ',' << duration.count() << ',' << CsvEscape(result) << '\n';
    timings_.flush();
    if (!timings_) {
        return Result<void>::Err(ErrorCode::DiskFull, "failed while writing probe timing",
                                 ErrorSubsystem::IO);
    }
    return Result<void>::Ok();
}

auto ProbeEvidence::WriteSummary(bool succeeded, std::string_view capabilityDecision,
                                 std::string_view message) -> Result<void> {
    const std::filesystem::path path = runDirectory_ / "summary.json";
    std::ofstream summary(path, std::ios::binary | std::ios::trunc);
    if (!summary) {
        return Result<void>::Err(ErrorCode::PermissionDenied,
                                 "failed to open probe summary: " + path.string(),
                                 ErrorSubsystem::IO);
    }
    summary << "{\n"
            << "  \"succeeded\": " << (succeeded ? "true" : "false") << ",\n"
            << "  \"capabilityDecision\": \"" << JsonEscape(capabilityDecision) << "\",\n"
            << "  \"message\": \"" << JsonEscape(message) << "\",\n"
            << "  \"backend\": \"" << ProbeBackendName(options_.backend) << "\",\n"
            << "  \"windowCount\": " << options_.windowCount << ",\n"
            << "  \"repoCommit\": \"" << JsonEscape(options_.repoCommit) << "\",\n"
            << "  \"repoDirty\": " << (options_.repoDirty ? "true" : "false") << ",\n"
            << "  \"eventCount\": " << sequence_ << "\n}\n";
    summary.flush();
    if (!summary) {
        return Result<void>::Err(ErrorCode::DiskFull, "failed while writing probe summary",
                                 ErrorSubsystem::IO);
    }
    return Result<void>::Ok();
}

auto ProbeEvidence::WriteTextArtifact(std::string_view fileName, std::string_view content)
    -> Result<void> {
    if (fileName.empty() || fileName.find_first_of("/\\") != std::string_view::npos) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "artifact name must be non-empty and path-separator free",
                                 ErrorSubsystem::Tooling);
    }
    const std::filesystem::path path = runDirectory_ / std::string{fileName};
    std::ofstream artifact(path, std::ios::binary | std::ios::trunc);
    if (!artifact) {
        return Result<void>::Err(ErrorCode::PermissionDenied,
                                 "failed to open probe artifact: " + path.string(),
                                 ErrorSubsystem::IO);
    }
    artifact.write(content.data(), static_cast<std::streamsize>(content.size()));
    artifact.flush();
    if (!artifact) {
        return Result<void>::Err(ErrorCode::DiskFull, "failed while writing probe artifact",
                                 ErrorSubsystem::IO);
    }
    return Result<void>::Ok();
}

SdlRuntime::SdlRuntime(bool initialized) noexcept : initialized_(initialized) {}

SdlRuntime::SdlRuntime(SdlRuntime&& other) noexcept
    : initialized_(std::exchange(other.initialized_, false)) {}

auto SdlRuntime::operator=(SdlRuntime&& other) noexcept -> SdlRuntime& {
    if (this != &other) {
        if (initialized_) {
            SDL_Quit();
        }
        initialized_ = std::exchange(other.initialized_, false);
    }
    return *this;
}

SdlRuntime::~SdlRuntime() {
    if (initialized_) {
        SDL_Quit();
    }
}

auto SdlRuntime::Create() -> Result<SdlRuntime> {
    if (!SDL_SetHintWithPriority(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0", SDL_HINT_OVERRIDE)) {
        return Result<SdlRuntime>::Err(MakeSdlError("SDL_SetHintWithPriority(show no-activate)"));
    }
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        return Result<SdlRuntime>::Err(MakeSdlError("SDL_Init"));
    }
    return Result<SdlRuntime>::Ok(SdlRuntime{true});
}

auto SdlRuntime::PumpEvents(std::chrono::milliseconds wait) -> Result<bool> {
    if (!initialized_) {
        return Result<bool>::Err(ErrorCode::NotInitialized, "SDL runtime is not initialized",
                                 ErrorSubsystem::Platform);
    }
    const auto deadline = std::chrono::steady_clock::now() + wait;
    do {
        SDL_Event event{};
        if (wait.count() > 0) {
            const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now());
            const int slice = static_cast<int>(std::clamp<std::int64_t>(remaining.count(), 0, 16));
            SDL_ClearError();
            if (!SDL_WaitEventTimeout(&event, slice) && SDL_GetError()[0] != '\0') {
                return Result<bool>::Err(MakeSdlError("SDL_WaitEventTimeout"));
            }
            if (event.type == SDL_EVENT_QUIT) {
                return Result<bool>::Ok(false);
            }
        }
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) {
                return Result<bool>::Ok(false);
            }
        }
    } while (wait.count() > 0 && std::chrono::steady_clock::now() < deadline);
    return Result<bool>::Ok(true);
}

ProbeWindow::ProbeWindow(SDL_Window* window, std::uint32_t index) noexcept
    : window_(window), index_(index) {}

ProbeWindow::ProbeWindow(ProbeWindow&& other) noexcept
    : window_(std::exchange(other.window_, nullptr)), index_(other.index_) {}

auto ProbeWindow::operator=(ProbeWindow&& other) noexcept -> ProbeWindow& {
    if (this != &other) {
        Destroy();
        window_ = std::exchange(other.window_, nullptr);
        index_ = other.index_;
    }
    return *this;
}

ProbeWindow::~ProbeWindow() {
    Destroy();
}

auto ProbeWindow::Create(ProbeBackend backend, std::uint32_t index, PixelExtent extent)
    -> Result<ProbeWindow> {
    SDL_PropertiesID properties = SDL_CreateProperties();
    if (properties == 0) {
        return Result<ProbeWindow>::Err(MakeSdlError("SDL_CreateProperties"));
    }
    const auto destroyProperties = [&properties]() {
        if (properties != 0) {
            SDL_DestroyProperties(properties);
            properties = 0;
        }
    };
    const std::string title = "Duct M1-0 Target " + std::to_string(index);
    const bool configured =
        SDL_SetStringProperty(properties, SDL_PROP_WINDOW_CREATE_TITLE_STRING, title.c_str()) &&
        SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, extent.width) &&
        SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, extent.height) &&
        SDL_SetBooleanProperty(properties, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, true) &&
        SDL_SetBooleanProperty(properties, SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN,
                               true) &&
        SDL_SetBooleanProperty(properties, SDL_PROP_WINDOW_CREATE_HIDDEN_BOOLEAN, true);
    if (!configured) {
        Error error = MakeSdlError("SDL_SetProperty(probe window create)");
        destroyProperties();
        return Result<ProbeWindow>::Err(std::move(error));
    }
    if (backend == ProbeBackend::Vulkan &&
        !SDL_SetBooleanProperty(properties, SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN, true)) {
        Error error = MakeSdlError("SDL_SetBooleanProperty(Vulkan window)");
        destroyProperties();
        return Result<ProbeWindow>::Err(std::move(error));
    }
    SDL_Window* window = SDL_CreateWindowWithProperties(properties);
    destroyProperties();
    if (window == nullptr) {
        return Result<ProbeWindow>::Err(MakeSdlError("SDL_CreateWindowWithProperties"));
    }
    if (!SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED)) {
        Error error = MakeSdlError("SDL_SetWindowPosition");
        SDL_DestroyWindow(window);
        return Result<ProbeWindow>::Err(std::move(error));
    }
    if ((SDL_GetWindowFlags(window) & SDL_WINDOW_HIDDEN) == 0) {
        SDL_DestroyWindow(window);
        return Result<ProbeWindow>::Err(ErrorCode::InvalidState,
                                        "probe window was not created hidden",
                                        ErrorSubsystem::Platform);
    }
    return Result<ProbeWindow>::Ok(ProbeWindow{window, index});
}

auto ProbeWindow::ShowNoActivate() -> Result<void> {
    if (window_ == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized, "probe window is not initialized",
                                 ErrorSubsystem::Platform);
    }
    if (!SDL_ShowWindow(window_)) {
        return Result<void>::Err(MakeSdlError("SDL_ShowWindow"));
    }
    auto native = NativeWindow();
    if (native.IsErr()) {
        return Result<void>::Err(std::move(native).TakeError());
    }
    if (!SetWindowPos(native.Unwrap(), HWND_TOP, 0, 0, 0, 0,
                      SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER)) {
        return Result<void>::Err(MakeWin32Error("SetWindowPos(show no-activate)", GetLastError()));
    }
    return Result<void>::Ok();
}

auto ProbeWindow::SetLogicalSize(PixelExtent extent) -> Result<void> {
    if (window_ == nullptr || !SDL_SetWindowSize(window_, static_cast<int>(extent.width),
                                                 static_cast<int>(extent.height))) {
        return Result<void>::Err(MakeSdlError("SDL_SetWindowSize"));
    }
    return Result<void>::Ok();
}

auto ProbeWindow::SetPosition(std::int32_t x, std::int32_t y) -> Result<void> {
    if (window_ == nullptr || !SDL_SetWindowPosition(window_, x, y)) {
        return Result<void>::Err(MakeSdlError("SDL_SetWindowPosition"));
    }
    return Result<void>::Ok();
}

auto ProbeWindow::Minimize() -> Result<void> {
    if (window_ == nullptr || !SDL_MinimizeWindow(window_)) {
        return Result<void>::Err(MakeSdlError("SDL_MinimizeWindow"));
    }
    return Result<void>::Ok();
}

auto ProbeWindow::Restore() -> Result<void> {
    if (window_ == nullptr || !SDL_RestoreWindow(window_)) {
        return Result<void>::Err(MakeSdlError("SDL_RestoreWindow"));
    }
    return Result<void>::Ok();
}

auto ProbeWindow::PixelSize() const -> Result<PixelExtent> {
    int width = 0;
    int height = 0;
    if (window_ == nullptr || !SDL_GetWindowSizeInPixels(window_, &width, &height)) {
        return Result<PixelExtent>::Err(MakeSdlError("SDL_GetWindowSizeInPixels"));
    }
    return CheckedExtent(width, height, "SDL_GetWindowSizeInPixels");
}

auto ProbeWindow::LogicalSize() const -> Result<PixelExtent> {
    int width = 0;
    int height = 0;
    if (window_ == nullptr || !SDL_GetWindowSize(window_, &width, &height)) {
        return Result<PixelExtent>::Err(MakeSdlError("SDL_GetWindowSize"));
    }
    return CheckedExtent(width, height, "SDL_GetWindowSize");
}

auto ProbeWindow::DisplayScale() const -> Result<float> {
    if (window_ == nullptr) {
        return Result<float>::Err(ErrorCode::NotInitialized, "probe window is not initialized",
                                  ErrorSubsystem::Platform);
    }
    const float scale = SDL_GetWindowDisplayScale(window_);
    if (scale <= 0.0F) {
        return Result<float>::Err(MakeSdlError("SDL_GetWindowDisplayScale"));
    }
    return Result<float>::Ok(scale);
}

auto ProbeWindow::NativeWindow() const -> Result<HWND> {
    if (window_ == nullptr) {
        return Result<HWND>::Err(ErrorCode::NotInitialized, "probe window is not initialized",
                                 ErrorSubsystem::Platform);
    }
    const SDL_PropertiesID properties = SDL_GetWindowProperties(window_);
    if (properties == 0) {
        return Result<HWND>::Err(MakeSdlError("SDL_GetWindowProperties"));
    }
    auto handle = static_cast<HWND>(
        SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    if (handle == nullptr) {
        return Result<HWND>::Err(ErrorCode::PlatformFailure,
                                 "SDL window does not expose a Win32 HWND",
                                 ErrorSubsystem::Platform);
    }
    return Result<HWND>::Ok(handle);
}

bool ProbeWindow::IsHidden() const noexcept {
    return window_ != nullptr && (SDL_GetWindowFlags(window_) & SDL_WINDOW_HIDDEN) != 0;
}

bool ProbeWindow::IsMinimized() const noexcept {
    return window_ != nullptr && (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) != 0;
}

void ProbeWindow::Destroy() noexcept {
    if (window_ != nullptr) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
}

auto QueryDisplayTopology() -> Result<std::vector<DisplaySnapshot>> {
    int count = 0;
    SDL_DisplayID* displays = SDL_GetDisplays(&count);
    if (displays == nullptr || count <= 0) {
        return Result<std::vector<DisplaySnapshot>>::Err(MakeSdlError("SDL_GetDisplays"));
    }
    std::vector<DisplaySnapshot> snapshots;
    snapshots.reserve(static_cast<std::size_t>(count));
    for (int index = 0; index < count; ++index) {
        SDL_Rect bounds{};
        if (!SDL_GetDisplayBounds(displays[index], &bounds)) {
            auto error = MakeSdlError("SDL_GetDisplayBounds");
            SDL_free(displays);
            return Result<std::vector<DisplaySnapshot>>::Err(std::move(error));
        }
        const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(displays[index]);
        if (mode == nullptr) {
            auto error = MakeSdlError("SDL_GetCurrentDisplayMode");
            SDL_free(displays);
            return Result<std::vector<DisplaySnapshot>>::Err(std::move(error));
        }
        const char* name = SDL_GetDisplayName(displays[index]);
        if (name == nullptr) {
            auto error = MakeSdlError("SDL_GetDisplayName");
            SDL_free(displays);
            return Result<std::vector<DisplaySnapshot>>::Err(std::move(error));
        }
        const float contentScale = SDL_GetDisplayContentScale(displays[index]);
        if (contentScale <= 0.0F) {
            auto error = MakeSdlError("SDL_GetDisplayContentScale");
            SDL_free(displays);
            return Result<std::vector<DisplaySnapshot>>::Err(std::move(error));
        }
        snapshots.push_back(DisplaySnapshot{
            .index = static_cast<std::uint32_t>(index),
            .nativeId = displays[index],
            .name = name,
            .x = bounds.x,
            .y = bounds.y,
            .width = bounds.w,
            .height = bounds.h,
            .contentScale = contentScale,
            .refreshRate = mode->refresh_rate,
        });
    }
    SDL_free(displays);
    return Result<std::vector<DisplaySnapshot>>::Ok(std::move(snapshots));
}

auto RecordDisplayTopology(ProbeEvidence& evidence, std::span<const DisplaySnapshot> displays)
    -> Result<void> {
    bool hasNegativeCoordinates = false;
    for (const DisplaySnapshot& display : displays) {
        hasNegativeCoordinates = hasNegativeCoordinates || display.x < 0 || display.y < 0;
        auto result = evidence.Record(
            "display.detected",
            {{"index", std::to_string(display.index)},
             {"nativeId", std::to_string(display.nativeId)},
             {"name", display.name},
             {"bounds", std::to_string(display.x) + "," + std::to_string(display.y) + "," +
                            std::to_string(display.width) + "," + std::to_string(display.height)},
             {"contentScale", std::to_string(display.contentScale)},
             {"refreshHz", std::to_string(display.refreshRate)}});
        if (result.IsErr()) {
            return result;
        }
    }
    return evidence.Record("display.topology",
                           {{"count", std::to_string(displays.size())},
                            {"hasNegativeCoordinates", ToString(hasNegativeCoordinates)},
                            {"crossMonitorExerciseAvailable", ToString(displays.size() >= 2)}});
}

auto CaptureWindowCenterPixel(HWND window) -> Result<CapturedPixel> {
    if (window == nullptr || !IsWindow(window)) {
        return Result<CapturedPixel>::Err(ErrorCode::InvalidData,
                                          "pixel capture requires a valid HWND",
                                          ErrorSubsystem::Platform);
    }
    RECT client{};
    if (!GetClientRect(window, &client)) {
        return Result<CapturedPixel>::Err(MakeWin32Error("GetClientRect", GetLastError()));
    }
    POINT center{.x = (client.right - client.left) / 2, .y = (client.bottom - client.top) / 2};
    if (!ClientToScreen(window, &center)) {
        return Result<CapturedPixel>::Err(MakeWin32Error("ClientToScreen", GetLastError()));
    }
    HDC desktop = GetDC(nullptr);
    if (desktop == nullptr) {
        return Result<CapturedPixel>::Err(MakeWin32Error("GetDC(desktop)", GetLastError()));
    }
    const COLORREF color = GetPixel(desktop, center.x, center.y);
    const int releaseResult = ReleaseDC(nullptr, desktop);
    if (color == CLR_INVALID) {
        return Result<CapturedPixel>::Err(MakeWin32Error("GetPixel", GetLastError()));
    }
    if (releaseResult == 0) {
        return Result<CapturedPixel>::Err(MakeWin32Error("ReleaseDC", GetLastError()));
    }
    return Result<CapturedPixel>::Ok(CapturedPixel{
        .red = GetRValue(color), .green = GetGValue(color), .blue = GetBValue(color)});
}

auto CaptureWindowClientBmp(HWND window, const std::filesystem::path& outputPath,
                            ProbeColor expected, std::uint8_t tolerance)
    -> Result<CapturedWindowFrame> {
    if (window == nullptr || !IsWindow(window) || !IsWindowVisible(window)) {
        return Result<CapturedWindowFrame>::Err(ErrorCode::InvalidState,
                                                "BMP capture requires a live visible window",
                                                ErrorSubsystem::Platform);
    }
    RECT client{};
    if (!GetClientRect(window, &client)) {
        return Result<CapturedWindowFrame>::Err(
            MakeWin32Error("GetClientRect(BMP capture)", GetLastError()));
    }
    const std::int32_t width = client.right - client.left;
    const std::int32_t height = client.bottom - client.top;
    if (width <= 0 || height <= 0) {
        return Result<CapturedWindowFrame>::Err(ErrorCode::InvalidState,
                                                "BMP capture client extent is non-positive",
                                                ErrorSubsystem::Platform);
    }
    POINT source{.x = client.left, .y = client.top};
    if (!ClientToScreen(window, &source)) {
        return Result<CapturedWindowFrame>::Err(
            MakeWin32Error("ClientToScreen(BMP capture)", GetLastError()));
    }
    const HRESULT flushResult = DwmFlush();
    if (FAILED(flushResult)) {
        return Result<CapturedWindowFrame>::Err(
            Error(ErrorCode::PlatformFailure,
                  "DwmFlush(BMP capture) failed with HRESULT " +
                      Hex(static_cast<std::int64_t>(flushResult)),
                  ErrorSubsystem::Platform,
                  NativeErrorCode{.domain = NativeErrorDomain::HResult,
                                  .value = static_cast<std::int64_t>(flushResult)}));
    }
    GdiCapture capture;
    auto initialize = capture.Initialize(width, height);
    if (initialize.IsErr()) {
        return Result<CapturedWindowFrame>::Err(std::move(initialize).TakeError());
    }
    auto captured = capture.Capture(source, width, height);
    if (captured.IsErr()) {
        return Result<CapturedWindowFrame>::Err(std::move(captured).TakeError());
    }
    auto written = WriteBitmap(outputPath, capture.Pixels(), width, height);
    if (written.IsErr()) {
        return Result<CapturedWindowFrame>::Err(std::move(written).TakeError());
    }

    const auto expectedByte = [](float channel) {
        return static_cast<std::uint8_t>(std::lround(std::clamp(channel, 0.0F, 1.0F) * 255.0F));
    };
    const CapturedPixel expectedPixel{.red = expectedByte(expected.red),
                                      .green = expectedByte(expected.green),
                                      .blue = expectedByte(expected.blue)};
    const auto channelMatches = [tolerance](std::uint8_t actual, std::uint8_t expectedValue) {
        return std::abs(static_cast<int>(actual) - static_cast<int>(expectedValue)) <= tolerance;
    };
    const std::uint64_t pixelCount =
        static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
    std::uint64_t matching = 0;
    for (std::uint64_t index = 0; index < pixelCount; ++index) {
        const auto* pixel = reinterpret_cast<const std::uint8_t*>(capture.Pixels() + index * 4ULL);
        if (channelMatches(pixel[2], expectedPixel.red) &&
            channelMatches(pixel[1], expectedPixel.green) &&
            channelMatches(pixel[0], expectedPixel.blue)) {
            ++matching;
        }
    }
    const std::uint64_t centerIndex =
        (static_cast<std::uint64_t>(height / 2) * static_cast<std::uint64_t>(width) +
         static_cast<std::uint64_t>(width / 2)) *
        4ULL;
    const auto* center = reinterpret_cast<const std::uint8_t*>(capture.Pixels() + centerIndex);
    return Result<CapturedWindowFrame>::Ok(CapturedWindowFrame{
        .extent = PixelExtent{.width = static_cast<std::uint32_t>(width),
                              .height = static_cast<std::uint32_t>(height)},
        .centerPixel = CapturedPixel{.red = center[2], .green = center[1], .blue = center[0]},
        .matchingPixelCount = matching,
        .totalPixelCount = pixelCount,
    });
}

auto PixelMatchesColor(CapturedPixel pixel, ProbeColor expected, std::uint8_t tolerance) noexcept
    -> bool {
    const auto expectedByte = [](float channel) {
        return static_cast<int>(std::lround(std::clamp(channel, 0.0F, 1.0F) * 255.0F));
    };
    return std::abs(static_cast<int>(pixel.red) - expectedByte(expected.red)) <= tolerance &&
           std::abs(static_cast<int>(pixel.green) - expectedByte(expected.green)) <= tolerance &&
           std::abs(static_cast<int>(pixel.blue) - expectedByte(expected.blue)) <= tolerance;
}

auto IsBlackOrWhite(CapturedPixel pixel, std::uint8_t tolerance) noexcept -> bool {
    const bool black =
        pixel.red <= tolerance && pixel.green <= tolerance && pixel.blue <= tolerance;
    const std::uint8_t whiteFloor = static_cast<std::uint8_t>(255U - tolerance);
    const bool white =
        pixel.red >= whiteFloor && pixel.green >= whiteFloor && pixel.blue >= whiteFloor;
    return black || white;
}

auto ProbeColorForTarget(std::uint32_t targetIndex, std::uint64_t frameIndex) noexcept
    -> ProbeColor {
    constexpr std::array<ProbeColor, 4> kColors = {
        ProbeColor{.red = 224.0F / 255.0F, .green = 64.0F / 255.0F, .blue = 16.0F / 255.0F},
        ProbeColor{.red = 16.0F / 255.0F, .green = 128.0F / 255.0F, .blue = 224.0F / 255.0F},
        ProbeColor{.red = 40.0F / 255.0F, .green = 184.0F / 255.0F, .blue = 96.0F / 255.0F},
        ProbeColor{.red = 168.0F / 255.0F, .green = 72.0F / 255.0F, .blue = 208.0F / 255.0F},
    };
    ProbeColor color = kColors[targetIndex % kColors.size()];
    const float modulation = static_cast<float>(frameIndex % 3U) * (2.0F / 255.0F);
    color.red = std::min(1.0F, color.red + modulation);
    return color;
}

auto ToString(PixelExtent extent) -> std::string {
    return std::to_string(extent.width) + "x" + std::to_string(extent.height);
}

auto ToString(std::chrono::nanoseconds duration) -> std::string {
    return std::to_string(duration.count()) + "ns";
}

auto ToString(bool value) -> std::string {
    return value ? "true" : "false";
}

auto Hex(std::int64_t value) -> std::string {
    std::ostringstream stream;
    stream << "0x" << std::uppercase << std::hex << static_cast<std::uint64_t>(value);
    return stream.str();
}

} // namespace duct::multi_window_probe
