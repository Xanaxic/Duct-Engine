#pragma once

#include "engine/resource/resource_ref.h"
#include "engine/serialization/reflection_registry.h"

// DUCT_ASSET_REF_REFLECT must be used at global namespace scope.
// It provides a DeducePropertyType specialization for ResourceRef<ConcreteResourceType>
// that returns PropertyType::AssetId, enabling serialization of ResourceRef fields.
// This bridge lives in Scene (L5) because it depends on both Serialization (L3) and Resource (L4).
#define DUCT_ASSET_REF_REFLECT(ConcreteResourceType)                                               \
    template <>                                                                                    \
    constexpr auto                                                                                 \
    duct::serial::DeducePropertyType<duct::resource::ResourceRef<ConcreteResourceType>>()          \
        -> duct::core::PropertyType {                                                              \
        return duct::core::PropertyType::AssetId;                                                  \
    }
