#include "gpu_mesh_cache.h"

#include "engine/core/log/log.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <cstdint>
#include <functional>
#include <string>

namespace duct::scene_renderer {

namespace {

static const duct::log::Category kLogCat{"GpuMeshCache", duct::log::Level::Verbose};
constexpr std::size_t kResidentBudgetBytes = 64U * 1024U * 1024U;

[[nodiscard]] auto CalculateResidentBytes(const duct::resource::MeshResource& mesh) -> std::size_t {
    return mesh.GetVertexCount() * sizeof(duct::resource::StaticMeshVertex) +
           mesh.GetIndexCount() * sizeof(std::uint32_t);
}

auto WarnIfBudgetExceeded(std::size_t previousBytes, std::size_t residentBytes,
                          std::size_t residentCount) -> void {
    if (previousBytes <= kResidentBudgetBytes && residentBytes > kResidentBudgetBytes) {
        DUCT_LOG_WARN(kLogCat, "Resident mesh cache budget exceeded: bytes=%zu budget=%zu count=%zu",
                      residentBytes, kResidentBudgetBytes, residentCount);
    }
}

} // namespace

GpuMeshCache::GpuMeshCache(duct::rhi::RHIDevice& device, duct::gpu::GPUResourceBridge& bridge)
    : device_(&device), bridge_(&bridge) {}

GpuMeshCache::~GpuMeshCache() {
    DestroyAll();
}

auto GpuMeshCache::GetOrUpload(
    duct::resource::ResourceHandle<duct::resource::MeshResource> handle,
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
    const std::size_t entryBytes = CalculateResidentBytes(mesh);
    const std::size_t previousBytes = residentBytes_;

    // Emplace into cache (GpuMeshBuffers is move-only, no move-assign).
    auto [emplacedIt, emplaced] = cache_.emplace(handle, std::move(buffers));
    if (emplaced) {
        ++residentCount_;
        residentBytes_ += entryBytes;
        WarnIfBudgetExceeded(previousBytes, residentBytes_, residentCount_);
    }
    return duct::Result<std::reference_wrapper<const duct::gpu_upload::GpuMeshBuffers>>::Ok(
        std::cref(emplacedIt->second));
}

void GpuMeshCache::DestroyAll() noexcept {
    if (!device_ || cache_.empty()) return;

    for (auto& [handle, buffers] : cache_) {
        duct::gpu_upload::DestroyMeshBuffers(*device_, buffers);
    }
    cache_.clear();
    residentCount_ = 0;
    residentBytes_ = 0;
}

auto GpuMeshCache::GetEntryCount() const noexcept -> std::size_t {
    return residentCount_;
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
