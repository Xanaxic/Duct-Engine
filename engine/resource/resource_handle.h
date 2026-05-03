#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

namespace duct::resource {

template <typename T>
struct ResourceHandle {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    static constexpr auto Null() noexcept -> ResourceHandle { return {}; }

    [[nodiscard]] constexpr bool IsNull() const noexcept {
        return index == 0 && generation == 0;
    }

    bool operator==(const ResourceHandle&) const = default;
    bool operator!=(const ResourceHandle&) const = default;

    struct Hash {
        std::size_t operator()(ResourceHandle h) const noexcept {
            return std::hash<std::uint64_t>{}(
                (static_cast<std::uint64_t>(h.generation) << 32) | h.index);
        }
    };
};

} // namespace duct::resource
