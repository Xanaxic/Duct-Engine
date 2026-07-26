#include "probe_options.h"

#include "engine/core/error/error_code.h"

#include <Windows.h>

#include <charconv>
#include <cstdio>
#include <limits>
#include <string_view>

namespace duct::startup_handoff_probe {

namespace {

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
    const int required =
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
                            static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (required <= 0) {
        return Result<std::string>::Err(
            ErrorCode::InvalidData, "probe argument is not valid Unicode", ErrorSubsystem::Tooling);
    }
    std::string result(static_cast<std::size_t>(required), '\0');
    const int written = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
                                            static_cast<int>(text.size()), result.data(), required,
                                            nullptr, nullptr);
    if (written != required) {
        return Result<std::string>::Err(ErrorCode::PlatformFailure,
                                        "WideCharToMultiByte returned an inconsistent length",
                                        ErrorSubsystem::Platform);
    }
    return Result<std::string>::Ok(std::move(result));
}

[[nodiscard]] auto ParseDuration(std::wstring_view text) -> Result<std::chrono::milliseconds> {
    auto utf8 = WideToUtf8(text);
    if (utf8.IsErr()) {
        return Result<std::chrono::milliseconds>::Err(std::move(utf8).TakeError());
    }

    std::uint64_t milliseconds = 0;
    const std::string& value = utf8.Unwrap();
    const auto parseResult =
        std::from_chars(value.data(), value.data() + value.size(), milliseconds);
    if (parseResult.ec != std::errc{} || parseResult.ptr != value.data() + value.size() ||
        milliseconds > static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max())) {
        return Result<std::chrono::milliseconds>::Err(
            ErrorCode::InvalidData, "--observation-ms must be an integer in [0, 2147483647]",
            ErrorSubsystem::Tooling);
    }
    return Result<std::chrono::milliseconds>::Ok(
        std::chrono::milliseconds{static_cast<std::int64_t>(milliseconds)});
}

} // namespace

auto ParseProbeOptions(int argc, wchar_t** argv) -> Result<ProbeOptions> {
    auto executableDirectory = ExecutableDirectory();
    if (executableDirectory.IsErr()) {
        return Result<ProbeOptions>::Err(std::move(executableDirectory).TakeError());
    }

    ProbeOptions options;
    options.backgroundPath = executableDirectory.Unwrap() / L"assets" / L"startup_background.jpg";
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

        if (argument == L"--mode") {
            auto value = requireValue(argument);
            if (value.IsErr()) {
                return Result<ProbeOptions>::Err(std::move(value).TakeError());
            }
            if (value.Unwrap() == L"window-only") {
                options.mode = ProbeMode::WindowOnly;
            } else if (value.Unwrap() == L"vulkan") {
                options.mode = ProbeMode::Vulkan;
            } else if (value.Unwrap() == L"d3d12") {
                options.mode = ProbeMode::D3D12;
            } else {
                return Result<ProbeOptions>::Err(ErrorCode::InvalidData,
                                                 "--mode must be window-only, vulkan, or d3d12",
                                                 ErrorSubsystem::Tooling);
            }
        } else if (argument == L"--background") {
            auto value = requireValue(argument);
            if (value.IsErr()) {
                return Result<ProbeOptions>::Err(std::move(value).TakeError());
            }
            options.backgroundPath = std::filesystem::path{value.Unwrap()};
        } else if (argument == L"--output") {
            auto value = requireValue(argument);
            if (value.IsErr()) {
                return Result<ProbeOptions>::Err(std::move(value).TakeError());
            }
            options.outputDirectory = std::filesystem::path{value.Unwrap()};
        } else if (argument == L"--run-id") {
            auto value = requireValue(argument);
            if (value.IsErr()) {
                return Result<ProbeOptions>::Err(std::move(value).TakeError());
            }
            auto runId = WideToUtf8(value.Unwrap());
            if (runId.IsErr()) {
                return Result<ProbeOptions>::Err(std::move(runId).TakeError());
            }
            if (runId.Unwrap().empty()) {
                return Result<ProbeOptions>::Err(
                    ErrorCode::InvalidData, "--run-id must not be empty", ErrorSubsystem::Tooling);
            }
            options.runId = std::move(runId).Unwrap();
        } else if (argument == L"--observation-ms") {
            auto value = requireValue(argument);
            if (value.IsErr()) {
                return Result<ProbeOptions>::Err(std::move(value).TakeError());
            }
            auto duration = ParseDuration(value.Unwrap());
            if (duration.IsErr()) {
                return Result<ProbeOptions>::Err(std::move(duration).TakeError());
            }
            options.observationDuration = duration.Unwrap();
        } else if (argument == L"--reveal-mechanism") {
            auto value = requireValue(argument);
            if (value.IsErr()) {
                return Result<ProbeOptions>::Err(std::move(value).TakeError());
            }
            if (value.Unwrap() == L"sdl-hidden") {
                options.revealMechanism = DeferredRevealMechanism::SdlHidden;
            } else if (value.Unwrap() == L"dwm-cloak") {
                options.revealMechanism = DeferredRevealMechanism::DwmCloak;
            } else if (value.Unwrap() == L"offscreen-visible") {
                options.revealMechanism = DeferredRevealMechanism::OffscreenVisible;
            } else if (value.Unwrap() == L"layered-alpha") {
                options.revealMechanism = DeferredRevealMechanism::LayeredAlpha;
            } else {
                return Result<ProbeOptions>::Err(
                    ErrorCode::InvalidData,
                    "--reveal-mechanism must be sdl-hidden, dwm-cloak, offscreen-visible, or "
                    "layered-alpha",
                    ErrorSubsystem::Tooling);
            }
        } else if (argument == L"--no-validation") {
            options.enableValidation = false;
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

    return Result<ProbeOptions>::Ok(std::move(options));
}

auto ProbeModeName(ProbeMode mode) noexcept -> const char* {
    switch (mode) {
    case ProbeMode::WindowOnly:
        return "window-only";
    case ProbeMode::Vulkan:
        return "vulkan";
    case ProbeMode::D3D12:
        return "d3d12";
    }
    return "unknown";
}

auto DeferredRevealMechanismName(DeferredRevealMechanism mechanism) noexcept -> const char* {
    switch (mechanism) {
    case DeferredRevealMechanism::SdlHidden:
        return "sdl-hidden";
    case DeferredRevealMechanism::DwmCloak:
        return "dwm-cloak";
    case DeferredRevealMechanism::OffscreenVisible:
        return "offscreen-visible";
    case DeferredRevealMechanism::LayeredAlpha:
        return "layered-alpha";
    }
    return "unknown";
}

void PrintProbeUsage() {
    std::fputs("usage: startup_handoff_probe [--mode window-only|vulkan|d3d12] "
               "[--background <path>] [--output <directory>] [--run-id <id>] "
               "[--observation-ms <milliseconds>] "
               "[--reveal-mechanism sdl-hidden|dwm-cloak|offscreen-visible|layered-alpha] "
               "[--no-validation]\n",
               stderr);
}

} // namespace duct::startup_handoff_probe
