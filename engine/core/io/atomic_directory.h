#pragma once

#include "engine/core/error/result.h"

#include <filesystem>

namespace duct::io {

/// Atomically rename a directory without replacing an existing target.
/// Source and target must reside on the same filesystem. If target already
/// exists, both directories remain unchanged and AlreadyExists is returned.
[[nodiscard]] auto RenameDirectoryNoReplace(const std::filesystem::path& source,
                                            const std::filesystem::path& target) -> Result<void>;

} // namespace duct::io
