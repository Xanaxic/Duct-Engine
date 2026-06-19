#include "editor_scene_file_io.h"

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

namespace duct::editor {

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
                                       const std::filesystem::path& path) -> Result<void> {
#if defined(_WIN32)
    if (!MoveFileExW(tempPath.c_str(), path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ec(static_cast<int>(GetLastError()), std::system_category());
        RemoveTempFileBestEffort(tempPath);
        return Result<void>::Err(ErrorCode::Unknown, "WriteBinaryFileAtomic replace: " +
                                                         path.string() + ": " + ec.message());
    }
    return Result<void>::Ok();
#else
    std::error_code ec;
    std::filesystem::rename(tempPath, path, ec);
    if (ec) {
        RemoveTempFileBestEffort(tempPath);
        return Result<void>::Err(ErrorCode::Unknown, "WriteBinaryFileAtomic replace: " +
                                                         path.string() + ": " + ec.message());
    }
    return Result<void>::Ok();
#endif
}

} // namespace

auto WriteBinaryFileAtomic(const std::filesystem::path& path, std::span<const std::byte> bytes)
    -> Result<void> {
    if (auto parent = path.parent_path(); !parent.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(parent, ec);
        // create_directories returns false when the directory already exists;
        // only error_code indicates a real failure.
        if (ec) {
            return Result<void>::Err(ErrorCode::InvalidPath,
                                     "WriteBinaryFileAtomic mkdir: " + parent.string() + ": " +
                                         ec.message());
        }
    }

    const auto tempPath = MakeAtomicTempPath(path);
    std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
    if (!out) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "WriteBinaryFileAtomic open temp: " + tempPath.string());
    }

    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    out.flush();
    if (!out.good()) {
        RemoveTempFileBestEffort(tempPath);
        return Result<void>::Err(ErrorCode::Unknown,
                                 "WriteBinaryFileAtomic write temp: " + tempPath.string());
    }

    out.close();
    if (!out.good()) {
        RemoveTempFileBestEffort(tempPath);
        return Result<void>::Err(ErrorCode::Unknown,
                                 "WriteBinaryFileAtomic close temp: " + tempPath.string());
    }

    // Scene files are persistent user data: this is an atomic-replace
    // guarantee, not a crash-durability guarantee. Power-loss hardening needs
    // explicit file and directory sync rules per platform.
    if (auto replaced = ReplaceWithTempFile(tempPath, path); replaced.IsErr()) {
        return replaced;
    }

    return Result<void>::Ok();
}

} // namespace duct::editor
