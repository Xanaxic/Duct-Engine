#include "engine/rendering/gpu_upload/mesh_upload.h"

#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <utility>

namespace duct::gpu_upload {

// ---------------------------------------------------------------------------
// GpuMeshBuffers move constructor
// ---------------------------------------------------------------------------

GpuMeshBuffers::GpuMeshBuffers(GpuMeshBuffers&& other) noexcept
    : vertexBuffer(other.vertexBuffer), indexBuffer(other.indexBuffer),
      vertexCount(other.vertexCount), indexCount(other.indexCount),
      subMeshes(std::move(other.subMeshes)), boundingBox(other.boundingBox) {
    other.vertexBuffer.Reset();
    other.indexBuffer.Reset();
    other.vertexCount = 0;
    other.indexCount = 0;
    other.subMeshes.clear();
    other.boundingBox = duct::math::AABB{};
}

// ---------------------------------------------------------------------------
// DestroyMeshBuffers
// ---------------------------------------------------------------------------

void DestroyMeshBuffers(duct::rhi::RHIDevice& device, GpuMeshBuffers& buffers) noexcept {
    const auto vertexBuffer = buffers.vertexBuffer;
    const auto indexBuffer = buffers.indexBuffer;

    if (vertexBuffer.IsValid()) {
        device.DestroyBuffer(vertexBuffer);
        buffers.vertexBuffer.Reset();
    }
    if (indexBuffer.IsValid() && indexBuffer != vertexBuffer) {
        device.DestroyBuffer(indexBuffer);
        buffers.indexBuffer.Reset();
    }
    buffers.indexBuffer.Reset();
    buffers.vertexCount = 0;
    buffers.indexCount = 0;
    buffers.subMeshes.clear();
    buffers.boundingBox = duct::math::AABB{};
}

// ---------------------------------------------------------------------------
// ValidateMeshForUpload
// ---------------------------------------------------------------------------

[[nodiscard]] auto ValidateMeshForUpload(const duct::resource::MeshResource& mesh)
    -> duct::Result<void> {
    using duct::resource::MeshVertexFormat;

    // 1. Format must be StaticPbr (v0 only)
    if (mesh.GetFormat() != MeshVertexFormat::StaticPbr) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "MeshUpload: unsupported vertex format");
    }

    auto vertices = mesh.GetVertices();
    auto indices = mesh.GetIndices();

    // 2. Vertices must not be empty
    if (vertices.empty()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "MeshUpload: vertices empty");
    }

    // 3. Indices must not be empty
    if (indices.empty()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "MeshUpload: indices empty");
    }

    // 4. Vertex and index element counts must fit in uint32_t
    if (vertices.size() > (std::numeric_limits<std::uint32_t>::max)()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "MeshUpload: vertex count exceeds uint32 max");
    }
    if (indices.size() > (std::numeric_limits<std::uint32_t>::max)()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "MeshUpload: index count exceeds uint32 max");
    }

    const auto vertexCount = static_cast<std::uint64_t>(vertices.size());

    for (const auto index : indices) {
        if (static_cast<std::uint64_t>(index) >= vertexCount) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "MeshUpload: index exceeds vertex buffer bounds");
        }
    }

    // 5. Index count must be divisible by 3 (triangle list)
    if (indices.size() % 3 != 0) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "MeshUpload: index count not divisible by 3");
    }

    // 6. sizeof(StaticMeshVertex) == 48 — static_assert in mesh_resource.h; no runtime check

    // 7. Checked multiplication for byte sizes (no wrap)
    constexpr std::uint64_t kVertexStride = sizeof(duct::resource::StaticMeshVertex);
    if (vertexCount > (std::numeric_limits<std::uint64_t>::max)() / kVertexStride) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "MeshUpload: vertex byte size overflow");
    }

    const auto indexCount = static_cast<std::uint64_t>(indices.size());
    constexpr std::uint64_t kIndexStride = sizeof(std::uint32_t);
    if (indexCount > (std::numeric_limits<std::uint64_t>::max)() / kIndexStride) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "MeshUpload: index byte size overflow");
    }

    // 8-10. Per-submesh validation
    for (const auto& sm : mesh.GetSubMeshes()) {
        const std::uint64_t end =
            static_cast<std::uint64_t>(sm.indexOffset) + static_cast<std::uint64_t>(sm.indexCount);
        if (end > indices.size()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "MeshUpload: submesh range exceeds index buffer");
        }
        if (sm.indexOffset % 3 != 0) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "MeshUpload: submesh indexOffset not divisible by 3");
        }
        if (sm.indexCount % 3 != 0) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "MeshUpload: submesh indexCount not divisible by 3");
        }
    }

    return duct::Result<void>::Ok();
}

// ---------------------------------------------------------------------------
// UploadMeshBuffers
// ---------------------------------------------------------------------------

[[nodiscard]] auto UploadMeshBuffers(duct::rhi::RHIDevice& device,
                                     duct::gpu::GPUResourceBridge& bridge,
                                     const duct::resource::MeshResource& mesh)
    -> duct::Result<GpuMeshBuffers> {
    // 1. Validate
    auto validation = ValidateMeshForUpload(mesh);
    if (validation.IsErr()) {
        return duct::Result<GpuMeshBuffers>::Err(validation.GetError(),
                                                 std::string(validation.GetMessage()));
    }

    // 2. Get data spans
    auto vertices = mesh.GetVertices();
    auto indices = mesh.GetIndices();
    auto vertexBytes = std::as_bytes(vertices);
    auto indexBytes = std::as_bytes(indices);

    // 3-4. Create GPU-only vertex buffer
    rhi::BufferDesc vbDesc{};
    vbDesc.size = vertexBytes.size();
    vbDesc.usage =
        rhi::BufferUsage::Vertex | rhi::BufferUsage::Storage | rhi::BufferUsage::TransferDst;
    vbDesc.memoryUsage = rhi::MemoryUsage::GpuOnly;
    vbDesc.debugName = "mesh_vertex_buffer";

    auto vbResult = device.CreateBuffer(vbDesc);
    if (vbResult.IsErr()) {
        return duct::Result<GpuMeshBuffers>::Err(vbResult.GetError(),
                                                 std::string(vbResult.GetMessage()));
    }
    auto vb = std::move(vbResult).Unwrap();

    // 5-6. Create GPU-only index buffer
    rhi::BufferDesc ibDesc{};
    ibDesc.size = indexBytes.size();
    ibDesc.usage =
        rhi::BufferUsage::Index | rhi::BufferUsage::Storage | rhi::BufferUsage::TransferDst;
    ibDesc.memoryUsage = rhi::MemoryUsage::GpuOnly;
    ibDesc.debugName = "mesh_index_buffer";

    auto ibResult = device.CreateBuffer(ibDesc);
    if (ibResult.IsErr()) {
        device.DestroyBuffer(vb);
        return duct::Result<GpuMeshBuffers>::Err(ibResult.GetError(),
                                                 std::string(ibResult.GetMessage()));
    }
    auto ib = std::move(ibResult).Unwrap();

    // 7. Upload vertex data
    auto uploadVbResult = bridge.UploadBuffer({vb, 0, vertexBytes});
    if (uploadVbResult.IsErr()) {
        device.DestroyBuffer(vb);
        device.DestroyBuffer(ib);
        return duct::Result<GpuMeshBuffers>::Err(uploadVbResult.GetError(),
                                                 std::string(uploadVbResult.GetMessage()));
    }

    // 8. Upload index data
    auto uploadIbResult = bridge.UploadBuffer({ib, 0, indexBytes});
    if (uploadIbResult.IsErr()) {
        device.DestroyBuffer(vb);
        device.DestroyBuffer(ib);
        return duct::Result<GpuMeshBuffers>::Err(uploadIbResult.GetError(),
                                                 std::string(uploadIbResult.GetMessage()));
    }

    // 9. Build submesh list
    std::vector<GpuSubMeshRange> subMeshes;
    if (!mesh.GetSubMeshes().empty()) {
        subMeshes.reserve(mesh.GetSubMeshes().size());
        for (const auto& sm : mesh.GetSubMeshes()) {
            subMeshes.push_back(GpuSubMeshRange{sm.indexOffset, sm.indexCount, sm.materialSlot});
        }
    } else {
        subMeshes.push_back(GpuSubMeshRange{0, static_cast<std::uint32_t>(indices.size()), 0});
    }

    // 10. Return assembled buffers
    GpuMeshBuffers result{};
    result.vertexBuffer = vb;
    result.indexBuffer = ib;
    result.vertexCount = mesh.GetVertexCount();
    result.indexCount = mesh.GetIndexCount();
    result.subMeshes = std::move(subMeshes);
    result.boundingBox = mesh.GetBoundingBox();

    return duct::Result<GpuMeshBuffers>::Ok(std::move(result));
}

} // namespace duct::gpu_upload
