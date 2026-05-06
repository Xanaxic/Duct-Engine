#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/resource/resource_base.h"
#include "engine/resource/resource_ref.h"
#include "engine/resource/resource_traits.h"

#include <cstddef>
#include <vector>

namespace duct::resource {

class TextureResource;

struct MaterialTextureSlots {
    ResourceRef<TextureResource> albedoMap{};
    ResourceRef<TextureResource> normalMap{};
    ResourceRef<TextureResource> metallicRoughnessMap{};
    ResourceRef<TextureResource> emissiveMap{};
};

class MaterialResource;

[[nodiscard]] auto WriteMaterialToBytes(const MaterialResource& material)
    -> Result<std::vector<std::byte>>;

// float4 has alignas(16); containing struct padding is benign by design.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324)
#endif
class MaterialResource : public ResourceBase {
  public:
    /// Default: white albedo(1,1,1,1), metallic 0, roughness 0.5, normalScale 1, emissive (0,0,0).
    MaterialResource();

    MaterialResource(duct::math::float4 albedoFactor, float metallicFactor, float roughnessFactor,
                     float normalScale = 1.0f,
                     duct::math::float3 emissiveFactor = {0.0F, 0.0F, 0.0F},
                     MaterialTextureSlots textureSlots = {});

    MaterialResource(MaterialResource&&) noexcept = default;

    [[nodiscard]] auto GetAlbedoFactor() const noexcept -> const duct::math::float4&;
    [[nodiscard]] auto GetMetallicFactor() const noexcept -> float;
    [[nodiscard]] auto GetRoughnessFactor() const noexcept -> float;
    [[nodiscard]] auto GetNormalScale() const noexcept -> float;
    [[nodiscard]] auto GetEmissiveFactor() const noexcept -> const duct::math::float3&;

    [[nodiscard]] auto GetAlbedoMap() const noexcept -> const ResourceRef<TextureResource>&;
    [[nodiscard]] auto GetNormalMap() const noexcept -> const ResourceRef<TextureResource>&;
    [[nodiscard]] auto GetMetallicRoughnessMap() const noexcept
        -> const ResourceRef<TextureResource>&;
    [[nodiscard]] auto GetEmissiveMap() const noexcept -> const ResourceRef<TextureResource>&;

  private:
    duct::math::float4 albedoFactor_ = {1.0f, 1.0f, 1.0f, 1.0f};
    float metallicFactor_ = 0.0f;
    float roughnessFactor_ = 0.5f;
    float normalScale_ = 1.0f;
    duct::math::float3 emissiveFactor_ = {0.0f, 0.0f, 0.0f};
    MaterialTextureSlots textureSlots_{};
};

[[nodiscard]] auto WriteMaterialToBytes(const MaterialResource& material)
    -> Result<std::vector<std::byte>>;

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

} // namespace duct::resource

DUCT_RESOURCE_TRAITS(duct::resource::MaterialResource, "duct.resource.MaterialResource")
