#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/resource/resource_handle.h"

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace duct::rhi {
class RHIDevice;
}
namespace duct::gpu {
class GPUResourceBridge;
}
namespace duct::resource {
class MaterialResource;
class TextureResource;
} // namespace duct::resource

namespace duct::scene_renderer {

struct GpuTextureEntry;

struct GpuMaterialEntry {
    rhi::BufferHandle materialUBO{};
    rhi::BindGroupHandle bindGroup{};
    duct::math::float4 baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};
    duct::math::float3 emissiveFactor{0.0f, 0.0f, 0.0f};
    float normalScale = 1.0f;
    float metallicFactor = 0.0f;
    float roughnessFactor = 0.5f;
};

class GpuMaterialCache final {
  public:
    GpuMaterialCache(rhi::RHIDevice& device, gpu::GPUResourceBridge& bridge,
                     rhi::BindGroupLayoutHandle materialBindGroupLayout);
    ~GpuMaterialCache();

    GpuMaterialCache(const GpuMaterialCache&) = delete;
    auto operator=(const GpuMaterialCache&) -> GpuMaterialCache& = delete;
    GpuMaterialCache(GpuMaterialCache&&) = delete;
    auto operator=(GpuMaterialCache&&) -> GpuMaterialCache& = delete;

    [[nodiscard]] auto GetOrUpload(resource::ResourceHandle<resource::MaterialResource> handle,
                                   const resource::MaterialResource& material,
                                   const GpuTextureEntry& albedoTexture,
                                   const GpuTextureEntry& normalTexture,
                                   const GpuTextureEntry& metallicRoughnessTexture,
                                   const GpuTextureEntry& emissiveTexture)
        -> Result<std::reference_wrapper<const GpuMaterialEntry>>;

    [[nodiscard]] auto CreateExplicitMaterialEntry(std::string_view policyKey,
                                                   const resource::MaterialResource& material,
                                                   const GpuTextureEntry& albedoTexture,
                                                   const GpuTextureEntry& normalTexture,
                                                   const GpuTextureEntry& metallicRoughnessTexture,
                                                   const GpuTextureEntry& emissiveTexture)
        -> Result<std::reference_wrapper<const GpuMaterialEntry>>;

    /// Idle/shutdown-only cleanup path. Not a runtime eviction API.
    void DestroyAll() noexcept;
    [[nodiscard]] auto GetEntryCount() const noexcept -> std::size_t;
    [[nodiscard]] auto GetResidentCount() const noexcept -> std::size_t;
    [[nodiscard]] auto GetResidentBytes() const noexcept -> std::size_t;

  private:
    struct MaterialKey {
        resource::ResourceHandle<resource::MaterialResource> material{};
        resource::ResourceHandle<resource::TextureResource> albedoTexture{};
        resource::ResourceHandle<resource::TextureResource> normalTexture{};
        resource::ResourceHandle<resource::TextureResource> metallicRoughnessTexture{};
        resource::ResourceHandle<resource::TextureResource> emissiveTexture{};

        bool operator==(const MaterialKey&) const = default;
    };

    struct KeyHash {
        std::size_t operator()(const MaterialKey& k) const noexcept {
            const std::size_t materialHash =
                typename resource::ResourceHandle<resource::MaterialResource>::Hash{}(k.material);
            std::size_t textureHash =
                typename resource::ResourceHandle<resource::TextureResource>::Hash{}(
                    k.albedoTexture);
            const auto combine = [](std::size_t seed, std::size_t value) {
                return seed ^ (value + 0x9e3779b97f4a7c15ULL + (seed << 6U) + (seed >> 2U));
            };
            textureHash = combine(
                textureHash, typename resource::ResourceHandle<resource::TextureResource>::Hash{}(
                                 k.normalTexture));
            textureHash = combine(
                textureHash, typename resource::ResourceHandle<resource::TextureResource>::Hash{}(
                                 k.metallicRoughnessTexture));
            textureHash = combine(
                textureHash, typename resource::ResourceHandle<resource::TextureResource>::Hash{}(
                                 k.emissiveTexture));
            return materialHash ^ (textureHash + 0x9e3779b97f4a7c15ULL + (materialHash << 6U) +
                                   (materialHash >> 2U));
        }
    };

    auto CreateEntry(const resource::MaterialResource& material,
                     const GpuTextureEntry& albedoTexture, const GpuTextureEntry& normalTexture,
                     const GpuTextureEntry& metallicRoughnessTexture,
                     const GpuTextureEntry& emissiveTexture) -> Result<GpuMaterialEntry>;

    rhi::RHIDevice* device_ = nullptr;
    gpu::GPUResourceBridge* bridge_ = nullptr;
    rhi::BindGroupLayoutHandle materialBindGroupLayout_{};
    std::unordered_map<MaterialKey, GpuMaterialEntry, KeyHash> cache_;
    std::unordered_map<std::string, GpuMaterialEntry> explicitEntries_;
    std::size_t residentCount_ = 0;
    std::size_t residentBytes_ = 0;
};

} // namespace duct::scene_renderer
