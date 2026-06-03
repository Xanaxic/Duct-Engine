#pragma once

#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/core/error/result.h"
#include "engine/core/hash/stable_type_hash.h"
#include "engine/core/math/quat.h"
#include "engine/core/math/vec3.h"
#include "engine/core/reflection/type_registry.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace duct::serial {

namespace detail {

// MSVC issues C4127 ("conditional expression is constant") when constexpr
// std::string_view locals are used in if/loop conditions below. This is a
// known false-positive pattern in compile-time string processing functions
// and does not indicate a bug.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4127)
#endif

constexpr auto StripLeadingTypeKeyword(std::string_view name) noexcept -> std::string_view {
    constexpr std::string_view kStructPrefix = "struct ";
    constexpr std::string_view kClassPrefix = "class ";
    constexpr std::string_view kEnumPrefix = "enum ";

    if (name.starts_with(kStructPrefix)) {
        return name.substr(kStructPrefix.size());
    }
    if (name.starts_with(kClassPrefix)) {
        return name.substr(kClassPrefix.size());
    }
    if (name.starts_with(kEnumPrefix)) {
        return name.substr(kEnumPrefix.size());
    }
    return name;
}

template <typename T> constexpr auto QualifiedTypeName() noexcept -> std::string_view {
#if defined(__clang__)
    constexpr std::string_view signature = __PRETTY_FUNCTION__;
    constexpr std::string_view marker = "T = ";
    const auto start = signature.find(marker);
    if (start == std::string_view::npos) {
        return {};
    }
    const auto nameStart = start + marker.size();
    const auto nameEnd = signature.find(']', nameStart);
    if (nameEnd == std::string_view::npos) {
        return {};
    }
    return StripLeadingTypeKeyword(signature.substr(nameStart, nameEnd - nameStart));
#elif defined(_MSC_VER)
    constexpr std::string_view signature = __FUNCSIG__;
    constexpr std::string_view marker = "duct::serial::detail::QualifiedTypeName<";
    const auto start = signature.find(marker);
    if (start == std::string_view::npos) {
        return {};
    }
    const auto nameStart = start + marker.size();
    const auto nameEnd = signature.find(">(void)", nameStart);
    if (nameEnd == std::string_view::npos) {
        return {};
    }
    return StripLeadingTypeKeyword(signature.substr(nameStart, nameEnd - nameStart));
#elif defined(__GNUC__)
    constexpr std::string_view signature = __PRETTY_FUNCTION__;
    constexpr std::string_view marker = "T = ";
    const auto start = signature.find(marker);
    if (start == std::string_view::npos) {
        return {};
    }
    const auto nameStart = start + marker.size();
    auto nameEnd = signature.find(';', nameStart);
    if (nameEnd == std::string_view::npos) {
        nameEnd = signature.find(']', nameStart);
    }
    if (nameEnd == std::string_view::npos) {
        return {};
    }
    return StripLeadingTypeKeyword(signature.substr(nameStart, nameEnd - nameStart));
#else
    return {};
#endif
}

// ── Serialization type-hash stability contract ──────────────────────────────
//
// QualifiedTypeName<T>() parses the compiler's __FUNCSIG__ / __PRETTY_FUNCTION__
// signature string at compile time to extract a fully-qualified C++ type name.
// StripLeadingTypeKeyword() normalises away "struct "/"class "/"enum " prefixes
// so that MSVC and Clang/GCC produce the same output for the same type.
//
// The resulting name is the ONLY input to StableTypeHash(), which is written into
// every binary asset file as the type identity key.  If the name changes — because
// a compiler upgrade alters the signature format, or because a type is renamed —
// the on-disk hash changes and all existing asset files become unreadable.
//
// Stability rules:
//   1. Types whose data is persisted to disk MUST have a stable, human-readable
//      qualified name (e.g. "duct::scene::Transform").  Renaming such a type is a
//      breaking format change and requires bumping kBinaryFormatVersion.
//   2. Compile-time self-checks in tests/unit/serialization/test_type_name_stability.cpp
//      lock the parser output for the known persisted types via static_assert.  If a
//      compiler upgrade changes the signature format, the build goes red there instead
//      of silently shifting the on-disk hash.
//   3. Only extend StripLeadingTypeKeyword() when a test exposes a real cross-
//      compiler difference.  Do NOT add a second string-slicing path.
//   4. Types not yet persisted to disk (test-only, transient) may use the default
//      QualifiedTypeName<T>() without a stability annotation.
//
// Future work: a DUCT_REFLECT_BEGIN_STABLE(Type, "duct::x::Y") macro variant that
// hard-codes the stable name literal and makes the hash independent of the parser.
// Deferred until the macro can be proven to keep every existing type's on-disk hash
// byte-identical (the literal must equal the current QualifiedTypeName<T>() result).
// ────────────────────────────────────────────────────────────────────────────

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

} // namespace detail

// FNV-1a 64-bit hash for stable type identification.
// Delegates to the shared L1 implementation so all modules use the same hash function.
inline constexpr auto StableTypeHash(std::string_view name) noexcept -> std::uint64_t {
    return duct::core::StableTypeHash(name);
}

// DeducePropertyType: maps C++ types to PropertyType at compile time.
// Unsupported types hit static_assert.
template <typename T> constexpr auto DeducePropertyType() -> duct::core::PropertyType {
    static_assert(sizeof(T) == 0, "Unsupported type for DeducePropertyType. Add a specialization.");
    return duct::core::PropertyType::Unknown;
}

// ── DeducePropertyType specializations for built-in types ──

template <> constexpr auto DeducePropertyType<bool>() -> duct::core::PropertyType {
    return duct::core::PropertyType::Bool;
}
template <> constexpr auto DeducePropertyType<std::int8_t>() -> duct::core::PropertyType {
    return duct::core::PropertyType::Int8;
}
template <> constexpr auto DeducePropertyType<std::int16_t>() -> duct::core::PropertyType {
    return duct::core::PropertyType::Int16;
}
template <> constexpr auto DeducePropertyType<std::int32_t>() -> duct::core::PropertyType {
    return duct::core::PropertyType::Int32;
}
template <> constexpr auto DeducePropertyType<std::int64_t>() -> duct::core::PropertyType {
    return duct::core::PropertyType::Int64;
}
template <> constexpr auto DeducePropertyType<std::uint8_t>() -> duct::core::PropertyType {
    return duct::core::PropertyType::Uint8;
}
template <> constexpr auto DeducePropertyType<std::uint16_t>() -> duct::core::PropertyType {
    return duct::core::PropertyType::Uint16;
}
template <> constexpr auto DeducePropertyType<std::uint32_t>() -> duct::core::PropertyType {
    return duct::core::PropertyType::Uint32;
}
template <> constexpr auto DeducePropertyType<std::uint64_t>() -> duct::core::PropertyType {
    return duct::core::PropertyType::Uint64;
}
template <> constexpr auto DeducePropertyType<float>() -> duct::core::PropertyType {
    return duct::core::PropertyType::Float32;
}
template <> constexpr auto DeducePropertyType<double>() -> duct::core::PropertyType {
    return duct::core::PropertyType::Float64;
}
template <> constexpr auto DeducePropertyType<std::string>() -> duct::core::PropertyType {
    return duct::core::PropertyType::String;
}
template <>
constexpr auto DeducePropertyType<duct::ecs::EntityHandle>() -> duct::core::PropertyType {
    return duct::core::PropertyType::EntityHandle;
}

template <> constexpr auto DeducePropertyType<duct::core::AssetId>() -> duct::core::PropertyType {
    return duct::core::PropertyType::AssetId;
}

template <> constexpr auto DeducePropertyType<duct::math::float3>() -> duct::core::PropertyType {
    return duct::core::PropertyType::Float3;
}

template <> constexpr auto DeducePropertyType<duct::math::Quat>() -> duct::core::PropertyType {
    return duct::core::PropertyType::Quat;
}

class ReflectionRegistry {
  public:
    explicit ReflectionRegistry(duct::core::TypeRegistry& registry);

    [[nodiscard]] auto Contains(std::uint64_t typeHash) const -> bool;
    [[nodiscard]] auto Register(duct::core::ComponentTypeDesc desc) -> duct::Result<void>;
    [[nodiscard]] auto GetType(std::uint64_t typeHash) const
        -> duct::Result<std::reference_wrapper<const duct::core::ComponentTypeDesc>>;

  private:
    duct::core::TypeRegistry* registry_ = nullptr;
};

} // namespace duct::serial
