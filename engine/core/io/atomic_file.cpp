#include "engine/core/io/atomic_file.h"

#include "engine/core/error/error_code.h"

#include <atomic>
#include <cstdint>
#include <fstream>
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

void RemoveTempFileBestEffort(const std::filesystem::path& tempPath) {
    std::error_code ec;
    std::filesystem::remove(tempPath, ec);
}

[[nodiscard]] auto ReplaceWithTempFile(const std::filesystem::path& tempPath,
                                       const std::filesystem::path& path, std::string_view context)
    -> Result<void> {
#if defined(_WIN32)
    if (!MoveFileExW(tempPath.c_str(), path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const std::error_code ec(static_cast<int>(GetLastError()), std::system_category());
        RemoveTempFileBestEffort(tempPath);
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string(context) + " replace: " + path.string() + ": " +
                                     ec.message(),
                                 duct::ErrorSubsystem::IO);
    }
    return Result<void>::Ok();
#else
    std::error_code ec;
    std::filesystem::rename(tempPath, path, ec);
    if (ec) {
        RemoveTempFileBestEffort(tempPath);
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string(context) + " replace: " + path.string() + ": " +
                                     ec.message(),
                                 duct::ErrorSubsystem::IO);
    }
    return Result<void>::Ok();
#endif
}

} // namespace

auto WriteBinaryFileAtomic(const std::filesystem::path& path, std::span<const std::byte> bytes,
                           std::string_view context) -> Result<void> {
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

    const auto tempPath = MakeAtomicTempPath(path);
    std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
    if (!out) {
        return Result<void>::Err(ErrorCode::PermissionDenied,
                                 std::string(context) + " open temp: " + tempPath.string(),
                                 duct::ErrorSubsystem::IO);
    }

    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    out.flush();
    if (!out.good()) {
        RemoveTempFileBestEffort(tempPath);
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string(context) + " write temp: " + tempPath.string(),
                                 duct::ErrorSubsystem::IO);
    }

    out.close();
    if (!out.good()) {
        RemoveTempFileBestEffort(tempPath);
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 std::string(context) + " close temp: " + tempPath.string(),
                                 duct::ErrorSubsystem::IO);
    }

    return ReplaceWithTempFile(tempPath, path, context);
}

auto WriteTextFileAtomic(const std::filesystem::path& path, std::string_view text,
                         std::string_view context) -> Result<void> {
    const auto bytes =
        std::span<const std::byte>{reinterpret_cast<const std::byte*>(text.data()), text.size()};
    return WriteBinaryFileAtomic(path, bytes, context);
}

} // namespace duct::io
