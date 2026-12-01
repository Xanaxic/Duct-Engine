#pragma once

#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>

namespace duct::core {

struct Guid {
    std::uint64_t hi = 0;
    std::uint64_t lo = 0;

    static constexpr auto Null() noexcept -> Guid { return {}; }
    [[nodiscard]] constexpr bool IsNull() const noexcept { return hi == 0 && lo == 0; }
    bool operator==(const Guid&) const = default;
};

struct GuidHash {
    std::size_t operator()(Guid id) const noexcept {
        auto seed = std::hash<std::uint64_t>{}(id.hi);
        seed ^=
            std::hash<std::uint64_t>{}(id.lo) + 0x9e3779b97f4a7c15ULL + (seed << 6U) + (seed >> 2U);
        return seed;
    }
};

[[nodiscard]] auto GenerateGuidV4() -> Guid;
[[nodiscard]] auto ParseGuid(std::string_view text) -> Result<Guid>;
inline constexpr std::size_t kGuidTextSize = 36;
void WriteGuid(Guid id, std::span<char, kGuidTextSize> text) noexcept;
[[nodiscard]] auto FormatGuid(Guid id) -> std::string;

} // namespace duct::core
