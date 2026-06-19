#pragma once

#include "engine/core/error/result.h"

#include <cstddef>
#include <filesystem>
#include <span>

namespace duct::editor {

/// Write `bytes` to `path`, creating missing parent directories.
///
/// Error contract:
///   - parent directory creation fails -> Err(InvalidPath)
///   - file cannot be opened           -> Err(InvalidPath)
///   - write/flush/close fails         -> Err(Unknown)
[[nodiscard]] auto WriteBinaryFile(const std::filesystem::path& path,
                                   std::span<const std::byte> bytes) -> Result<void>;

} // namespace duct::editor
