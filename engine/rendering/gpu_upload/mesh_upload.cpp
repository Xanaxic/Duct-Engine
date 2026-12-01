#include "engine/rendering/gpu_upload/mesh_upload.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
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

void RetireBufferOrFatal(duct::gpu_runtime::Runtime& gpuRuntime, duct::rhi::BufferHandle handle,
                         const char* debugName) noexcept {
    auto retireResult = duct::gpu_runtime::RetireAfterCompletedWork(gpuRuntime, handle, debugName);
    if (retireResult.IsErr()) {
        Fatal("GpuMeshUpload", retireResult.GetError().Message());
    }
}

[[nodiscard]] auto AttachRetireFailure(duct::Error error, duct::gpu_runtime::Runtime& gpuRuntime,
                                       duct::rhi::BufferHandle handle, const char* debugName)
    -> duct::Error {
    auto retireResult = duct::gpu_runtime::RetireAfterCompletedWork(gpuRuntime, handle, debugName);
    if (retireResult.IsErr()) {
        error = std::move(error).WithRelated(
            std::move(retireResult)
                .TakeError()
                .WithContext(std::string(debugName) + " cleanup failed"));
    }
    return error;
}

} // namespace

// ---------------------------------------------------------------------------
// MeshBuffers move constructor
// ---------------------------------------------------------------------------

MeshBuffers::MeshBuffers(MeshBuffers&& other) noexcept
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

void DestroyMeshBuffers(duct::gpu_runtime::Runtime& gpuRuntime, MeshBuffers& buffers) noexcept {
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
    DUCT_TRY(duct::resource::ValidateMeshAsset(mesh), "MeshUpload");
    return duct::Result<void>::Ok();
}

// ---------------------------------------------------------------------------
// UploadMeshBuffers
// ---------------------------------------------------------------------------

[[nodiscard]] auto AllocateMeshBuffers(duct::gpu_runtime::Runtime& gpuRuntime,
                                       const duct::resource::MeshResource& mesh)
    -> duct::Result<MeshBuffers> {
    // 1. Validate
    auto validation = ValidateMeshForUpload(mesh);
    if (validation.IsErr()) {
        return duct::Result<MeshBuffers>::Err(std::move(validation).TakeError());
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

    const auto rayUsage = gpuRuntime.GetDevice().GetFeatureProfile().supportsInlineRayQuery
                              ? rhi::BufferUsage::AccelerationStructureBuildInput |
                                    rhi::BufferUsage::DeviceAddressable
                              : rhi::BufferUsage::None;
    vbDesc.usage = vbDesc.usage | rayUsage;

    DUCT_TRY_ASSIGN(auto vb, gpuRuntime.CreateBuffer(vbDesc));

    // 5-6. Create GPU-only index buffer
    rhi::BufferDesc ibDesc{};
    ibDesc.size = indexBytes.size();
    ibDesc.usage =
        rhi::BufferUsage::Index | rhi::BufferUsage::Storage | rhi::BufferUsage::TransferDst;
    ibDesc.usage = ibDesc.usage | rayUsage;
    ibDesc.memoryUsage = rhi::MemoryUsage::GpuOnly;
    ibDesc.debugName = "mesh_index_buffer";

    auto ibResult = gpuRuntime.CreateBuffer(ibDesc);
    if (ibResult.IsErr()) {
        return duct::Result<MeshBuffers>::Err(AttachRetireFailure(
            std::move(ibResult).TakeError(), gpuRuntime, vb, "mesh_vertex_buffer_rollback"));
    }
    auto ib = std::move(ibResult).Unwrap();

    // 9. Build submesh list
    std::vector<SubMeshRange> subMeshes;
    if (!mesh.GetSubMeshes().empty()) {
        subMeshes.reserve(mesh.GetSubMeshes().size());
        for (const auto& sm : mesh.GetSubMeshes()) {
            subMeshes.push_back(SubMeshRange{sm.indexOffset, sm.indexCount, sm.materialSlot});
        }
    } else {
        subMeshes.push_back(SubMeshRange{0, static_cast<std::uint32_t>(indices.size()), 0});
    }

    // 10. Return assembled buffers
    MeshBuffers result{};
    result.vertexBuffer = vb;
    result.indexBuffer = ib;
    result.vertexCount = mesh.GetVertexCount();
    result.indexCount = mesh.GetIndexCount();
    result.residentByteSize = vertexBytes.size() + indexBytes.size();
    result.subMeshes = std::move(subMeshes);
    result.boundingBox = mesh.GetBoundingBox();

    return duct::Result<MeshBuffers>::Ok(std::move(result));
}

[[nodiscard]] auto UploadMeshBuffers(duct::gpu_runtime::Runtime& gpuRuntime,
                                     const duct::resource::MeshResource& mesh,
                                     duct::gpu_runtime::UploadBatch* batch)
    -> duct::Result<MeshBuffers> {
    DUCT_TRY_ASSIGN(auto buffers, AllocateMeshBuffers(gpuRuntime, mesh));
    const auto vb = buffers.vertexBuffer;
    const auto ib = buffers.indexBuffer;
    const auto vertexBytes = mesh.GetStaticVertexBytes();
    const auto indexBytes = std::as_bytes(mesh.GetIndices());
    const auto queueOrUpload =
        [&](const duct::gpu_runtime::BufferUploadRequest& request) -> duct::Result<void> {
        if (batch != nullptr) {
            return gpuRuntime.QueueUpload(*batch, request);
        }
        return gpuRuntime.UploadBuffer(request).AndThen(
            [&](auto token) { return gpuRuntime.ConsumeUpload(token); });
    };
    auto uploadVbResult = queueOrUpload(duct::gpu_runtime::BufferUploadRequest{
        .dst = vb,
        .dstOffset = 0,
        .data = vertexBytes,
        .debugName = "mesh_vertex_buffer_upload",
    });
    if (uploadVbResult.IsErr()) {
        auto error = AttachRetireFailure(std::move(uploadVbResult).TakeError(), gpuRuntime, vb,
                                         "mesh_vertex_buffer_rollback");
        error = AttachRetireFailure(std::move(error), gpuRuntime, ib, "mesh_index_buffer_rollback");
        return duct::Result<MeshBuffers>::Err(std::move(error));
    }
    auto uploadIbResult = queueOrUpload(duct::gpu_runtime::BufferUploadRequest{
        .dst = ib,
        .dstOffset = 0,
        .data = indexBytes,
        .debugName = "mesh_index_buffer_upload",
    });
    if (uploadIbResult.IsErr()) {
        auto error = AttachRetireFailure(std::move(uploadIbResult).TakeError(), gpuRuntime, vb,
                                         "mesh_vertex_buffer_rollback");
        error = AttachRetireFailure(std::move(error), gpuRuntime, ib, "mesh_index_buffer_rollback");
        return duct::Result<MeshBuffers>::Err(std::move(error));
    }

    return duct::Result<MeshBuffers>::Ok(std::move(buffers));
}

} // namespace duct::gpu_upload
