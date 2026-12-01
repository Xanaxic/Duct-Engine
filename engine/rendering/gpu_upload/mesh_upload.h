#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/geometry.h"
#include "engine/rendering/rhi/rhi_handles.h"

#include <cstdint>
#include <vector>

namespace duct::gpu_runtime {
class Runtime;
class UploadBatch;
} // namespace duct::gpu_runtime

namespace duct::resource {
class MeshResource;
}

namespace duct::gpu_upload {

struct SubMeshRange {
    std::uint32_t indexOffset = 0;
    std::uint32_t indexCount = 0;
    std::uint32_t materialSlot = 0;
};

struct MeshBuffers {
    MeshBuffers() = default;
    MeshBuffers(const MeshBuffers&) = delete;
    auto operator=(const MeshBuffers&) -> MeshBuffers& = delete;
    MeshBuffers(MeshBuffers&& other) noexcept;
    auto operator=(MeshBuffers&& other) noexcept -> MeshBuffers& = delete;

    duct::rhi::BufferHandle vertexBuffer{};
    duct::rhi::BufferHandle indexBuffer{};
    std::uint32_t vertexCount = 0;
    std::uint32_t indexCount = 0;
    std::size_t residentByteSize = 0;
    std::vector<SubMeshRange> subMeshes{};
    duct::math::AABB boundingBox{};
};

void DestroyMeshBuffers(duct::gpu_runtime::Runtime& gpuRuntime, MeshBuffers& buffers) noexcept;

[[nodiscard]] auto ValidateMeshForUpload(const duct::resource::MeshResource& mesh)
    -> duct::Result<void>;

[[nodiscard]] auto AllocateMeshBuffers(duct::gpu_runtime::Runtime& gpuRuntime,
                                       const duct::resource::MeshResource& mesh)
    -> duct::Result<MeshBuffers>;

[[nodiscard]] auto UploadMeshBuffers(duct::gpu_runtime::Runtime& gpuRuntime,
                                     const duct::resource::MeshResource& mesh,
                                     duct::gpu_runtime::UploadBatch* batch = nullptr)
    -> duct::Result<MeshBuffers>;

} // namespace duct::gpu_upload
