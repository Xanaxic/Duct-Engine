#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/resource/resource_handle.h"

#include <cstddef>
#include <functional>
#include <unordered_map>

namespace duct::rhi { class RHIDevice; }
namespace duct::gpu { class GPUResourceBridge; }
namespace duct::resource { class MaterialResource; }

namespace duct::scene_renderer {

struct GpuTextureEntry;

struct GpuMaterialEntry {
    rhi::BufferHandle materialUBO{};
    rhi::DescriptorSetHandle descriptorSet{};
    math::float4 baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};
};

class GpuMaterialCache final {
public:
    GpuMaterialCache(rhi::RHIDevice& device,
                     gpu::GPUResourceBridge& bridge,
                     rhi::DescriptorLayoutHandle materialDescriptorLayout);
    ~GpuMaterialCache();

    GpuMaterialCache(const GpuMaterialCache&) = delete;
    auto operator=(const GpuMaterialCache&) -> GpuMaterialCache& = delete;
    GpuMaterialCache(GpuMaterialCache&&) = delete;
    auto operator=(GpuMaterialCache&&) -> GpuMaterialCache& = delete;

    [[nodiscard]] auto GetOrUpload(resource::ResourceHandle<resource::MaterialResource> handle,
                                   const resource::MaterialResource& material,
                                   const GpuTextureEntry& albedoTexture)
        -> Result<std::reference_wrapper<const GpuMaterialEntry>>;

    [[nodiscard]] auto GetFallbackEntry(const GpuTextureEntry& fallbackTexture)
        -> Result<std::reference_wrapper<const GpuMaterialEntry>>;

    void DestroyAll() noexcept;
    [[nodiscard]] auto GetEntryCount() const noexcept -> std::size_t;

private:
    using KeyType = resource::ResourceHandle<resource::MaterialResource>;
    struct KeyHash {
        std::size_t operator()(const KeyType& k) const noexcept {
            return typename KeyType::Hash{}(k);
        }
    };

    auto CreateEntry(const math::float4& baseColorFactor, const GpuTextureEntry& albedoTexture)
        -> Result<GpuMaterialEntry>;

    rhi::RHIDevice* device_ = nullptr;
    gpu::GPUResourceBridge* bridge_ = nullptr;
    rhi::DescriptorLayoutHandle materialDescriptorLayout_{};
    std::unordered_map<KeyType, GpuMaterialEntry, KeyHash> cache_;
    bool fallbackCreated_ = false;
    GpuMaterialEntry fallbackEntry_{};
};

} // namespace duct::scene_renderer
