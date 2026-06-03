#pragma once

#include "engine/core/identity/guid.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace duct::core {

template <class Tag> struct TypedGuid {
    std::uint64_t hi = 0;
    std::uint64_t lo = 0;

    constexpr TypedGuid() noexcept = default;
    constexpr TypedGuid(std::uint64_t hiValue, std::uint64_t loValue) noexcept
        : hi(hiValue), lo(loValue) {}
    explicit constexpr TypedGuid(Guid guid) noexcept
        : hi(guid.hi), lo(guid.lo) {}

    static constexpr auto Null() noexcept -> TypedGuid { return {}; }
    [[nodiscard]] constexpr bool IsNull() const noexcept { return hi == 0 && lo == 0; }
    [[nodiscard]] constexpr auto ToGuid() const noexcept -> Guid { return Guid{hi, lo}; }

    bool operator==(const TypedGuid&) const = default;
};

template <class Tag> struct TypedGuidHash {
    std::size_t operator()(TypedGuid<Tag> id) const noexcept {
        return GuidHash{}(id.ToGuid());
    }
};

template <class Tag> [[nodiscard]] auto FormatGuid(TypedGuid<Tag> id) -> std::string {
    return FormatGuid(id.ToGuid());
}

template <class Tag> [[nodiscard]] constexpr auto MakeTypedGuid(Guid guid) noexcept
    -> TypedGuid<Tag> {
    return TypedGuid<Tag>(guid);
}

} // namespace duct::core