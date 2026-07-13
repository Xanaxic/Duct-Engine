#include "file_manager.h"

#include <system_error>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
// clang-format off: shellapi.h requires declarations provided by windows.h.
#include <windows.h>
#include <shellapi.h>
// clang-format on
#endif

namespace duct::platform {

auto RevealPathInFileManager(const std::filesystem::path& path) -> Result<void> {
    if (path.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath, "Reveal path must not be empty",
                                 duct::ErrorSubsystem::Platform);
    }

    std::error_code ec;
    const auto exists = std::filesystem::exists(path, ec);
    if (ec || !exists) {
        return Result<void>::Err(ErrorCode::FileNotFound,
                                 "Reveal path does not exist: " + path.string(),
                                 duct::ErrorSubsystem::Platform);
    }

#if defined(_WIN32)
    auto status = std::filesystem::status(path, ec);
    if (ec) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Reveal path status failed: " + path.string(),
                                 duct::ErrorSubsystem::Platform);
    }

    HINSTANCE result = nullptr;
    if (std::filesystem::is_directory(status)) {
        result = ShellExecuteW(nullptr, L"open", path.wstring().c_str(), nullptr, nullptr,
                               SW_SHOWNORMAL);
    } else {
        const std::wstring args = L"/select,\"" + path.wstring() + L"\"";
        result =
            ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
    }

    if (reinterpret_cast<INT_PTR>(result) <= 32) {
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 "ShellExecuteW failed to reveal path: " + path.string(),
                                 duct::ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
#else
    return Result<void>::Err(ErrorCode::InvalidData,
                             "RevealPathInFileManager is unsupported by this platform backend",
                             duct::ErrorSubsystem::Platform);
#endif
}

} // namespace duct::platform
