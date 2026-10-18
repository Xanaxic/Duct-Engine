#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/vec2.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/resource/resource_base.h"
#include "engine/resource/resource_ref.h"
#include "engine/resource/resource_traits.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::resource {

class TextureResource;

enum class MaterialSchemaVersion : std::uint32_t {
    Current = 3,
};

enum class MaterialModelId : std::uint32_t {
    StandardPBR = 1,
};

enum class MaterialTextureSlot : std::uint32_t {
    BaseColor = 0,
    Normal = 1,
    MetallicRoughness = 2,
    Emissive = 3,
    Occlusion = 4,
};

enum class MaterialColorSpace : std::uint32_t {
    Linear = 0,
    SRGB = 1,
    Normal = 2,
    Data = 3,
};

enum class MaterialAlphaMode : std::uint32_t {
    Opaque = 0,
    Mask = 1,
    Blend = 2,
};

struct MaterialParameterBlockSchema {
    MaterialModelId materialModel = MaterialModelId::StandardPBR;
    bool hasBaseColorFactor = true;
    bool hasMetallicFactor = true;
    bool hasRoughnessFactor = true;
    bool hasNormalScale = true;
    bool hasEmissiveFactor = true;
    bool hasAlpha = true;
    bool hasDoubleSided = true;
};

struct MaterialParameterBlock {
    duct::math::float4 baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};
    float metallicFactor = 0.0f;
    float roughnessFactor = 0.5f;
    float normalScale = 1.0f;
    float occlusionStrength = 1.0f;
    duct::math::float3 emissiveFactor{0.0f, 0.0f, 0.0f};
    MaterialAlphaMode alphaMode = MaterialAlphaMode::Opaque;
    float alphaCutoff = 0.5f;
    bool doubleSided = false;
};

struct TextureSetSchema {
    MaterialModelId materialModel = MaterialModelId::StandardPBR;
    MaterialColorSpace baseColorColorSpace = MaterialColorSpace::SRGB;
    MaterialColorSpace normalColorSpace = MaterialColorSpace::Normal;
    MaterialColorSpace metallicRoughnessColorSpace = MaterialColorSpace::Data;
    MaterialColorSpace emissiveColorSpace = MaterialColorSpace::SRGB;
    MaterialColorSpace occlusionColorSpace = MaterialColorSpace::Data;
};

struct MaterialGraphSourceId {
    std::string value;
};

struct MaterialGraphHash {
    std::string value;
};

struct GeneratedShaderProvenance {
    std::string generatorName;
    std::string generatorVersion;
    std::string graphHash;
};

struct MaterialGraphAsset {
    MaterialSchemaVersion schemaVersion = MaterialSchemaVersion::Current;
    std::uint32_t nodeAbiVersion = 1;
    MaterialGraphSourceId sourceId;
    MaterialGraphHash graphHash;
    MaterialParameterBlockSchema exposedParameters;
    GeneratedShaderProvenance generatedShader;
};

struct MaterialMigrationReport {
    std::uint32_t sourceFormatVersion = 0;
    MaterialSchemaVersion targetSchemaVersion = MaterialSchemaVersion::Current;
    bool migrated = false;
    std::string message;
};

enum class TextureWrap : std::uint32_t { Repeat, Clamp, Mirror };
enum class TextureFilter : std::uint32_t { Nearest, Linear };
enum class TextureMinFilter : std::uint32_t {
    Nearest,
    Linear,
    NearestMipmapNearest,
    LinearMipmapNearest,
    NearestMipmapLinear,
    LinearMipmapLinear,
};

struct TextureSampler {
    TextureWrap wrapU = TextureWrap::Repeat;
    TextureWrap wrapV = TextureWrap::Repeat;
    TextureFilter magFilter = TextureFilter::Linear;
    TextureMinFilter minFilter = TextureMinFilter::LinearMipmapLinear;
};

struct TextureTransform {
    math::float2 offset{};
    float rotation = 0;
    math::float2 scale{1, 1};
};

struct TextureSampling {
    TextureSampler sampler{};
    TextureTransform transform{};
    std::uint32_t texCoord = 0;
};

struct MaterialTextureBinding {
    Ref<TextureResource> texture{};
    TextureSampling sampling{};
};

struct MaterialTextureSlots {
    MaterialTextureBinding baseColorMap{};
    MaterialTextureBinding normalMap{};
    MaterialTextureBinding metallicRoughnessMap{};
    MaterialTextureBinding emissiveMap{};
    MaterialTextureBinding occlusionMap{};
};

struct MaterialTextureRef {
    MaterialTextureSlot slot;
    const MaterialTextureBinding* binding;
};

struct MaterialAsset {
    MaterialSchemaVersion schemaVersion = MaterialSchemaVersion::Current;
    MaterialModelId materialModel = MaterialModelId::StandardPBR;
    MaterialParameterBlock parameters;
    TextureSetSchema textureSetSchema;
    MaterialTextureSlots textureSlots;
};

// float4 has alignas(16); containing struct padding is benign by design.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324)
#endif
class MaterialResource : public Resource {
  public:
    /// Default: white albedo(1,1,1,1), metallic 0, roughness 0.5, normalScale 1, emissive (0,0,0).
    MaterialResource();

    MaterialResource(duct::math::float4 albedoFactor, float metallicFactor, float roughnessFactor,
                     float normalScale = 1.0f,
                     duct::math::float3 emissiveFactor = {0.0f, 0.0f, 0.0f},
                     MaterialTextureSlots textureSlots = {},
                     MaterialAlphaMode alphaMode = MaterialAlphaMode::Opaque,
                     float alphaCutoff = 0.5f, bool doubleSided = false,
                     float occlusionStrength = 1.0f);

    MaterialResource(MaterialResource&&) noexcept = default;

    [[nodiscard]] auto GetSchemaVersion() const noexcept -> MaterialSchemaVersion;
    [[nodiscard]] auto GetMaterialModel() const noexcept -> MaterialModelId;
    [[nodiscard]] auto GetBaseColorFactor() const noexcept -> const duct::math::float4&;
    [[nodiscard]] auto GetMetallicFactor() const noexcept -> float;
    [[nodiscard]] auto GetRoughnessFactor() const noexcept -> float;
    [[nodiscard]] auto GetNormalScale() const noexcept -> float;
    [[nodiscard]] auto GetEmissiveFactor() const noexcept -> const duct::math::float3&;
    [[nodiscard]] auto GetAlphaMode() const noexcept -> MaterialAlphaMode;
    [[nodiscard]] auto IsShadowCaster() const noexcept -> bool;
    [[nodiscard]] auto GetAlphaCutoff() const noexcept -> float;
    [[nodiscard]] auto IsDoubleSided() const noexcept -> bool;

    [[nodiscard]] auto GetBaseColorMap() const noexcept -> const Ref<TextureResource>&;
    [[nodiscard]] auto GetNormalMap() const noexcept -> const Ref<TextureResource>&;
    [[nodiscard]] auto GetMetallicRoughnessMap() const noexcept -> const Ref<TextureResource>&;
    [[nodiscard]] auto GetEmissiveMap() const noexcept -> const Ref<TextureResource>&;
    [[nodiscard]] auto GetOcclusionMap() const noexcept -> const Ref<TextureResource>&;
    [[nodiscard]] auto GetOcclusionStrength() const noexcept -> float;
    // Entries in MaterialTextureSlot order.
    [[nodiscard]] auto TextureRefs() const noexcept -> std::array<MaterialTextureRef, 5>;

  private:
    duct::math::float4 albedoFactor_ = {1.0f, 1.0f, 1.0f, 1.0f};
    float metallicFactor_ = 0.0f;
    float roughnessFactor_ = 0.5f;
    float normalScale_ = 1.0f;
    float occlusionStrength_ = 1.0f;
    duct::math::float3 emissiveFactor_ = {0.0f, 0.0f, 0.0f};
    MaterialTextureSlots textureSlots_{};
    MaterialSchemaVersion schemaVersion_ = MaterialSchemaVersion::Current;
    MaterialModelId materialModel_ = MaterialModelId::StandardPBR;
    MaterialAlphaMode alphaMode_ = MaterialAlphaMode::Opaque;
    float alphaCutoff_ = 0.5f;
    bool doubleSided_ = false;
};

// "Base color" / "Normal" / "Metallic-roughness" / "Emissive".
[[nodiscard]] auto MaterialTextureSlotName(MaterialTextureSlot slot) noexcept -> std::string_view;

[[nodiscard]] auto WriteMaterialToBytes(const MaterialResource& material)
    -> Result<std::vector<std::byte>>;

[[nodiscard]] auto ValidateMaterial(const MaterialResource& material) -> Result<void>;

[[nodiscard]] auto MigrateMaterialBytesToCurrent(std::span<const std::byte> data)
    -> Result<std::pair<MaterialResource, MaterialMigrationReport>>;

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

} // namespace duct::resource

DUCT_RESOURCE_TRAITS(duct::resource::MaterialResource, "duct.resource.MaterialResource")
