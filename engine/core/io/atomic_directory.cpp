#include "engine/core/io/atomic_directory.h"

#include "engine/core/error/error_code.h"

#include <cerrno>
#include <cstdint>
#include <string>
#include <system_error>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <linux/fs.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace duct::io {

namespace {

[[nodiscard]] auto MakeRenameError(ErrorCode code, std::string message, NativeErrorCode nativeCode)
    -> Result<void> {
    return Result<void>::Err(Error(code, std::move(message), ErrorSubsystem::IO, nativeCode));
}

[[nodiscard]] auto ValidateRenamePaths(const std::filesystem::path& source,
                                       const std::filesystem::path& target) -> Result<void> {
    if (source.empty() || target.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "RenameDirectoryNoReplace: paths must not be empty",
                                 ErrorSubsystem::IO);
    }

    std::error_code ec;
    const auto sourceStatus = std::filesystem::status(source, ec);
    if (ec || !std::filesystem::is_directory(sourceStatus)) {
        return Result<void>::Err(
            ErrorCode::FileNotFound,
            "RenameDirectoryNoReplace: source must be an existing directory: " + source.string(),
            ErrorSubsystem::IO);
    }

    ec.clear();
    const auto targetStatus = std::filesystem::symlink_status(target, ec);
    if (!ec && std::filesystem::exists(targetStatus)) {
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "RenameDirectoryNoReplace: target already exists: " +
                                     target.string(),
                                 ErrorSubsystem::IO);
    }
    return Result<void>::Ok();
}

} // namespace

auto RenameDirectoryNoReplace(const std::filesystem::path& source,
                              const std::filesystem::path& target) -> Result<void> {
    auto valid = ValidateRenamePaths(source, target);
    if (valid.IsErr()) {
        return valid;
    }

#if defined(_WIN32)
    if (MoveFileExW(source.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH) != 0) {
        return Result<void>::Ok();
    }

    const auto native = static_cast<std::int64_t>(GetLastError());
    const std::error_code ec(static_cast<int>(native), std::system_category());
    const auto code = native == ERROR_ALREADY_EXISTS || native == ERROR_FILE_EXISTS
                          ? ErrorCode::AlreadyExists
                      : native == ERROR_ACCESS_DENIED || native == ERROR_SHARING_VIOLATION
                          ? ErrorCode::PermissionDenied
                          : ErrorCode::PlatformFailure;
    return MakeRenameError(code,
                           "RenameDirectoryNoReplace: cannot commit " + source.string() + " to " +
                               target.string() + ": " + ec.message(),
                           NativeErrorCode{NativeErrorDomain::Win32, native});
#else
#if defined(SYS_renameat2)
    if (syscall(SYS_renameat2, AT_FDCWD, source.c_str(), AT_FDCWD, target.c_str(),
                RENAME_NOREPLACE) == 0) {
        return Result<void>::Ok();
    }

    const auto native = static_cast<std::int64_t>(errno);
    const std::error_code ec(static_cast<int>(native), std::generic_category());
    const auto code = native == EEXIST                      ? ErrorCode::AlreadyExists
                      : native == EACCES || native == EPERM ? ErrorCode::PermissionDenied
                                                            : ErrorCode::PlatformFailure;
    return MakeRenameError(code,
                           "RenameDirectoryNoReplace: cannot commit " + source.string() + " to " +
                               target.string() + ": " + ec.message(),
                           NativeErrorCode{NativeErrorDomain::Errno, native});
#else
    return Result<void>::Err(
        ErrorCode::BackendFailure,
        "RenameDirectoryNoReplace: atomic no-replace rename is unavailable on this platform",
        ErrorSubsystem::IO);
#endif
#endif
}

} // namespace duct::io
