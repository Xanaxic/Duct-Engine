#include "engine/resource/resource_types/material_resource.h"
#include "engine/core/error/result.h"

#include <utility>

namespace duct::resource {

MaterialResource::MaterialResource()
    : ResourceBase(ResourceTypeHash("duct.resource.MaterialResource")) {}

MaterialResource::MaterialResource(duct::math::float4 albedoFactor, float metallicFactor,
                                   float roughnessFactor, float normalScale,
                                   duct::math::float3 emissiveFactor,
                                   MaterialTextureSlots textureSlots)
    : ResourceBase(ResourceTypeHash("duct.resource.MaterialResource")), albedoFactor_(albedoFactor),
      metallicFactor_(metallicFactor), roughnessFactor_(roughnessFactor), normalScale_(normalScale),
      emissiveFactor_(emissiveFactor), textureSlots_(std::move(textureSlots)) {}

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

auto MaterialResource::GetAlbedoMap() const noexcept -> const ResourceRef<TextureResource>& {
    return textureSlots_.albedoMap;
}

auto MaterialResource::GetNormalMap() const noexcept -> const ResourceRef<TextureResource>& {
    return textureSlots_.normalMap;
}

auto MaterialResource::GetMetallicRoughnessMap() const noexcept
    -> const ResourceRef<TextureResource>& {
    return textureSlots_.metallicRoughnessMap;
}

auto MaterialResource::GetEmissiveMap() const noexcept -> const ResourceRef<TextureResource>& {
    return textureSlots_.emissiveMap;
}

} // namespace duct::resource

auto duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(
    std::span<const std::byte> /*data*/) -> duct::Result<duct::resource::MaterialResource> {
    return duct::Result<duct::resource::MaterialResource>::Err(
        duct::ErrorCode::InvalidData, "MaterialResource binary loading is not supported in v0");
}
