#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/geometry.h"
#include "engine/rendering/rhi/rhi_handles.h"

#include <cstdint>
#include <vector>

namespace duct::rhi {
class RHIDevice;
}

namespace duct::gpu {
class GPUResourceBridge;
}

namespace duct::resource {
class MeshResource;
}

namespace duct::gpu_upload {

struct GpuSubMeshRange {
    std::uint32_t indexOffset = 0;
    std::uint32_t indexCount = 0;
    std::uint32_t materialSlot = 0;
};

struct GpuMeshBuffers {
    GpuMeshBuffers() = default;
    GpuMeshBuffers(const GpuMeshBuffers&) = delete;
    auto operator=(const GpuMeshBuffers&) -> GpuMeshBuffers& = delete;
    GpuMeshBuffers(GpuMeshBuffers&& other) noexcept;
    auto operator=(GpuMeshBuffers&& other) noexcept -> GpuMeshBuffers& = delete;

    duct::rhi::BufferHandle vertexBuffer{};
    duct::rhi::BufferHandle indexBuffer{};
    std::uint32_t vertexCount = 0;
    std::uint32_t indexCount = 0;
    std::size_t residentByteSize = 0;
    std::vector<GpuSubMeshRange> subMeshes{};
    duct::math::AABB boundingBox{};
};

void DestroyMeshBuffers(duct::rhi::RHIDevice& device, GpuMeshBuffers& buffers) noexcept;

[[nodiscard]] auto ValidateMeshForUpload(const duct::resource::MeshResource& mesh)
    -> duct::Result<void>;

[[nodiscard]] auto UploadMeshBuffers(duct::rhi::RHIDevice& device,
                                     duct::gpu::GPUResourceBridge& bridge,
                                     const duct::resource::MeshResource& mesh)
    -> duct::Result<GpuMeshBuffers>;

} // namespace duct::gpu_upload
