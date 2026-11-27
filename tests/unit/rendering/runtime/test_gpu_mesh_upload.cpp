#include "engine/rendering/gpu_upload/mesh_upload.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <gtest/gtest.h>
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

[[nodiscard]] auto CreateRuntime(MockDevice& device) -> duct::gpu_runtime::Runtime {
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    EXPECT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    return std::move(runtimeResult).Unwrap();
}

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

TEST(GpuMeshUpload, ValidateMeshValid) {
    EXPECT_TRUE(duct::gpu_upload::ValidateMeshForUpload(MakeTriangleMesh()).IsOk());
}

TEST(GpuMeshUpload, ValidateMeshEmptyVertices) {
    MeshResource mesh({}, {0, 1, 2});
    auto r = duct::gpu_upload::ValidateMeshForUpload(mesh);
    EXPECT_TRUE(r.IsErr() && r.GetError().Code() == ErrorCode::InvalidData);
}

TEST(GpuMeshUpload, ValidateMeshEmptyIndices) {
    MeshResource mesh(
        std::vector<StaticMeshVertex>{
            {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        },
        std::vector<std::uint32_t>{});
    auto r = duct::gpu_upload::ValidateMeshForUpload(mesh);
    EXPECT_TRUE(r.IsErr() && r.GetError().Code() == ErrorCode::InvalidData);
}

TEST(GpuMeshUpload, ValidateMeshIndexCountNotDiv3) {
    MeshResource mesh(
        std::vector<StaticMeshVertex>{
            {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        },
        std::vector<std::uint32_t>{0, 1, 2, 0});
    auto r = duct::gpu_upload::ValidateMeshForUpload(mesh);
    EXPECT_TRUE(r.IsErr() && r.GetError().Code() == ErrorCode::InvalidData);
}

TEST(GpuMeshUpload, ValidateMeshIndexOutOfBounds) {
    MeshResource mesh(
        std::vector<StaticMeshVertex>{
            {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        },
        std::vector<std::uint32_t>{0, 1, 3});
    auto r = duct::gpu_upload::ValidateMeshForUpload(mesh);
    EXPECT_TRUE(r.IsErr() && r.GetError().Code() == ErrorCode::InvalidData);
}

TEST(GpuMeshUpload, ValidateMeshSubmeshOffsetNotDiv3) {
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
    EXPECT_TRUE(r.IsErr() && r.GetError().Code() == ErrorCode::InvalidData);
}

TEST(GpuMeshUpload, ValidateMeshSubmeshCountNotDiv3) {
    std::vector<StaticMeshVertex> verts = {
        {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
    };
    std::vector<MeshResource::SubMesh> sm = {{0, 2, 0}};
    MeshResource mesh(std::move(verts), std::vector<std::uint32_t>{0, 1, 2}, std::move(sm));
    auto r = duct::gpu_upload::ValidateMeshForUpload(mesh);
    EXPECT_TRUE(r.IsErr() && r.GetError().Code() == ErrorCode::InvalidData);
}

TEST(GpuMeshUpload, ValidateMeshEmptySubmeshesOk) {
    EXPECT_TRUE(duct::gpu_upload::ValidateMeshForUpload(MakeTriangleMesh()).IsOk());
}

// ===========================================================================
// UploadMeshBuffers
// ===========================================================================

TEST(GpuMeshUpload, UploadSuccess) {
    MockDevice device;
    auto runtime = CreateRuntime(device);

    auto mesh = MakeTriangleMesh();
    auto result = duct::gpu_upload::UploadMeshBuffers(runtime, mesh);
    ASSERT_TRUE(result.IsOk());
    auto buffers = std::move(result).Unwrap();

    EXPECT_TRUE(buffers.vertexBuffer.IsValid());
    EXPECT_TRUE(buffers.indexBuffer.IsValid());
    EXPECT_TRUE(buffers.vertexCount == mesh.GetVertexCount());
    EXPECT_TRUE(buffers.indexCount == mesh.GetIndexCount());
    EXPECT_TRUE(buffers.residentByteSize ==
                mesh.GetStaticVertexBytes().size() + std::as_bytes(mesh.GetIndices()).size());
    EXPECT_TRUE(buffers.subMeshes.size() == 1);

    // Verify vertex bytes.
    auto& vbMock = device.GetMockBuffer(buffers.vertexBuffer);
    EXPECT_TRUE(!vbMock.destroyed);
    auto vertexBytes = std::as_bytes(mesh.GetVertices());
    EXPECT_TRUE(std::memcmp(vbMock.storage.data(), vertexBytes.data(), vertexBytes.size()) == 0);

    // Verify index bytes.
    auto& ibMock = device.GetMockBuffer(buffers.indexBuffer);
    EXPECT_TRUE(!ibMock.destroyed);
    auto indexBytes = std::as_bytes(mesh.GetIndices());
    EXPECT_TRUE(std::memcmp(ibMock.storage.data(), indexBytes.data(), indexBytes.size()) == 0);
}

TEST(GpuMeshUpload, UploadVertexBufferUsage) {
    MockDevice device;
    auto runtime = CreateRuntime(device);
    auto result = duct::gpu_upload::UploadMeshBuffers(runtime, MakeTriangleMesh());
    ASSERT_TRUE(result.IsOk());
    auto buffers = std::move(result).Unwrap();
    auto vbUsage = device.GetMockBuffer(buffers.vertexBuffer).desc.usage;
    EXPECT_TRUE(duct::rhi::HasAnyFlag(vbUsage, BufferUsage::Vertex));
    EXPECT_TRUE(duct::rhi::HasAnyFlag(vbUsage, BufferUsage::Storage));
    EXPECT_TRUE(duct::rhi::HasAnyFlag(vbUsage, BufferUsage::TransferDst));
}

TEST(GpuMeshUpload, UploadIndexBufferUsage) {
    MockDevice device;
    auto runtime = CreateRuntime(device);
    auto result = duct::gpu_upload::UploadMeshBuffers(runtime, MakeTriangleMesh());
    ASSERT_TRUE(result.IsOk());
    auto buffers = std::move(result).Unwrap();
    auto ibUsage = device.GetMockBuffer(buffers.indexBuffer).desc.usage;
    EXPECT_TRUE(duct::rhi::HasAnyFlag(ibUsage, BufferUsage::Index));
    EXPECT_TRUE(duct::rhi::HasAnyFlag(ibUsage, BufferUsage::Storage));
    EXPECT_TRUE(duct::rhi::HasAnyFlag(ibUsage, BufferUsage::TransferDst));
}

TEST(GpuMeshUpload, UploadIndexBufferCreateFailureRollback) {
    MockDevice device;
    auto runtime = CreateRuntime(device);
    device.SetFailCreateOnCall(2);
    auto result = duct::gpu_upload::UploadMeshBuffers(runtime, MakeTriangleMesh());
    EXPECT_TRUE(result.IsErr());
    EXPECT_TRUE(device.GetMockBuffer(BufferHandle(1, 1)).destroyed);
}

TEST(GpuMeshUpload, UploadVertexUploadFailureRollback) {
    MockDevice device;
    auto runtime = CreateRuntime(device);
    device.SetFailWriteOnCall(1);
    auto result = duct::gpu_upload::UploadMeshBuffers(runtime, MakeTriangleMesh());
    EXPECT_TRUE(result.IsErr() && result.GetError().Code() == ErrorCode::InvalidData);
    EXPECT_TRUE(device.GetMockBuffer(BufferHandle(1, 1)).destroyed);
    EXPECT_TRUE(device.GetMockBuffer(BufferHandle(2, 1)).destroyed);
}

TEST(GpuMeshUpload, UploadIndexUploadFailureRollback) {
    MockDevice device;
    auto runtime = CreateRuntime(device);
    device.SetFailWriteOnCall(2);
    auto result = duct::gpu_upload::UploadMeshBuffers(runtime, MakeTriangleMesh());
    EXPECT_TRUE(result.IsErr() && result.GetError().Code() == ErrorCode::InvalidData);
    EXPECT_TRUE(device.GetMockBuffer(BufferHandle(1, 1)).destroyed);
    EXPECT_TRUE(device.GetMockBuffer(BufferHandle(2, 1)).destroyed);
}

TEST(GpuMeshUpload, IndexCreateCleanupFailureKeepsPrimaryError) {
    MockDevice device;
    auto runtime = CreateRuntime(device);
    device.SetFailCreateOnCall(2);
    device.SetFailNextCompletedToken(true);
    auto result = duct::gpu_upload::UploadMeshBuffers(runtime, MakeTriangleMesh());
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(result.GetError().Message(), "mock: create buffer failure on call");
    ASSERT_EQ(result.GetError().RelatedErrors().size(), 1U);
    EXPECT_EQ(result.GetError().RelatedErrors()[0].Code(), ErrorCode::BackendFailure);
}

TEST(GpuMeshUpload, VertexUploadCleanupFailureKeepsPrimaryErrorAndContinuesCleanup) {
    MockDevice device;
    auto runtime = CreateRuntime(device);
    device.SetFailWriteOnCall(1);
    device.SetFailNextCompletedToken(true);
    auto result = duct::gpu_upload::UploadMeshBuffers(runtime, MakeTriangleMesh());
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(result.GetError().Message(), "mock: write buffer failure on call");
    ASSERT_EQ(result.GetError().RelatedErrors().size(), 1U);
    EXPECT_EQ(result.GetError().RelatedErrors()[0].Code(), ErrorCode::BackendFailure);
    EXPECT_TRUE(device.GetMockBuffer(BufferHandle(2, 1)).destroyed);
}

TEST(GpuMeshUpload, UploadEmptySubmeshesSynthesizesFullRange) {
    MockDevice device;
    auto runtime = CreateRuntime(device);
    auto mesh = MakeTriangleMesh();
    auto result = duct::gpu_upload::UploadMeshBuffers(runtime, mesh);
    ASSERT_TRUE(result.IsOk());
    auto buffers = std::move(result).Unwrap();
    EXPECT_TRUE(buffers.subMeshes.size() == 1);
    EXPECT_TRUE(buffers.subMeshes[0].indexOffset == 0);
    EXPECT_TRUE(buffers.subMeshes[0].indexCount == mesh.GetIndexCount());
    EXPECT_TRUE(buffers.subMeshes[0].materialSlot == 0);
}

// ===========================================================================
// MeshBuffers
// ===========================================================================

TEST(GpuMeshUpload, GpuMeshBuffersNonCopyable) {
    static_assert(!std::is_copy_constructible_v<duct::gpu_upload::MeshBuffers>);
    static_assert(!std::is_copy_assignable_v<duct::gpu_upload::MeshBuffers>);
}

TEST(GpuMeshUpload, GpuMeshBuffersMoveConstructible) {
    static_assert(std::is_move_constructible_v<duct::gpu_upload::MeshBuffers>);
    duct::gpu_upload::MeshBuffers src{};
    src.vertexBuffer = BufferHandle(5, 1);
    src.indexBuffer = BufferHandle(7, 2);
    src.vertexCount = 100;
    src.indexCount = 300;
    src.subMeshes.push_back({0, 300, 2});
    duct::gpu_upload::MeshBuffers dst(std::move(src));
    EXPECT_TRUE(!src.vertexBuffer.IsValid());
    EXPECT_TRUE(!src.indexBuffer.IsValid());
    EXPECT_TRUE(src.vertexCount == 0);
    EXPECT_TRUE(src.indexCount == 0);
    EXPECT_TRUE(src.residentByteSize == 0);
    EXPECT_TRUE(src.subMeshes.empty());
    EXPECT_TRUE(dst.vertexBuffer == BufferHandle(5, 1));
    EXPECT_TRUE(dst.indexBuffer == BufferHandle(7, 2));
}

TEST(GpuMeshUpload, GpuMeshBuffersMoveAssignDeleted) {
    static_assert(!std::is_move_assignable_v<duct::gpu_upload::MeshBuffers>);
}

TEST(GpuMeshUpload, DestroyMeshBuffersResets) {
    MockDevice device;
    auto runtime = CreateRuntime(device);

    BufferDesc vbDesc{};
    vbDesc.size = static_cast<std::uint64_t>(48) * 3;
    vbDesc.usage = BufferUsage::Vertex | BufferUsage::Storage | BufferUsage::TransferDst;
    vbDesc.memoryUsage = MemoryUsage::GpuOnly;
    auto vb = std::move(runtime.CreateBuffer(vbDesc).Unwrap());

    BufferDesc ibDesc{};
    ibDesc.size = static_cast<std::uint64_t>(4) * 3;
    ibDesc.usage = BufferUsage::Index | BufferUsage::Storage | BufferUsage::TransferDst;
    ibDesc.memoryUsage = MemoryUsage::GpuOnly;
    auto ib = std::move(runtime.CreateBuffer(ibDesc).Unwrap());

    duct::gpu_upload::MeshBuffers buffers{};
    buffers.vertexBuffer = vb;
    buffers.indexBuffer = ib;
    buffers.vertexCount = 3;
    buffers.indexCount = 3;

    duct::gpu_upload::DestroyMeshBuffers(runtime, buffers);

    EXPECT_TRUE(!buffers.vertexBuffer.IsValid());
    EXPECT_TRUE(!buffers.indexBuffer.IsValid());
    EXPECT_TRUE(buffers.vertexCount == 0);
    EXPECT_TRUE(buffers.indexCount == 0);
    EXPECT_TRUE(buffers.residentByteSize == 0);
    EXPECT_TRUE(buffers.subMeshes.empty());
    EXPECT_TRUE(device.GetDestroyedCount() >= 2);
    EXPECT_TRUE(device.GetMockBuffer(vb).destroyed);
    EXPECT_TRUE(device.GetMockBuffer(ib).destroyed);
}

} // namespace
