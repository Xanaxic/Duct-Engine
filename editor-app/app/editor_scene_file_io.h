#pragma once

#include "engine/core/error/result.h"

#include <cstddef>
#include <filesystem>
#include <span>

namespace duct::editor {

/// Atomically replace `path` with `bytes`, creating missing parent directories.
///
/// This protects the previous target from ordinary write/flush/close failures
/// by replacing it only after the temp file is complete. It is not a
/// crash-durability contract; that requires a future fsync/FlushFileBuffers and
/// directory sync policy.
///
/// Error contract:
///   - parent directory creation fails  -> Err(InvalidPath)
///   - temp file cannot be opened       -> Err(PermissionDenied)
///   - write/flush/close fails          -> Err(Unknown)
///   - atomic replacement fails         -> Err(Unknown)
[[nodiscard]] auto WriteBinaryFileAtomic(const std::filesystem::path& path,
                                         std::span<const std::byte> bytes) -> Result<void>;

} // namespace duct::editor
