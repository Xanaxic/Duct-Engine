#pragma once

#include "engine/resource/resource_ref.h"
#include "engine/serialization/reflection_registry.h"

#include <vector>

// DUCT_ASSET_REF_REFLECT must be used at global namespace scope.
// It provides ResourceRef<ConcreteResourceType> reflection traits that expose the field
// as an AssetId-only logical property and invalidate the runtime cache on load.
// This bridge lives in Scene (L5) because it depends on both Serialization (L3) and Resource (L4).
#define DUCT_ASSET_REF_REFLECT(ConcreteResourceType)                                               \
    template <>                                                                                    \
    constexpr auto duct::serial::DeducePropertyType<duct::resource::Ref<ConcreteResourceType>>()   \
        -> duct::core::PropertyType {                                                              \
        return duct::core::PropertyType::AssetId;                                                  \
    }                                                                                              \
    namespace duct::serial {                                                                       \
    template <> struct PropertyReflectionTraits<duct::resource::Ref<ConcreteResourceType>> {       \
        using Field = duct::resource::Ref<ConcreteResourceType>;                                   \
        [[nodiscard]] static constexpr auto Type() -> duct::core::PropertyType {                   \
            return duct::core::PropertyType::AssetId;                                              \
        }                                                                                          \
        [[nodiscard]] static constexpr auto ElementType() -> duct::core::PropertyType {            \
            return duct::core::PropertyType::Unknown;                                              \
        }                                                                                          \
        [[nodiscard]] static constexpr auto Size() noexcept -> std::size_t {                       \
            return sizeof(duct::core::AssetId);                                                    \
        }                                                                                          \
        template <typename Owner, Field Owner::* Member>                                           \
        [[nodiscard]] static constexpr auto MakeAccessor() noexcept                                \
            -> duct::core::PropertyAccessor {                                                      \
            return duct::core::PropertyAccessor{                                                   \
                .kind = duct::core::PropertyAccessKind::Callback,                                  \
                .getter = &ReadAssetId<Owner, Member>,                                             \
                .setter = &WriteAssetId<Owner, Member>,                                            \
            };                                                                                     \
        }                                                                                          \
        template <typename Owner, Field Owner::* Member>                                           \
        [[nodiscard]] static auto ReadAssetId(const void* object, void* outValue)                  \
            -> duct::Result<void> {                                                                \
            if (object == nullptr || outValue == nullptr) {                                        \
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,                       \
                                               "ResourceRef asset accessor received null pointer", \
                                               duct::ErrorSubsystem::Application);                 \
            }                                                                                      \
            const auto* typedObject = static_cast<const Owner*>(object);                           \
            *static_cast<duct::core::AssetId*>(outValue) = (typedObject->*Member).assetId;         \
            return duct::Result<void>::Ok();                                                       \
        }                                                                                          \
        template <typename Owner, Field Owner::* Member>                                           \
        [[nodiscard]] static auto WriteAssetId(void* object, const void* value)                    \
            -> duct::Result<void> {                                                                \
            if (object == nullptr || value == nullptr) {                                           \
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,                       \
                                               "ResourceRef asset accessor received null pointer", \
                                               duct::ErrorSubsystem::Application);                 \
            }                                                                                      \
            auto* typedObject = static_cast<Owner*>(object);                                       \
            auto& ref = typedObject->*Member;                                                      \
            ref.assetId = *static_cast<const duct::core::AssetId*>(value);                         \
            ref.InvalidateCache();                                                                 \
            return duct::Result<void>::Ok();                                                       \
        }                                                                                          \
    };                                                                                             \
    }

// Reflects std::vector<Ref<T>> as PropertyType::Array of AssetId values.
#define DUCT_ASSET_REF_ARRAY_REFLECT(ConcreteResourceType)                                         \
    template <>                                                                                    \
    constexpr auto                                                                                 \
    duct::serial::DeducePropertyType<std::vector<duct::resource::Ref<ConcreteResourceType>>>()     \
        -> duct::core::PropertyType {                                                              \
        return duct::core::PropertyType::Array;                                                    \
    }                                                                                              \
    namespace duct::serial {                                                                       \
    template <>                                                                                    \
    struct PropertyReflectionTraits<std::vector<duct::resource::Ref<ConcreteResourceType>>> {      \
        using Field = std::vector<duct::resource::Ref<ConcreteResourceType>>;                      \
        [[nodiscard]] static constexpr auto Type() -> duct::core::PropertyType {                   \
            return duct::core::PropertyType::Array;                                                \
        }                                                                                          \
        [[nodiscard]] static constexpr auto ElementType() -> duct::core::PropertyType {            \
            return duct::core::PropertyType::AssetId;                                              \
        }                                                                                          \
        [[nodiscard]] static constexpr auto Size() noexcept -> std::size_t {                       \
            return sizeof(std::vector<duct::core::AssetId>);                                       \
        }                                                                                          \
        template <typename Owner, Field Owner::* Member>                                           \
        [[nodiscard]] static constexpr auto MakeAccessor() noexcept                                \
            -> duct::core::PropertyAccessor {                                                      \
            return duct::core::PropertyAccessor{                                                   \
                .kind = duct::core::PropertyAccessKind::Callback,                                  \
                .getter = &ReadAssetIds<Owner, Member>,                                            \
                .setter = &WriteAssetIds<Owner, Member>,                                           \
            };                                                                                     \
        }                                                                                          \
        template <typename Owner, Field Owner::* Member>                                           \
        [[nodiscard]] static auto ReadAssetIds(const void* object, void* outValue)                 \
            -> duct::Result<void> {                                                                \
            if (object == nullptr || outValue == nullptr) {                                        \
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,                       \
                                               "ResourceRef asset accessor received null pointer", \
                                               duct::ErrorSubsystem::Application);                 \
            }                                                                                      \
            const auto* typedObject = static_cast<const Owner*>(object);                           \
            const auto& refs = typedObject->*Member;                                               \
            auto* ids = static_cast<std::vector<duct::core::AssetId>*>(outValue);                  \
            ids->clear();                                                                          \
            ids->reserve(refs.size());                                                             \
            for (const auto& ref : refs) {                                                         \
                ids->push_back(ref.assetId);                                                       \
            }                                                                                      \
            return duct::Result<void>::Ok();                                                       \
        }                                                                                          \
        template <typename Owner, Field Owner::* Member>                                           \
        [[nodiscard]] static auto WriteAssetIds(void* object, const void* value)                   \
            -> duct::Result<void> {                                                                \
            if (object == nullptr || value == nullptr) {                                           \
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,                       \
                                               "ResourceRef asset accessor received null pointer", \
                                               duct::ErrorSubsystem::Application);                 \
            }                                                                                      \
            auto* typedObject = static_cast<Owner*>(object);                                       \
            const auto* ids = static_cast<const std::vector<duct::core::AssetId>*>(value);         \
            auto& refs = typedObject->*Member;                                                     \
            refs.clear();                                                                          \
            refs.reserve(ids->size());                                                             \
            for (const auto& id : *ids) {                                                          \
                duct::resource::Ref<ConcreteResourceType> ref;                                     \
                ref.assetId = id;                                                                  \
                ref.InvalidateCache();                                                             \
                refs.push_back(ref);                                                               \
            }                                                                                      \
            return duct::Result<void>::Ok();                                                       \
        }                                                                                          \
    };                                                                                             \
    }
