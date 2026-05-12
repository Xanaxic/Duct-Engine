#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

namespace duct::ecs {

struct EntityHandle {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    static constexpr auto Null() noexcept -> EntityHandle { return {}; }
    [[nodiscard]] constexpr bool IsNull() const noexcept { return index == 0 && generation == 0; }
    bool operator==(const EntityHandle&) const = default;
    bool operator!=(const EntityHandle&) const = default;

    struct Hash {
        std::size_t operator()(EntityHandle h) const noexcept {
            return std::hash<std::uint64_t>{}((static_cast<std::uint64_t>(h.generation) << 32) |
                                              h.index);
        }
    };
};

inline constexpr EntityHandle kNullEntity{};

} // namespace duct::ecs
