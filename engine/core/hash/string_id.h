#pragma once

#include "engine/core/hash/stable_type_hash.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>

namespace duct::core {

/// Runtime-only interned string lookup key.
///
/// StringId is valid only inside the owning StringInterner lifetime that produced it.
/// It is not an AssetId, SceneEntityId, persistent reference, or serialization key.
struct StringId {
    std::uint64_t value = 0;

    static constexpr auto Null() noexcept -> StringId { return {}; }
    [[nodiscard]] constexpr bool IsNull() const noexcept { return value == 0; }

    bool operator==(const StringId&) const = default;

    struct Hash {
        std::size_t operator()(StringId id) const noexcept {
            return std::hash<std::uint64_t>{}(id.value);
        }
    };
};

/// FNV-1a 64-bit runtime string-id hash.
///
/// This intentionally reuses the current core FNV-1a implementation, but the result is a
/// runtime lookup key only. Persistent formats must store the source string or a stable GUID/ID.
[[nodiscard]] inline constexpr auto RuntimeStringIdHash(std::string_view text) noexcept
    -> std::uint64_t {
    return StableTypeHash(text);
}

} // namespace duct::core
