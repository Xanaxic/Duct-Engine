#pragma once

#include "reflection_registry.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// ═══════════════════════════════════════════════════════════════════
// Reflection macro system for Duct Engine serialization.
//
// Usage:
//   In header (inside class/struct public section):
//     DUCT_REFLECT()
//
//   In .cpp (at global scope):
//     DUCT_REFLECT_BEGIN(TypeName)
//       DUCT_PROPERTY(fieldName, "Display Name")
//       DUCT_VERSION(2)
//       DUCT_PROPERTY(newerField, "Newer Field")
//       DUCT_BASE_CLASS(BaseType)
//     DUCT_REFLECT_END()
// ═══════════════════════════════════════════════════════════════════

// ── In-class declaration macro ──

#define DUCT_REFLECT()                                                                             \
  public:                                                                                          \
    static auto StaticTypeName() noexcept -> std::string_view;                                     \
    static auto StaticTypeHash() noexcept -> std::uint64_t;                                        \
    static auto RegisterReflection(duct::serial::ReflectionRegistry& registry)                     \
        -> duct::Result<void>;                                                                     \
                                                                                                   \
  private:                                                                                         \
    friend class duct::serial::ReflectionRegistry;

// ── Begin registration block ──

#define DUCT_REFLECT_BEGIN(TypeName)                                                               \
    auto TypeName::StaticTypeName() noexcept -> std::string_view {                                 \
        return duct::serial::detail::QualifiedTypeName<TypeName>();                                \
    }                                                                                              \
                                                                                                   \
    auto TypeName::StaticTypeHash() noexcept -> std::uint64_t {                                    \
        return duct::serial::StableTypeHash(StaticTypeName());                                     \
    }                                                                                              \
                                                                                                   \
    auto TypeName::RegisterReflection(duct::serial::ReflectionRegistry& registry)                  \
        -> duct::Result<void> {                                                                    \
        using _DuctType = TypeName;                                                                \
        if (auto _existingType = registry.GetType(StaticTypeHash()); _existingType.IsOk()) {       \
            if (_existingType.Unwrap().get().typeName == StaticTypeName()) {                       \
                return duct::Result<void>::Ok();                                                   \
            }                                                                                      \
            return duct::Result<void>::Err(                                                        \
                duct::ErrorCode::AlreadyExists,                                                    \
                "Reflection type hash collision: registered type name differs");                   \
        }                                                                                          \
                                                                                                   \
        duct::core::ComponentTypeDesc desc;                                                        \
        desc.typeName = std::string{StaticTypeName()};                                             \
        desc.hasStableTypeName = false;                                                            \
        desc.size = sizeof(_DuctType);                                                             \
        desc.alignment = alignof(_DuctType);                                                       \
        desc.typeHash = StaticTypeHash();                                                          \
        std::uint32_t currentPropertyVersion = 1;

#define DUCT_REFLECT_BEGIN_STABLE(TypeName, StableNameLiteral)                                     \
    static_assert(duct::serial::detail::IsNonEmptyStableName(StableNameLiteral),                   \
                  "DUCT_REFLECT_BEGIN_STABLE requires a non-empty stable type name literal");      \
                                                                                                   \
    auto TypeName::StaticTypeName() noexcept -> std::string_view {                                 \
        return StableNameLiteral;                                                                  \
    }                                                                                              \
                                                                                                   \
    auto TypeName::StaticTypeHash() noexcept -> std::uint64_t {                                    \
        return duct::core::StableTypeHash(StableNameLiteral);                                      \
    }                                                                                              \
                                                                                                   \
    auto TypeName::RegisterReflection(duct::serial::ReflectionRegistry& registry)                  \
        -> duct::Result<void> {                                                                    \
        using _DuctType = TypeName;                                                                \
        if (auto _existingType = registry.GetType(StaticTypeHash()); _existingType.IsOk()) {       \
            if (_existingType.Unwrap().get().typeName == StaticTypeName()) {                       \
                return duct::Result<void>::Ok();                                                   \
            }                                                                                      \
            return duct::Result<void>::Err(                                                        \
                duct::ErrorCode::AlreadyExists,                                                    \
                "Reflection type hash collision: registered type name differs");                   \
        }                                                                                          \
                                                                                                   \
        duct::core::ComponentTypeDesc desc;                                                        \
        desc.typeName = std::string{StaticTypeName()};                                             \
        desc.hasStableTypeName = true;                                                             \
        desc.size = sizeof(_DuctType);                                                             \
        desc.alignment = alignof(_DuctType);                                                       \
        desc.typeHash = StaticTypeHash();                                                          \
        std::uint32_t currentPropertyVersion = 1;

// ── Register a property ──
// DisplayName is reserved for future editor metadata; unused in v0.

#if defined(__clang__) || defined(__GNUC__)
#define DUCT_DETAIL_BEGIN_OFFSETOF()                                                               \
    _Pragma("GCC diagnostic push") _Pragma("GCC diagnostic ignored \"-Winvalid-offsetof\"")
#define DUCT_DETAIL_END_OFFSETOF() _Pragma("GCC diagnostic pop")
#else
#define DUCT_DETAIL_BEGIN_OFFSETOF()
#define DUCT_DETAIL_END_OFFSETOF()
#endif

#define DUCT_PROPERTY_WITH_HINTS(FieldName, DisplayName, HintsValue)                               \
    do {                                                                                           \
        using _DuctField = decltype(_DuctType::FieldName);                                         \
        (void)sizeof(DisplayName);                                                                 \
        DUCT_DETAIL_BEGIN_OFFSETOF();                                                              \
        const std::size_t _ductPropertyOffset = offsetof(_DuctType, FieldName);                    \
        DUCT_DETAIL_END_OFFSETOF();                                                                \
        duct::core::PropertyInfo _ductProperty;                                                    \
        _ductProperty.name = #FieldName;                                                           \
        _ductProperty.offset = _ductPropertyOffset;                                                \
        _ductProperty.size = duct::serial::PropertyReflectionTraits<_DuctField>::Size();           \
        _ductProperty.type = duct::serial::PropertyReflectionTraits<_DuctField>::Type();           \
        _ductProperty.hints = (HintsValue);                                                        \
        _ductProperty.version = currentPropertyVersion;                                            \
        _ductProperty.access = duct::serial::PropertyReflectionTraits<                             \
            _DuctField>::template MakeAccessor<_DuctType, &_DuctType::FieldName>();                \
        desc.properties.push_back(std::move(_ductProperty));                                       \
    } while (false);

#define DUCT_PROPERTY(FieldName, DisplayName)                                                      \
    DUCT_PROPERTY_WITH_HINTS(FieldName, DisplayName, duct::core::PropertyHints::None)

#define DUCT_PROPERTY_TRANSIENT(FieldName, DisplayName)                                            \
    DUCT_PROPERTY_WITH_HINTS(FieldName, DisplayName, duct::core::PropertyHints::Transient)

// ── Set property version for subsequent DUCT_PROPERTY ──

#define DUCT_VERSION(Ver) currentPropertyVersion = (Ver);

// ── Register base class (merge its properties) ──

#define DUCT_BASE_CLASS(BaseClass)                                                                 \
    do {                                                                                           \
        auto _base_res = BaseClass::RegisterReflection(registry);                                  \
        if (_base_res.IsErr()) {                                                                   \
            return _base_res;                                                                      \
        }                                                                                          \
        auto _base_type = registry.GetType(BaseClass::StaticTypeHash());                           \
        if (_base_type.IsOk()) {                                                                   \
            const auto& _base_props = _base_type.Unwrap().get().properties;                        \
            desc.properties.insert(desc.properties.begin(), _base_props.begin(),                   \
                                   _base_props.end());                                             \
        }                                                                                          \
    } while (false);

// ── End registration block ──

#define DUCT_REFLECT_END()                                                                         \
    (void)currentPropertyVersion;                                                                  \
    /* Set schemaVersion to max property version */                                                \
    {                                                                                              \
        std::uint32_t maxVer = 1;                                                                  \
        for (const auto& p : desc.properties) {                                                    \
            if (p.version > maxVer)                                                                \
                maxVer = p.version;                                                                \
        }                                                                                          \
        desc.schemaVersion = maxVer;                                                               \
    }                                                                                              \
    /* Sort properties by offset for stable binary layout */                                       \
    std::sort(desc.properties.begin(), desc.properties.end(),                                      \
              [](const duct::core::PropertyInfo& a, const duct::core::PropertyInfo& b) {           \
                  return a.offset < b.offset;                                                      \
              });                                                                                  \
    return registry.Register(std::move(desc));                                                     \
    }
