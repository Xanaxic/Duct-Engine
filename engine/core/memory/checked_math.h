#pragma once

#include <cstddef>
#include <limits>

namespace duct::memory {

inline constexpr std::size_t kSizeMax = std::numeric_limits<std::size_t>::max();

[[nodiscard]] constexpr bool CheckedMul(std::size_t a, std::size_t b, std::size_t& out) noexcept {
    if (a != 0 && b > (kSizeMax / a)) {
        return false;
    }
    out = a * b;
    return true;
}

[[nodiscard]] constexpr bool CheckedAdd(std::size_t a, std::size_t b, std::size_t& out) noexcept {
    if (b > (kSizeMax - a)) {
        return false;
    }
    out = a + b;
    return true;
}

[[nodiscard]] constexpr bool CheckedAlignUp(std::size_t value, std::size_t alignment,
                                            std::size_t& out) noexcept {
    if (alignment == 0 || (alignment & (alignment - 1U)) != 0) {
        return false;
    }

    const std::size_t mask = alignment - 1U;
    std::size_t biased = 0;
    if (!CheckedAdd(value, mask, biased)) {
        return false;
    }

    out = biased & ~mask;
    return true;
}

} // namespace duct::memory
