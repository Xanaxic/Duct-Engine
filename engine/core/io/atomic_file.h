#pragma once

#include "engine/core/error/result.h"

#include <cstddef>
#include <filesystem>
#include <functional>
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

/// Fill each borrowed buffer with up to its capacity; return zero at EOF.
/// Reader errors preserve the previous target, using the same temp/flush/replace contract.
[[nodiscard]] auto
WriteBinaryStreamAtomic(const std::filesystem::path& path,
                        const std::function<Result<std::size_t>(std::span<std::byte>)>& read,
                        std::string_view context = "WriteBinaryStreamAtomic",
                        std::span<std::byte> scratch = {}) -> Result<void>;

} // namespace duct::io
