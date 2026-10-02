#pragma once

#include "engine/core/error/result.h"

#include <cstddef>
#include <filesystem>
#include <limits>
#include <span>
#include <vector>

namespace duct::editor {

// Match the existing single-file reference scan budget; shared by open, startup and scanning.
inline constexpr std::size_t kMaxSceneFileBytes = 512U * 1024U * 1024U;

/// Atomically replace `path` with `bytes`, creating missing parent directories.
///
/// This protects the previous target from ordinary write/flush/close failures
/// by replacing it only after the temp file data is flushed with fsync/FlushFileBuffers.
/// Directory entries are not synced; this is not a complete power-loss durability guarantee.
///
/// Error contract:
///   - parent directory creation fails  -> Err(InvalidPath)
///   - temp file cannot be opened       -> Err(PermissionDenied)
///   - write/flush/close fails          -> Err(PlatformFailure)
///   - atomic replacement fails         -> Err(PlatformFailure)
[[nodiscard]] auto WriteBinaryFileAtomic(const std::filesystem::path& path,
                                         std::span<const std::byte> bytes) -> Result<void>;

/// Read an entire binary file into memory, checking maxBytes before allocation.
///
/// Error contract:
///   - empty path                      -> Err(InvalidPath)
///   - file cannot be opened          -> Err(PermissionDenied)
///   - file size cannot be determined -> Err(PlatformFailure)
///   - file exceeds maxBytes or addressable size -> Err(InvalidData)
///   - read fails                     -> Err(PlatformFailure)
[[nodiscard]] auto ReadBinaryFile(const std::filesystem::path& path,
                                  std::size_t maxBytes = std::numeric_limits<std::size_t>::max())
    -> Result<std::vector<std::byte>>;

} // namespace duct::editor
