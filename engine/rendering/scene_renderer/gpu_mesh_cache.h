#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/gpu_upload/mesh_upload.h"
#include "engine/resource/resource_handle.h"

#include <cstddef>
#include <functional>
#include <unordered_map>

namespace duct::rhi { class RHIDevice; }
namespace duct::gpu { class GPUResourceBridge; }
namespace duct::resource { class MeshResource; }

namespace duct::scene_renderer {

class GpuMeshCache final {
public:
    GpuMeshCache(duct::rhi::RHIDevice& device, duct::gpu::GPUResourceBridge& bridge);
    ~GpuMeshCache();

    GpuMeshCache(const GpuMeshCache&) = delete;
    auto operator=(const GpuMeshCache&) -> GpuMeshCache& = delete;
    GpuMeshCache(GpuMeshCache&&) = delete;
    auto operator=(GpuMeshCache&&) -> GpuMeshCache& = delete;

    [[nodiscard]] auto GetOrUpload(duct::resource::ResourceHandle<duct::resource::MeshResource> handle,
                                   const duct::resource::MeshResource& mesh)
        -> duct::Result<std::reference_wrapper<const duct::gpu_upload::GpuMeshBuffers>>;

    /// Idle/shutdown-only cleanup path. Not a runtime eviction API.
    void DestroyAll() noexcept;
    [[nodiscard]] auto GetEntryCount() const noexcept -> std::size_t;
    [[nodiscard]] auto GetResidentCount() const noexcept -> std::size_t;
    [[nodiscard]] auto GetResidentBytes() const noexcept -> std::size_t;
    [[nodiscard]] auto HasEntry(duct::resource::ResourceHandle<duct::resource::MeshResource> handle) const noexcept -> bool;

private:
    using KeyType = duct::resource::ResourceHandle<duct::resource::MeshResource>;
    // Hash functor matching the struct-based Hash in resource_handle.h
    struct KeyHash {
        std::size_t operator()(const KeyType& k) const noexcept {
            return typename KeyType::Hash{}(k);
        }
    };

    duct::rhi::RHIDevice* device_ = nullptr;
    duct::gpu::GPUResourceBridge* bridge_ = nullptr;
    std::unordered_map<KeyType, duct::gpu_upload::GpuMeshBuffers, KeyHash> cache_;
    std::size_t residentCount_ = 0;
    std::size_t residentBytes_ = 0;
};

} // namespace duct::scene_renderer
