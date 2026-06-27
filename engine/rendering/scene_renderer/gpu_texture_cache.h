#pragma once

#include "engine/core/error/result.h"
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
class TextureResource;
}

namespace duct::scene_renderer {

struct GpuTextureEntry {
    rhi::TextureHandle texture{};
    rhi::SamplerHandle sampler{};
    resource::ResourceHandle<resource::TextureResource> resourceHandle{};
};

class GpuTextureCache final {
  public:
    GpuTextureCache(rhi::RHIDevice& device, gpu::GPUResourceBridge& bridge);
    ~GpuTextureCache();

    GpuTextureCache(const GpuTextureCache&) = delete;
    auto operator=(const GpuTextureCache&) -> GpuTextureCache& = delete;
    GpuTextureCache(GpuTextureCache&&) = delete;
    auto operator=(GpuTextureCache&&) -> GpuTextureCache& = delete;

    [[nodiscard]] auto GetOrUpload(resource::ResourceHandle<resource::TextureResource> handle,
                                   const resource::TextureResource& texture)
        -> Result<std::reference_wrapper<const GpuTextureEntry>>;

    [[nodiscard]] auto CreateExplicitTextureEntry(const resource::TextureResource& texture,
                                                  std::string_view debugName)
        -> Result<std::reference_wrapper<const GpuTextureEntry>>;

    /// Idle/shutdown-only cleanup path. Not a runtime eviction API.
    void DestroyAll() noexcept;
    [[nodiscard]] auto GetEntryCount() const noexcept -> std::size_t;
    [[nodiscard]] auto GetResidentCount() const noexcept -> std::size_t;
    [[nodiscard]] auto GetResidentBytes() const noexcept -> std::size_t;

  private:
    using KeyType = resource::ResourceHandle<resource::TextureResource>;
    struct KeyHash {
        std::size_t operator()(const KeyType& k) const noexcept {
            return typename KeyType::Hash{}(k);
        }
    };

    [[nodiscard]] auto CreateEntry(resource::ResourceHandle<resource::TextureResource> handle,
                                   const resource::TextureResource& texture,
                                   std::string_view debugName) -> Result<GpuTextureEntry>;

    rhi::RHIDevice* device_ = nullptr;
    gpu::GPUResourceBridge* bridge_ = nullptr;
    std::unordered_map<KeyType, GpuTextureEntry, KeyHash> cache_;
    std::unordered_map<std::string, GpuTextureEntry> explicitEntries_;
    std::size_t residentCount_ = 0;
    std::size_t residentBytes_ = 0;
};

} // namespace duct::scene_renderer
