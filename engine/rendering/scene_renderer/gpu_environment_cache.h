#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/resource/resource_handle.h"

#include <cstddef>
#include <functional>
#include <unordered_map>

namespace duct::gpu {
class GPUResourceBridge;
} // namespace duct::gpu

namespace duct::resource {
class EnvironmentResource;
} // namespace duct::resource

namespace duct::rhi {
class RHIDevice;
} // namespace duct::rhi

namespace duct::scene_renderer {

struct GpuTextureEntry;

struct GpuEnvironmentEntry {
    rhi::TextureHandle envCubemap{};
    rhi::SamplerHandle envSampler{};
    rhi::TextureHandle irradianceCubemap{};
    rhi::SamplerHandle irradianceSampler{};
    rhi::TextureHandle prefilterCubemap{};
    rhi::SamplerHandle prefilterSampler{};
    rhi::TextureHandle ownedBrdfLut{};
    rhi::SamplerHandle ownedBrdfLutSampler{};
    rhi::BufferHandle paramsUBO{};
    rhi::BindGroupHandle bindGroup{};
    resource::ResourceHandle<resource::EnvironmentResource> resourceHandle{};
    float maxPrefilterLod = 0.0F;
};

class GpuEnvironmentCache final {
  public:
    GpuEnvironmentCache(rhi::RHIDevice& device, gpu::GPUResourceBridge& bridge,
                        rhi::BindGroupLayoutHandle environmentBindGroupLayout);
    ~GpuEnvironmentCache();

    GpuEnvironmentCache(const GpuEnvironmentCache&) = delete;
    auto operator=(const GpuEnvironmentCache&) -> GpuEnvironmentCache& = delete;
    GpuEnvironmentCache(GpuEnvironmentCache&&) = delete;
    auto operator=(GpuEnvironmentCache&&) -> GpuEnvironmentCache& = delete;

    [[nodiscard]] auto GetOrUpload(resource::ResourceHandle<resource::EnvironmentResource> handle,
                                   const resource::EnvironmentResource& environment,
                                   const GpuTextureEntry& brdfLut)
        -> Result<std::reference_wrapper<const GpuEnvironmentEntry>>;

    [[nodiscard]] auto GetInertEntry() -> Result<std::reference_wrapper<const GpuEnvironmentEntry>>;

    /// Idle/shutdown-only cleanup path. Not a runtime eviction API.
    void DestroyAll() noexcept;
    [[nodiscard]] auto GetEntryCount() const noexcept -> std::size_t;

  private:
    using KeyType = resource::ResourceHandle<resource::EnvironmentResource>;
    struct KeyHash {
        std::size_t operator()(const KeyType& k) const noexcept {
            return typename KeyType::Hash{}(k);
        }
    };

    [[nodiscard]] auto CreateInertEntry() -> Result<GpuEnvironmentEntry>;
    [[nodiscard]] auto CreateEnvironmentEntry(const resource::EnvironmentResource& environment,
                                              const GpuTextureEntry& brdfLut, KeyType handle)
        -> Result<GpuEnvironmentEntry>;
    void DestroyEntry(GpuEnvironmentEntry& entry) noexcept;

    rhi::RHIDevice* device_ = nullptr;
    gpu::GPUResourceBridge* bridge_ = nullptr;
    rhi::BindGroupLayoutHandle environmentBindGroupLayout_{};
    std::unordered_map<KeyType, GpuEnvironmentEntry, KeyHash> cache_;
    bool inertCreated_ = false;
    GpuEnvironmentEntry inertEntry_{};
};

[[nodiscard]] auto CreateEnvironmentBindGroupLayout(rhi::RHIDevice& device)
    -> Result<rhi::BindGroupLayoutHandle>;

} // namespace duct::scene_renderer
