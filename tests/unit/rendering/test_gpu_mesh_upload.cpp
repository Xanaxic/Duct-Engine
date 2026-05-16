#include "engine/rendering/gpu_upload/mesh_upload.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using duct::ErrorCode;
using duct::math::float3;
using duct::resource::MeshResource;
using duct::resource::StaticMeshVertex;
using duct::rhi::BufferDesc;
using duct::rhi::BufferHandle;
using duct::rhi::BufferInfo;
using duct::rhi::BufferUsage;
using duct::rhi::MemoryUsage;
using duct::tests::rendering::MockDevice;


[[nodiscard]] auto MakeTriangleMesh() -> MeshResource {
    return MeshResource(
        std::vector<StaticMeshVertex>{
            {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        },
        std::vector<std::uint32_t>{0, 1, 2});
}

// ===========================================================================
// ValidateMeshForUpload
// ===========================================================================

void TestValidateMeshValid() {
    assert(duct::gpu_upload::ValidateMeshForUpload(MakeTriangleMesh()).IsOk());
}

void TestValidateMeshEmptyVertices() {
    MeshResource mesh({}, {0, 1, 2});
    auto r = duct::gpu_upload::ValidateMeshForUpload(mesh);
    assert(r.IsErr() && r.GetError() == ErrorCode::InvalidData);
}

void TestValidateMeshEmptyIndices() {
    MeshResource mesh(
        std::vector<StaticMeshVertex>{
            {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        },
        std::vector<std::uint32_t>{});
    auto r = duct::gpu_upload::ValidateMeshForUpload(mesh);
    assert(r.IsErr() && r.GetError() == ErrorCode::InvalidData);
}

void TestValidateMeshIndexCountNotDiv3() {
    MeshResource mesh(
        std::vector<StaticMeshVertex>{
            {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        },
        std::vector<std::uint32_t>{0, 1, 2, 0});
    auto r = duct::gpu_upload::ValidateMeshForUpload(mesh);
    assert(r.IsErr() && r.GetError() == ErrorCode::InvalidData);
}

void TestValidateMeshIndexOutOfBounds() {
    MeshResource mesh(
        std::vector<StaticMeshVertex>{
            {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        },
        std::vector<std::uint32_t>{0, 1, 3});
    auto r = duct::gpu_upload::ValidateMeshForUpload(mesh);
    assert(r.IsErr() && r.GetError() == ErrorCode::InvalidData);
}

void TestValidateMeshSubmeshOffsetNotDiv3() {
    std::vector<StaticMeshVertex> verts = {
        {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{1.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
    };
    std::vector<std::uint32_t> idx = {0, 1, 2, 2, 1, 3};
    std::vector<MeshResource::SubMesh> sm = {{1, 3, 0}};
    MeshResource mesh(std::move(verts), std::move(idx), std::move(sm));
    auto r = duct::gpu_upload::ValidateMeshForUpload(mesh);
    assert(r.IsErr() && r.GetError() == ErrorCode::InvalidData);
}

void TestValidateMeshSubmeshCountNotDiv3() {
    std::vector<StaticMeshVertex> verts = {
        {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
    };
    std::vector<MeshResource::SubMesh> sm = {{0, 2, 0}};
    MeshResource mesh(std::move(verts), std::vector<std::uint32_t>{0, 1, 2}, std::move(sm));
    auto r = duct::gpu_upload::ValidateMeshForUpload(mesh);
    assert(r.IsErr() && r.GetError() == ErrorCode::InvalidData);
}

void TestValidateMeshEmptySubmeshesOk() {
    assert(duct::gpu_upload::ValidateMeshForUpload(MakeTriangleMesh()).IsOk());
}

// ===========================================================================
// UploadMeshBuffers
// ===========================================================================

void TestUploadSuccess() {
    MockDevice device;
    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(device);
    assert(bridgeResult.IsOk());
    auto bridge = std::move(bridgeResult).Unwrap();

    auto mesh = MakeTriangleMesh();
    auto result = duct::gpu_upload::UploadMeshBuffers(device, *bridge, mesh);
    assert(result.IsOk());
    auto buffers = std::move(result).Unwrap();

    assert(buffers.vertexBuffer.IsValid());
    assert(buffers.indexBuffer.IsValid());
    assert(buffers.vertexCount == mesh.GetVertexCount());
    assert(buffers.indexCount == mesh.GetIndexCount());
    assert(buffers.subMeshes.size() == 1);

    // Verify vertex bytes.
    auto& vbMock = device.GetMockBuffer(buffers.vertexBuffer);
    assert(!vbMock.destroyed);
    auto vertexBytes = std::as_bytes(mesh.GetVertices());
    assert(std::memcmp(vbMock.storage.data(), vertexBytes.data(), vertexBytes.size()) == 0);

    // Verify index bytes.
    auto& ibMock = device.GetMockBuffer(buffers.indexBuffer);
    assert(!ibMock.destroyed);
    auto indexBytes = std::as_bytes(mesh.GetIndices());
    assert(std::memcmp(ibMock.storage.data(), indexBytes.data(), indexBytes.size()) == 0);
}

void TestUploadVertexBufferUsage() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    auto result = duct::gpu_upload::UploadMeshBuffers(device, *bridge, MakeTriangleMesh());
    assert(result.IsOk());
    auto buffers = std::move(result).Unwrap();
    auto vbUsage = device.GetMockBuffer(buffers.vertexBuffer).desc.usage;
    assert(duct::rhi::HasAnyFlag(vbUsage, BufferUsage::Vertex));
    assert(duct::rhi::HasAnyFlag(vbUsage, BufferUsage::Storage));
    assert(duct::rhi::HasAnyFlag(vbUsage, BufferUsage::TransferDst));
}

void TestUploadIndexBufferUsage() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    auto result = duct::gpu_upload::UploadMeshBuffers(device, *bridge, MakeTriangleMesh());
    assert(result.IsOk());
    auto buffers = std::move(result).Unwrap();
    auto ibUsage = device.GetMockBuffer(buffers.indexBuffer).desc.usage;
    assert(duct::rhi::HasAnyFlag(ibUsage, BufferUsage::Index));
    assert(duct::rhi::HasAnyFlag(ibUsage, BufferUsage::Storage));
    assert(duct::rhi::HasAnyFlag(ibUsage, BufferUsage::TransferDst));
}

void TestUploadIndexBufferCreateFailureRollback() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    device.SetFailCreateOnCall(2);
    auto result = duct::gpu_upload::UploadMeshBuffers(device, *bridge, MakeTriangleMesh());
    assert(result.IsErr());
    assert(device.GetMockBuffer(BufferHandle(1, 1)).destroyed);
}

void TestUploadVertexUploadFailureRollback() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    device.SetFailWriteOnCall(1);
    auto result = duct::gpu_upload::UploadMeshBuffers(device, *bridge, MakeTriangleMesh());
    assert(result.IsErr() && result.GetError() == ErrorCode::InvalidData);
    assert(device.GetMockBuffer(BufferHandle(1, 1)).destroyed);
    assert(device.GetMockBuffer(BufferHandle(2, 1)).destroyed);
}

void TestUploadIndexUploadFailureRollback() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    device.SetFailWriteOnCall(2);
    auto result = duct::gpu_upload::UploadMeshBuffers(device, *bridge, MakeTriangleMesh());
    assert(result.IsErr() && result.GetError() == ErrorCode::InvalidData);
    assert(device.GetMockBuffer(BufferHandle(1, 1)).destroyed);
    assert(device.GetMockBuffer(BufferHandle(2, 1)).destroyed);
}

void TestUploadEmptySubmeshesSynthesizesFullRange() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    auto mesh = MakeTriangleMesh();
    auto result = duct::gpu_upload::UploadMeshBuffers(device, *bridge, mesh);
    assert(result.IsOk());
    auto buffers = std::move(result).Unwrap();
    assert(buffers.subMeshes.size() == 1);
    assert(buffers.subMeshes[0].indexOffset == 0);
    assert(buffers.subMeshes[0].indexCount == mesh.GetIndexCount());
    assert(buffers.subMeshes[0].materialSlot == 0);
}

// ===========================================================================
// GpuMeshBuffers
// ===========================================================================

void TestGpuMeshBuffersNonCopyable() {
    static_assert(!std::is_copy_constructible_v<duct::gpu_upload::GpuMeshBuffers>);
    static_assert(!std::is_copy_assignable_v<duct::gpu_upload::GpuMeshBuffers>);
}

void TestGpuMeshBuffersMoveConstructible() {
    static_assert(std::is_move_constructible_v<duct::gpu_upload::GpuMeshBuffers>);
    duct::gpu_upload::GpuMeshBuffers src{};
    src.vertexBuffer = BufferHandle(5, 1);
    src.indexBuffer = BufferHandle(7, 2);
    src.vertexCount = 100;
    src.indexCount = 300;
    src.subMeshes.push_back({0, 300, 2});
    duct::gpu_upload::GpuMeshBuffers dst(std::move(src));
    assert(!src.vertexBuffer.IsValid());
    assert(!src.indexBuffer.IsValid());
    assert(src.vertexCount == 0);
    assert(src.indexCount == 0);
    assert(src.subMeshes.empty());
    assert(dst.vertexBuffer == BufferHandle(5, 1));
    assert(dst.indexBuffer == BufferHandle(7, 2));
}

void TestGpuMeshBuffersMoveAssignDeleted() {
    static_assert(!std::is_move_assignable_v<duct::gpu_upload::GpuMeshBuffers>);
}

void TestDestroyMeshBuffersResets() {
    MockDevice device;

    BufferDesc vbDesc{};
    vbDesc.size = static_cast<std::uint64_t>(48) * 3;
    vbDesc.usage = BufferUsage::Vertex | BufferUsage::Storage | BufferUsage::TransferDst;
    vbDesc.memoryUsage = MemoryUsage::GpuOnly;
    auto vb = std::move(device.CreateBuffer(vbDesc).Unwrap());

    BufferDesc ibDesc{};
    ibDesc.size = static_cast<std::uint64_t>(4) * 3;
    ibDesc.usage = BufferUsage::Index | BufferUsage::Storage | BufferUsage::TransferDst;
    ibDesc.memoryUsage = MemoryUsage::GpuOnly;
    auto ib = std::move(device.CreateBuffer(ibDesc).Unwrap());

    duct::gpu_upload::GpuMeshBuffers buffers{};
    buffers.vertexBuffer = vb;
    buffers.indexBuffer = ib;
    buffers.vertexCount = 3;
    buffers.indexCount = 3;

    duct::gpu_upload::DestroyMeshBuffers(device, buffers);

    assert(!buffers.vertexBuffer.IsValid());
    assert(!buffers.indexBuffer.IsValid());
    assert(buffers.vertexCount == 0);
    assert(buffers.indexCount == 0);
    assert(buffers.subMeshes.empty());
    assert(device.GetDestroyedCount() >= 2);
    assert(device.GetMockBuffer(vb).destroyed);
    assert(device.GetMockBuffer(ib).destroyed);
}

} // namespace

int main() {
    TestValidateMeshValid();
    TestValidateMeshEmptyVertices();
    TestValidateMeshEmptyIndices();
    TestValidateMeshIndexCountNotDiv3();
    TestValidateMeshIndexOutOfBounds();
    TestValidateMeshSubmeshOffsetNotDiv3();
    TestValidateMeshSubmeshCountNotDiv3();
    TestValidateMeshEmptySubmeshesOk();

    TestUploadSuccess();
    TestUploadVertexBufferUsage();
    TestUploadIndexBufferUsage();
    TestUploadIndexBufferCreateFailureRollback();
    TestUploadVertexUploadFailureRollback();
    TestUploadIndexUploadFailureRollback();
    TestUploadEmptySubmeshesSynthesizesFullRange();

    TestGpuMeshBuffersNonCopyable();
    TestGpuMeshBuffersMoveConstructible();
    TestGpuMeshBuffersMoveAssignDeleted();
    TestDestroyMeshBuffersResets();

    return 0;
}
