#include "gpu_mesh_cache.h"

#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <functional>
#include <string>

namespace duct::scene_renderer {

GpuMeshCache::GpuMeshCache(duct::rhi::RHIDevice& device, duct::gpu::GPUResourceBridge& bridge)
    : device_(&device), bridge_(&bridge) {}

GpuMeshCache::~GpuMeshCache() {
    DestroyAll();
}

auto GpuMeshCache::GetOrUpload(duct::resource::ResourceHandle<duct::resource::MeshResource> handle,
                               const duct::resource::MeshResource& mesh)
    -> duct::Result<std::reference_wrapper<const duct::gpu_upload::GpuMeshBuffers>> {

    // Check cache.
    auto it = cache_.find(handle);
    if (it != cache_.end()) {
        return duct::Result<std::reference_wrapper<const duct::gpu_upload::GpuMeshBuffers>>::Ok(
            std::cref(it->second));
    }

    // Upload.
    auto uploadResult = duct::gpu_upload::UploadMeshBuffers(*device_, *bridge_, mesh);
    if (uploadResult.IsErr()) {
        return duct::Result<std::reference_wrapper<const duct::gpu_upload::GpuMeshBuffers>>::Err(
            uploadResult.GetError(), std::string(uploadResult.GetMessage()));
    }

    auto buffers = std::move(uploadResult).Unwrap();

    // Emplace into cache (GpuMeshBuffers is move-only, no move-assign).
    auto [emplacedIt, emplaced] = cache_.emplace(handle, std::move(buffers));
    if (emplaced) {
        ++residentCount_;
        residentBytes_ += emplacedIt->second.residentByteSize;
    }
    return duct::Result<std::reference_wrapper<const duct::gpu_upload::GpuMeshBuffers>>::Ok(
        std::cref(emplacedIt->second));
}

void GpuMeshCache::DestroyAll() noexcept {
    if (!device_ || cache_.empty())
        return;

    for (auto& [handle, buffers] : cache_) {
        duct::gpu_upload::DestroyMeshBuffers(*device_, buffers);
    }
    cache_.clear();
    residentCount_ = 0;
    residentBytes_ = 0;
}

auto GpuMeshCache::GetEntryCount() const noexcept -> std::size_t {
    return cache_.size();
}

auto GpuMeshCache::GetResidentCount() const noexcept -> std::size_t {
    return residentCount_;
}

auto GpuMeshCache::GetResidentBytes() const noexcept -> std::size_t {
    return residentBytes_;
}

auto GpuMeshCache::HasEntry(
    duct::resource::ResourceHandle<duct::resource::MeshResource> handle) const noexcept -> bool {
    return cache_.find(handle) != cache_.end();
}

} // namespace duct::scene_renderer
