#pragma once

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
    constexpr std::uint64_t kFnvOffsetBasis = 14695981039346656037ULL;
    constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

    std::uint64_t hash = kFnvOffsetBasis;
    for (char c : name) {
        hash ^= static_cast<std::uint64_t>(static_cast<unsigned char>(c));
        hash *= kFnvPrime;
    }
    return hash;
}

} // namespace duct::core
