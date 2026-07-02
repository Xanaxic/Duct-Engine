#pragma once

#include "engine/core/error/result.h"

#include <filesystem>

namespace duct::platform {

// Ask the OS file manager to reveal a file or open a directory. This is a product-facing
// platform capability: unsupported backends return Err instead of silently doing nothing.
[[nodiscard]] auto RevealPathInFileManager(const std::filesystem::path& path) -> Result<void>;

} // namespace duct::platform
