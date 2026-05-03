#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

namespace duct::core {

struct AssetId {
    std::uint64_t hi = 0;
    std::uint64_t lo = 0;

    static constexpr auto Null() noexcept -> AssetId { return {}; }
    [[nodiscard]] constexpr bool IsNull() const noexcept { return hi == 0 && lo == 0; }
    bool operator==(const AssetId&) const = default;
};

struct AssetIdHash {
    std::size_t operator()(const AssetId& id) const noexcept {
        auto seed = std::hash<std::uint64_t>{}(id.hi);
        seed ^= std::hash<std::uint64_t>{}(id.lo) + 0x9e3779b97f4a7c15ULL + (seed << 6U) +
                (seed >> 2U);
        return seed;
    }
};

} // namespace duct::core
