#include "engine/core/io/atomic_file.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <limits>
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
#include <unistd.h>
#endif

namespace duct::io {

namespace {

[[nodiscard]] auto ProcessId() -> std::uint64_t {
#if defined(_WIN32)
    return static_cast<std::uint64_t>(GetCurrentProcessId());
#else
    return static_cast<std::uint64_t>(getpid());
#endif
}

[[nodiscard]] auto MakeAtomicTempPath(const std::filesystem::path& path) -> std::filesystem::path {
    static std::atomic_uint64_t counter{1};

    auto tempPath = path;
    tempPath += ".tmp-" + std::to_string(ProcessId()) + "-" +
                std::to_string(counter.fetch_add(1, std::memory_order_relaxed));
    return tempPath;
}

// Retries tolerate stale files from earlier processes whose PID has been reused.
constexpr std::uint32_t kMaxTempCreateAttempts = 64;

#if defined(_WIN32)
using FileHandle = HANDLE;
constexpr auto kNativeDomain = NativeErrorDomain::Win32;
#else
using FileHandle = int;
constexpr auto kNativeDomain = NativeErrorDomain::Errno;
#endif

[[nodiscard]] auto FileError(ErrorCode code, std::string_view context, std::string_view operation,
                             const std::filesystem::path& path, int native) -> Error {
#if defined(_WIN32)
    const std::error_code ec(native, std::system_category());
#else
    const std::error_code ec(native, std::generic_category());
#endif
    return Error(code,
                 std::string(context) + " " + std::string(operation) + ": " + path.string() + ": " +
                     ec.message(),
                 ErrorSubsystem::IO, NativeErrorCode{kNativeDomain, native});
}

[[nodiscard]] auto WriteBytes(FileHandle file, std::span<const std::byte> bytes,
                              const std::filesystem::path& path, std::string_view context)
    -> Result<void> {
    while (!bytes.empty()) {
#if defined(_WIN32)
        const auto count = static_cast<DWORD>(
            std::min(bytes.size(), static_cast<std::size_t>(std::numeric_limits<DWORD>::max())));
        DWORD written = 0;
        if (!WriteFile(file, bytes.data(), count, &written, nullptr)) {
            return Result<void>::Err(FileError(ErrorCode::PlatformFailure, context, "write temp",
                                               path, static_cast<int>(GetLastError())));
        }
#else
        const auto count =
            std::min(bytes.size(), static_cast<std::size_t>(std::numeric_limits<ssize_t>::max()));
        const auto written = write(file, bytes.data(), count);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return Result<void>::Err(
                FileError(ErrorCode::PlatformFailure, context, "write temp", path, errno));
        }
#endif
        if (written == 0) {
            return Result<void>::Err(ErrorCode::PlatformFailure,
                                     std::string(context) +
                                         " write temp made no progress: " + path.string(),
                                     ErrorSubsystem::IO);
        }
        bytes = bytes.subspan(static_cast<std::size_t>(written));
    }
    return Result<void>::Ok();
}

auto Flush(FileHandle file, const std::filesystem::path& path, std::string_view context)
    -> Result<void> {
#if defined(_WIN32)
    if (!FlushFileBuffers(file)) {
        return Result<void>::Err(FileError(ErrorCode::PlatformFailure, context, "flush temp", path,
                                           static_cast<int>(GetLastError())));
    }
#else
    int flushed;
    do {
        flushed = fsync(file);
    } while (flushed != 0 && errno == EINTR);
    if (flushed != 0) {
        return Result<void>::Err(
            FileError(ErrorCode::PlatformFailure, context, "flush temp", path, errno));
    }
#endif
    return Result<void>::Ok();
}

[[nodiscard]] auto ReplaceWithTempFile(const std::filesystem::path& tempPath,
                                       const std::filesystem::path& path, std::string_view context)
    -> Result<void> {
#if defined(_WIN32)
    if (!MoveFileExW(tempPath.c_str(), path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return Result<void>::Err(FileError(ErrorCode::PlatformFailure, context, "replace", path,
                                           static_cast<int>(GetLastError())));
    }
#else
    if (rename(tempPath.c_str(), path.c_str()) != 0) {
        return Result<void>::Err(
            FileError(ErrorCode::PlatformFailure, context, "replace", path, errno));
    }
#endif
    return Result<void>::Ok();
}

template <typename Write>
auto WriteAtomic(const std::filesystem::path& path, std::string_view context, const Write& write)
    -> Result<void> {
    if (path.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 std::string(context) + ": path must not be empty",
                                 duct::ErrorSubsystem::IO);
    }

    if (auto parent = path.parent_path(); !parent.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            return Result<void>::Err(ErrorCode::InvalidPath,
                                     std::string(context) + " mkdir: " + parent.string() + ": " +
                                         ec.message(),
                                     duct::ErrorSubsystem::IO);
        }
    }

    std::filesystem::path tempPath;
#if defined(_WIN32)
    FileHandle file = INVALID_HANDLE_VALUE;
#else
    FileHandle file = -1;
#endif
    for (std::uint32_t attempt = 0; attempt < kMaxTempCreateAttempts; ++attempt) {
        tempPath = MakeAtomicTempPath(path);
#if defined(_WIN32)
        file = CreateFileW(tempPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            break;
        }
        const auto native = static_cast<int>(GetLastError());
        const bool exists = native == ERROR_FILE_EXISTS || native == ERROR_ALREADY_EXISTS;
#else
        file = open(tempPath.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
        if (file >= 0) {
            break;
        }
        const auto native = errno;
        const bool exists = native == EEXIST;
#endif
        if (!exists) {
            return Result<void>::Err(
                FileError(ErrorCode::PermissionDenied, context, "open temp", tempPath, native));
        }
        if (attempt + 1 == kMaxTempCreateAttempts) {
            return Result<void>::Err(FileError(ErrorCode::PlatformFailure, context,
                                               "temp name retries exhausted", tempPath, native));
        }
    }

    // Always close the owned handle, even when writing or flushing fails. Replacement only
    // happens after both operations succeed; collisions were never opened and are not ours.
    auto result = write(file, tempPath);
    if (result.IsOk())
        result = Flush(file, tempPath, context);
#if defined(_WIN32)
    const bool closed = CloseHandle(file) != 0;
    const auto closeError = static_cast<int>(GetLastError());
#else
    // On Linux close releases the descriptor even on EINTR; retrying can close a reused fd.
    const bool closed = close(file) == 0;
    const auto closeError = errno;
#endif
    if (!closed) {
        auto error =
            FileError(ErrorCode::PlatformFailure, context, "close temp", tempPath, closeError);
        result = Result<void>::Err(result.IsErr()
                                       ? std::move(result).TakeError().WithRelated(std::move(error))
                                       : std::move(error));
    }
    if (result.IsOk()) {
        result = ReplaceWithTempFile(tempPath, path, context);
    }
    if (result.IsErr()) {
        std::error_code ec;
        std::filesystem::remove(tempPath, ec);
        if (ec) {
            result = Result<void>::Err(std::move(result).TakeError().WithRelated(FileError(
                ErrorCode::PlatformFailure, context, "remove temp", tempPath, ec.value())));
        }
    }
    return result;
}

} // namespace

auto WriteBinaryFileAtomic(const std::filesystem::path& path, std::span<const std::byte> bytes,
                           std::string_view context) -> Result<void> {
    return WriteAtomic(path, context, [&](FileHandle file, const auto& tempPath) {
        return WriteBytes(file, bytes, tempPath, context);
    });
}

auto WriteBinaryStreamAtomic(const std::filesystem::path& path,
                             const std::function<Result<std::size_t>(std::span<std::byte>)>& read,
                             std::string_view context, std::span<std::byte> scratch)
    -> Result<void> {
    const auto write = [&](std::span<std::byte> buffer) {
        return WriteAtomic(
            path, context, [&](FileHandle file, const auto& tempPath) -> Result<void> {
                for (;;) {
                    DUCT_TRY_ASSIGN(auto count, read(buffer));
                    DUCT_ASSERT(count <= buffer.size(),
                                "Atomic stream reader exceeded its borrowed buffer");
                    if (count == 0)
                        return Result<void>::Ok();
                    DUCT_TRY(WriteBytes(file, buffer.first(count), tempPath, context));
                }
            });
    };
    if (!scratch.empty())
        return write(scratch);
    std::array<std::byte, 64 * 1024> buffer;
    return write(buffer);
}

auto WriteTextFileAtomic(const std::filesystem::path& path, std::string_view text,
                         std::string_view context) -> Result<void> {
    const auto bytes =
        std::span<const std::byte>{reinterpret_cast<const std::byte*>(text.data()), text.size()};
    return WriteBinaryFileAtomic(path, bytes, context);
}

} // namespace duct::io
