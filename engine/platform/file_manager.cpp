#include "file_manager.h"

#include <system_error>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace duct::platform {

auto RevealPathInFileManager(const std::filesystem::path& path) -> Result<void> {
    if (path.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath, "Reveal path must not be empty");
    }

    std::error_code ec;
    const auto exists = std::filesystem::exists(path, ec);
    if (ec || !exists) {
        return Result<void>::Err(ErrorCode::FileNotFound,
                                 "Reveal path does not exist: " + path.string());
    }

#if defined(_WIN32)
    auto status = std::filesystem::status(path, ec);
    if (ec) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Reveal path status failed: " + path.string());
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
                                 "ShellExecuteW failed to reveal path: " + path.string());
    }
    return Result<void>::Ok();
#else
    return Result<void>::Err(
        ErrorCode::InvalidData,
        "RevealPathInFileManager is unsupported by this platform backend");
#endif
}

} // namespace duct::platform
