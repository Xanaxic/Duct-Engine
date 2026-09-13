#pragma once

#include <type_traits>

namespace duct::ecs {

template <typename T> struct ComponentTraits {
    static constexpr bool IsZeroable = false;
    static constexpr bool IsTrivial = std::is_trivially_copyable_v<T>;
    static constexpr bool IsBlittable = IsTrivial;
    static constexpr bool HasDestructor = !std::is_trivially_destructible_v<T>;
    static constexpr bool IsTag = false;
};

} // namespace duct::ecs
