#include "engine/resource/resource_types/material_resource.h"
#include "engine/core/error/result.h"

namespace duct::resource {

MaterialResource::MaterialResource()
    : ResourceBase(ResourceTypeHash("duct.resource.MaterialResource")) {}

MaterialResource::MaterialResource(duct::math::float4 albedoFactor, float metallicFactor,
                                   float roughnessFactor, float normalScale,
                                   duct::math::float3 emissiveFactor)
    : ResourceBase(ResourceTypeHash("duct.resource.MaterialResource")), albedoFactor_(albedoFactor),
      metallicFactor_(metallicFactor), roughnessFactor_(roughnessFactor), normalScale_(normalScale),
      emissiveFactor_(emissiveFactor) {}

auto MaterialResource::GetAlbedoFactor() const noexcept -> const duct::math::float4& {
    return albedoFactor_;
}

auto MaterialResource::GetMetallicFactor() const noexcept -> float {
    return metallicFactor_;
}

auto MaterialResource::GetRoughnessFactor() const noexcept -> float {
    return roughnessFactor_;
}

auto MaterialResource::GetNormalScale() const noexcept -> float {
    return normalScale_;
}

auto MaterialResource::GetEmissiveFactor() const noexcept -> const duct::math::float3& {
    return emissiveFactor_;
}

} // namespace duct::resource

auto duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(
    std::span<const std::byte> /*data*/) -> duct::Result<duct::resource::MaterialResource> {
    return duct::Result<duct::resource::MaterialResource>::Err(
        duct::ErrorCode::InvalidData, "MaterialResource binary loading is not supported in v0");
}
