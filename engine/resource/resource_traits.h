#pragma once

#include "engine/core/error/result.h"
#include "engine/core/hash/stable_type_hash.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace duct::resource {

namespace detail {
template <typename> inline constexpr bool kAlwaysFalse = false;
} // namespace detail

/// Resource type hash — delegates to shared L1 FNV-1a implementation.
/// StableTypeHash lives in engine/core/hash/ so both Serialization (L3) and Resource (L4)
/// can use it without cross-layer dependencies.
inline constexpr auto TypeHash(std::string_view name) noexcept -> std::uint64_t {
    return duct::core::StableTypeHash(name);
}

template <typename T> struct Traits {
    static_assert(
        detail::kAlwaysFalse<T>,
        "ResourceTraits<T> must be specialized with DUCT_RESOURCE_TRAITS(Type, \"Name\").");
};

} // namespace duct::resource

// DUCT_RESOURCE_TRAITS must be used at global namespace scope, not inside any namespace.
// TypeName should be fully qualified (e.g. duct::resource::RawData).
// StableName is a persistent type identity string; prefer a module-prefixed name to avoid
// collisions (e.g. "duct.resource.RawData").
#define DUCT_RESOURCE_TRAITS(TypeName, StableName)                                                 \
    template <> struct duct::resource::Traits<TypeName> {                                          \
        static constexpr auto GetTypeHash() noexcept -> std::uint64_t {                            \
            return ::duct::resource::TypeHash(StableName);                                         \
        }                                                                                          \
        static constexpr auto GetTypeName() noexcept -> std::string_view { return StableName; }    \
        static auto LoadFromBytes(std::span<const std::byte> data) -> ::duct::Result<TypeName>;    \
    };
