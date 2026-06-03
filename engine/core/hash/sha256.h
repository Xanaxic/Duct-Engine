#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>

#include "engine/core/error/result.h"

namespace duct::core {

struct Sha256Digest {
    std::array<std::byte, 32> bytes{};

    bool operator==(const Sha256Digest&) const = default;
};

[[nodiscard]] auto Sha256(std::span<const std::byte> bytes) -> Sha256Digest;
[[nodiscard]] auto FormatSha256Hex(const Sha256Digest& digest) -> std::string;
[[nodiscard]] auto ParseSha256Hex(std::string_view text) -> Result<Sha256Digest>;

} // namespace duct::core
