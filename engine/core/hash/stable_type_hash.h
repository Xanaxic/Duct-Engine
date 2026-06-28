#pragma once

#include "engine/core/hash/fnv1a.h"

#include <cstdint>
#include <string_view>

namespace duct::core {

/// FNV-1a 64-bit hash for stable type identification across modules.
///
/// Used by both Serialization (L3) and Resource (L4) to compute type identity hashes
/// from stable string names without cross-layer dependencies.
///
/// The hash input is a stable, human-readable name (e.g. "duct.resource.RawData"),
/// NOT a C++ type_info or mangled name. The name must be treated as a persistent
/// identity — changing it invalidates all serialized data.
inline constexpr auto StableTypeHash(std::string_view name) noexcept -> std::uint64_t {
    return Fnv1a64HashStringBytes(name);
}

} // namespace duct::core
