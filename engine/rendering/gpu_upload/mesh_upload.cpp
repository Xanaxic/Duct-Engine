#include "engine/rendering/gpu_upload/mesh_upload.h"

#include "engine/core/error/assert.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <utility>

namespace duct::gpu_upload {

namespace {

[[nodiscard]] auto RetireBufferWithToken(duct::gpu_runtime::GpuRuntime& gpuRuntime,
                                         duct::rhi::BufferHandle handle,
                                         duct::rhi::GpuRetirementToken token)
    -> duct::Result<void> {
    if (!handle.IsValid()) {
        return duct::Result<void>::Ok();
    }
    auto retireResult = gpuRuntime.RetireBuffer(handle, token);
    if (retireResult.IsErr()) {
        return retireResult;
    }
    gpuRuntime.CollectRetired();
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto RetireBufferAfterAlreadyCompletedWork(
    duct::gpu_runtime::GpuRuntime& gpuRuntime, duct::rhi::BufferHandle handle,
    const char* debugName) -> duct::Result<void> {
    if (!handle.IsValid()) {
        return duct::Result<void>::Ok();
    }
    auto tokenResult = gpuRuntime.GetDevice()
                           .IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
                               duct::rhi::GpuQueueClass::Graphics, debugName);
    if (tokenResult.IsErr()) {
        return duct::Result<void>::Err(tokenResult.GetError(),
                                       std::string(tokenResult.GetMessage()));
    }
    return RetireBufferWithToken(gpuRuntime, handle, tokenResult.Unwrap());
}

void RetireBufferOrFatal(duct::gpu_runtime::GpuRuntime& gpuRuntime,
                         duct::rhi::BufferHandle handle,
                         const char* debugName) noexcept {
    auto retireResult = RetireBufferAfterAlreadyCompletedWork(gpuRuntime, handle, debugName);
    if (retireResult.IsErr()) {
        Fatal("GpuMeshUpload", retireResult.GetMessage());
    }
}

} // namespace

// ---------------------------------------------------------------------------
// GpuMeshBuffers move constructor
// ---------------------------------------------------------------------------

GpuMeshBuffers::GpuMeshBuffers(GpuMeshBuffers&& other) noexcept
    : vertexBuffer(other.vertexBuffer), indexBuffer(other.indexBuffer),
      vertexCount(other.vertexCount), indexCount(other.indexCount),
      residentByteSize(other.residentByteSize), subMeshes(std::move(other.subMeshes)),
      boundingBox(other.boundingBox) {
    other.vertexBuffer.Reset();
    other.indexBuffer.Reset();
    other.vertexCount = 0;
    other.indexCount = 0;
    other.residentByteSize = 0;
    other.subMeshes.clear();
    other.boundingBox = duct::math::AABB{};
}

// ---------------------------------------------------------------------------
// DestroyMeshBuffers
// ---------------------------------------------------------------------------

void DestroyMeshBuffers(duct::gpu_runtime::GpuRuntime& gpuRuntime,
                        GpuMeshBuffers& buffers) noexcept {
    const auto vertexBuffer = buffers.vertexBuffer;
    const auto indexBuffer = buffers.indexBuffer;

    if (vertexBuffer.IsValid()) {
        RetireBufferOrFatal(gpuRuntime, vertexBuffer, "mesh_vertex_buffer_destroy");
        buffers.vertexBuffer.Reset();
    }
    if (indexBuffer.IsValid() && indexBuffer != vertexBuffer) {
        RetireBufferOrFatal(gpuRuntime, indexBuffer, "mesh_index_buffer_destroy");
        buffers.indexBuffer.Reset();
    }
    buffers.indexBuffer.Reset();
    buffers.vertexCount = 0;
    buffers.indexCount = 0;
    buffers.residentByteSize = 0;
    buffers.subMeshes.clear();
    buffers.boundingBox = duct::math::AABB{};
}

// ---------------------------------------------------------------------------
// ValidateMeshForUpload
// ---------------------------------------------------------------------------

[[nodiscard]] auto ValidateMeshForUpload(const duct::resource::MeshResource& mesh)
    -> duct::Result<void> {
    auto schemaValidation = duct::resource::ValidateMeshAsset(mesh);
    if (schemaValidation.IsErr()) {
        return duct::Result<void>::Err(schemaValidation.GetError(),
                                       "MeshUpload: " + std::string(schemaValidation.GetMessage()));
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

[[nodiscard]] auto UploadMeshBuffers(duct::gpu_runtime::GpuRuntime& gpuRuntime,
                                     const duct::resource::MeshResource& mesh)
    -> duct::Result<GpuMeshBuffers> {
    // 1. Validate
    auto validation = ValidateMeshForUpload(mesh);
    if (validation.IsErr()) {
        return duct::Result<GpuMeshBuffers>::Err(validation.GetError(),
                                                 std::string(validation.GetMessage()));
    }

    // 2. Get data spans
    auto indices = mesh.GetIndices();
    auto vertexBytes = mesh.GetStaticVertexBytes();
    auto indexBytes = std::as_bytes(indices);

    // 3-4. Create GPU-only vertex buffer
    rhi::BufferDesc vbDesc{};
    vbDesc.size = vertexBytes.size();
    vbDesc.usage =
        rhi::BufferUsage::Vertex | rhi::BufferUsage::Storage | rhi::BufferUsage::TransferDst;
    vbDesc.memoryUsage = rhi::MemoryUsage::GpuOnly;
    vbDesc.debugName = "mesh_vertex_buffer";

    auto vbResult = gpuRuntime.CreateBuffer(vbDesc);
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

    auto ibResult = gpuRuntime.CreateBuffer(ibDesc);
    if (ibResult.IsErr()) {
        auto retireResult =
            RetireBufferAfterAlreadyCompletedWork(gpuRuntime, vb, "mesh_vertex_buffer_rollback");
        if (retireResult.IsErr()) {
            return duct::Result<GpuMeshBuffers>::Err(retireResult.GetError(),
                                                     std::string(retireResult.GetMessage()));
        }
        return duct::Result<GpuMeshBuffers>::Err(ibResult.GetError(),
                                                 std::string(ibResult.GetMessage()));
    }
    auto ib = std::move(ibResult).Unwrap();

    // 7. Upload vertex data
    auto uploadVbResult = gpuRuntime.UploadBuffer(duct::gpu_runtime::GpuBufferUploadRequest{
        .dst = vb,
        .dstOffset = 0,
        .data = vertexBytes,
        .debugName = "mesh_vertex_buffer_upload",
    });
    if (uploadVbResult.IsErr()) {
        auto retireVbResult =
            RetireBufferAfterAlreadyCompletedWork(gpuRuntime, vb, "mesh_vertex_buffer_rollback");
        if (retireVbResult.IsErr()) {
            return duct::Result<GpuMeshBuffers>::Err(retireVbResult.GetError(),
                                                     std::string(retireVbResult.GetMessage()));
        }
        auto retireIbResult =
            RetireBufferAfterAlreadyCompletedWork(gpuRuntime, ib, "mesh_index_buffer_rollback");
        if (retireIbResult.IsErr()) {
            return duct::Result<GpuMeshBuffers>::Err(retireIbResult.GetError(),
                                                     std::string(retireIbResult.GetMessage()));
        }
        return duct::Result<GpuMeshBuffers>::Err(uploadVbResult.GetError(),
                                                 std::string(uploadVbResult.GetMessage()));
    }
    auto consumeVbResult = gpuRuntime.ConsumeUpload(uploadVbResult.Unwrap());
    if (consumeVbResult.IsErr()) {
        auto retireVbResult =
            RetireBufferAfterAlreadyCompletedWork(gpuRuntime, vb, "mesh_vertex_buffer_rollback");
        if (retireVbResult.IsErr()) {
            return duct::Result<GpuMeshBuffers>::Err(retireVbResult.GetError(),
                                                     std::string(retireVbResult.GetMessage()));
        }
        auto retireIbResult =
            RetireBufferAfterAlreadyCompletedWork(gpuRuntime, ib, "mesh_index_buffer_rollback");
        if (retireIbResult.IsErr()) {
            return duct::Result<GpuMeshBuffers>::Err(retireIbResult.GetError(),
                                                     std::string(retireIbResult.GetMessage()));
        }
        return duct::Result<GpuMeshBuffers>::Err(consumeVbResult.GetError(),
                                                 std::string(consumeVbResult.GetMessage()));
    }

    // 8. Upload index data
    auto uploadIbResult = gpuRuntime.UploadBuffer(duct::gpu_runtime::GpuBufferUploadRequest{
        .dst = ib,
        .dstOffset = 0,
        .data = indexBytes,
        .debugName = "mesh_index_buffer_upload",
    });
    if (uploadIbResult.IsErr()) {
        auto retireVbResult =
            RetireBufferAfterAlreadyCompletedWork(gpuRuntime, vb, "mesh_vertex_buffer_rollback");
        if (retireVbResult.IsErr()) {
            return duct::Result<GpuMeshBuffers>::Err(retireVbResult.GetError(),
                                                     std::string(retireVbResult.GetMessage()));
        }
        auto retireIbResult =
            RetireBufferAfterAlreadyCompletedWork(gpuRuntime, ib, "mesh_index_buffer_rollback");
        if (retireIbResult.IsErr()) {
            return duct::Result<GpuMeshBuffers>::Err(retireIbResult.GetError(),
                                                     std::string(retireIbResult.GetMessage()));
        }
        return duct::Result<GpuMeshBuffers>::Err(uploadIbResult.GetError(),
                                                 std::string(uploadIbResult.GetMessage()));
    }
    auto consumeIbResult = gpuRuntime.ConsumeUpload(uploadIbResult.Unwrap());
    if (consumeIbResult.IsErr()) {
        auto retireVbResult =
            RetireBufferAfterAlreadyCompletedWork(gpuRuntime, vb, "mesh_vertex_buffer_rollback");
        if (retireVbResult.IsErr()) {
            return duct::Result<GpuMeshBuffers>::Err(retireVbResult.GetError(),
                                                     std::string(retireVbResult.GetMessage()));
        }
        auto retireIbResult =
            RetireBufferAfterAlreadyCompletedWork(gpuRuntime, ib, "mesh_index_buffer_rollback");
        if (retireIbResult.IsErr()) {
            return duct::Result<GpuMeshBuffers>::Err(retireIbResult.GetError(),
                                                     std::string(retireIbResult.GetMessage()));
        }
        return duct::Result<GpuMeshBuffers>::Err(consumeIbResult.GetError(),
                                                 std::string(consumeIbResult.GetMessage()));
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
    result.residentByteSize = vertexBytes.size() + indexBytes.size();
    result.subMeshes = std::move(subMeshes);
    result.boundingBox = mesh.GetBoundingBox();

    return duct::Result<GpuMeshBuffers>::Ok(std::move(result));
}

} // namespace duct::gpu_upload
