#pragma once

#include "engine/core/error/result.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace duct::io {

/// Convert validated UTF-8 path text into the platform-native filesystem path representation.
[[nodiscard]] auto PathFromUtf8(std::string_view utf8Path) -> Result<std::filesystem::path>;

/// Convert a native filesystem path to validated UTF-8 using native separators.
[[nodiscard]] auto PathToUtf8(const std::filesystem::path& path) -> Result<std::string>;

/// Convert a native filesystem path to validated UTF-8 using forward separators for persistence.
[[nodiscard]] auto PathToGenericUtf8(const std::filesystem::path& path) -> Result<std::string>;

} // namespace duct::io
