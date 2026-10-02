#pragma once

#include "engine/core/error/result.h"

#include <cstddef>
#include <filesystem>
#include <span>
#include <string_view>

namespace duct::io {

/// Exclusively create a sibling temp file, write and flush its data, then replace the target.
/// The previous target survives write/flush/close failures. Directory entries are not synced;
/// this is not a complete power-loss durability guarantee.
[[nodiscard]] auto WriteBinaryFileAtomic(const std::filesystem::path& path,
                                         std::span<const std::byte> bytes,
                                         std::string_view context = "WriteBinaryFileAtomic")
    -> Result<void>;

[[nodiscard]] auto WriteTextFileAtomic(const std::filesystem::path& path, std::string_view text,
                                       std::string_view context = "WriteTextFileAtomic")
    -> Result<void>;

} // namespace duct::io
