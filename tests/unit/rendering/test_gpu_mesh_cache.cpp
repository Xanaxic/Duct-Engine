#include "engine/rendering/scene_renderer/gpu_mesh_cache.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <gtest/gtest.h>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using duct::ErrorCode;
using duct::math::float3;
using duct::resource::MeshResource;
using duct::resource::ResourceHandle;
using duct::resource::StaticMeshVertex;
using duct::rhi::BufferDesc;
using duct::rhi::BufferHandle;
using duct::rhi::BufferInfo;
using duct::rhi::BufferUsage;
using duct::rhi::MemoryUsage;
using duct::tests::rendering::MockDevice;

// ===========================================================================
// Helper: create a small triangle mesh
// ===========================================================================

[[nodiscard]] auto MakeTriangleMesh() -> MeshResource {
    return MeshResource(
        std::vector<StaticMeshVertex>{
            {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        },
        std::vector<std::uint32_t>{0, 1, 2});
}

[[nodiscard]] auto MeshResidentBytes(const MeshResource& mesh) -> std::size_t {
    return mesh.GetVertexCount() * sizeof(StaticMeshVertex) +
           mesh.GetIndexCount() * sizeof(std::uint32_t);
}

// ===========================================================================
// Cache miss calls UploadMeshBuffers and stores result
// ===========================================================================

TEST(GpuMeshCache, CacheMissCallsUpload) {
    MockDevice device;
    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(device);
    ASSERT_TRUE(bridgeResult.IsOk());
    auto bridge = std::move(bridgeResult).Unwrap();

    duct::scene_renderer::GpuMeshCache cache(device, *bridge);

    auto mesh = MakeTriangleMesh();
    auto handle = ResourceHandle<MeshResource>{1, 1};

    EXPECT_TRUE(cache.GetEntryCount() == 0);
    EXPECT_TRUE(!cache.HasEntry(handle));

    auto result = cache.GetOrUpload(handle, mesh);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto& buffers = result.Unwrap().get();
    EXPECT_TRUE(buffers.vertexBuffer.IsValid());
    EXPECT_TRUE(buffers.indexBuffer.IsValid());
    EXPECT_TRUE(buffers.vertexCount == mesh.GetVertexCount());
    EXPECT_TRUE(buffers.indexCount == mesh.GetIndexCount());
    EXPECT_TRUE(cache.GetEntryCount() == 1);
    EXPECT_TRUE(cache.GetResidentCount() == 1);
    EXPECT_TRUE(cache.GetResidentBytes() == MeshResidentBytes(mesh));
    EXPECT_TRUE(cache.HasEntry(handle));
}

// ===========================================================================
// Cache hit does not call UploadMeshBuffers again
// ===========================================================================

TEST(GpuMeshCache, CacheHitDoesNotUploadAgain) {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache cache(device, *bridge);

    auto mesh = MakeTriangleMesh();
    auto handle = ResourceHandle<MeshResource>{1, 1};

    auto r1 = cache.GetOrUpload(handle, mesh);
    ASSERT_TRUE(r1.IsOk()) << r1.GetMessage();
    const auto& buf1 = r1.Unwrap().get();
    auto vbuf1 = buf1.vertexBuffer;
    auto ibuf1 = buf1.indexBuffer;
    const auto residentCountBefore = cache.GetResidentCount();
    const auto residentBytesBefore = cache.GetResidentBytes();

    // Same mesh handle again — should be cache hit
    auto r2 = cache.GetOrUpload(handle, mesh);
    ASSERT_TRUE(r2.IsOk()) << r2.GetMessage();
    const auto& buf2 = r2.Unwrap().get();

    // Should return the same buffers (same handle values)
    EXPECT_TRUE(buf2.vertexBuffer == vbuf1);
    EXPECT_TRUE(buf2.indexBuffer == ibuf1);
    EXPECT_TRUE(cache.GetEntryCount() == 1);
    EXPECT_TRUE(cache.GetResidentCount() == residentCountBefore);
    EXPECT_TRUE(cache.GetResidentBytes() == residentBytesBefore);
}

// ===========================================================================
// Upload failure leaves cache unchanged (no entry added)
// ===========================================================================

TEST(GpuMeshCache, UploadFailureLeavesCacheUnchanged) {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache cache(device, *bridge);

    // First upload a mesh to populate cache
    auto mesh1 = MakeTriangleMesh();
    auto handle1 = ResourceHandle<MeshResource>{1, 1};
    auto r1 = cache.GetOrUpload(handle1, mesh1);
    EXPECT_TRUE(r1.IsOk());
    EXPECT_TRUE(cache.GetEntryCount() == 1);
    EXPECT_TRUE(cache.GetResidentCount() == 1);
    EXPECT_TRUE(cache.GetResidentBytes() == MeshResidentBytes(mesh1));

    // Now cause upload failure for a second mesh
    // Fail the first create buffer call so no buffers are created
    device.SetFailNextCreateBuffer(true);

    auto mesh2 = MakeTriangleMesh();
    auto handle2 = ResourceHandle<MeshResource>{2, 1};
    auto r2 = cache.GetOrUpload(handle2, mesh2);
    EXPECT_TRUE(r2.IsErr());

    // Cache should still have only 1 entry (the failed upload didn't add anything)
    EXPECT_TRUE(cache.GetEntryCount() == 1);
    EXPECT_TRUE(cache.GetResidentCount() == 1);
    EXPECT_TRUE(cache.GetResidentBytes() == MeshResidentBytes(mesh1));
    EXPECT_TRUE(cache.HasEntry(handle1));
    EXPECT_TRUE(!cache.HasEntry(handle2));
    // handle1 should still be usable
    auto r3 = cache.GetOrUpload(handle1, mesh1);
    EXPECT_TRUE(r3.IsOk());
}

// ===========================================================================
// DestroyAll destroys all buffers
// ===========================================================================

TEST(GpuMeshCache, DestroyAllDestroysAllBuffers) {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache cache(device, *bridge);

    auto mesh = MakeTriangleMesh();
    auto handle1 = ResourceHandle<MeshResource>{1, 1};
    auto handle2 = ResourceHandle<MeshResource>{2, 1};

    auto r1 = cache.GetOrUpload(handle1, mesh);
    EXPECT_TRUE(r1.IsOk());
    auto r2 = cache.GetOrUpload(handle2, mesh);
    EXPECT_TRUE(r2.IsOk());
    EXPECT_TRUE(cache.GetEntryCount() == 2);

    cache.DestroyAll();

    // Check that buffers were destroyed
    EXPECT_TRUE(device.GetDestroyedCount() >= 2);
    EXPECT_TRUE(cache.GetEntryCount() == 0);
    EXPECT_TRUE(cache.GetResidentCount() == 0);
    EXPECT_TRUE(cache.GetResidentBytes() == 0);
    EXPECT_TRUE(!cache.HasEntry(handle1));
    EXPECT_TRUE(!cache.HasEntry(handle2));
}

// ===========================================================================
// HasEntry returns correct results
// ===========================================================================

TEST(GpuMeshCache, HasEntryCorrectness) {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache cache(device, *bridge);

    auto handle = ResourceHandle<MeshResource>{1, 1};
    EXPECT_TRUE(!cache.HasEntry(handle));

    auto mesh = MakeTriangleMesh();
    auto r = cache.GetOrUpload(handle, mesh);
    EXPECT_TRUE(r.IsOk());
    EXPECT_TRUE(cache.HasEntry(handle));

    // Different handle should not be found
    auto otherHandle = ResourceHandle<MeshResource>{2, 1};
    EXPECT_TRUE(!cache.HasEntry(otherHandle));

    // Handle with same index but different generation
    auto diffGenHandle = ResourceHandle<MeshResource>{1, 2};
    EXPECT_TRUE(!cache.HasEntry(diffGenHandle));
}

// ===========================================================================
// GetEntryCount returns correct count
// ===========================================================================

TEST(GpuMeshCache, GetEntryCount) {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache cache(device, *bridge);

    EXPECT_TRUE(cache.GetEntryCount() == 0);

    auto mesh = MakeTriangleMesh();

    auto r1 = cache.GetOrUpload(ResourceHandle<MeshResource>{1, 1}, mesh);
    EXPECT_TRUE(r1.IsOk());
    EXPECT_TRUE(cache.GetEntryCount() == 1);

    auto r2 = cache.GetOrUpload(ResourceHandle<MeshResource>{2, 1}, mesh);
    EXPECT_TRUE(r2.IsOk());
    EXPECT_TRUE(cache.GetEntryCount() == 2);

    auto r3 = cache.GetOrUpload(ResourceHandle<MeshResource>{3, 1}, mesh);
    EXPECT_TRUE(r3.IsOk());
    EXPECT_TRUE(cache.GetEntryCount() == 3);
}

// ===========================================================================
// GpuMeshCache is non-copyable, non-movable
// ===========================================================================

TEST(GpuMeshCache, GpuMeshCacheNonCopyableNonMovable) {
    static_assert(!std::is_copy_constructible_v<duct::scene_renderer::GpuMeshCache>);
    static_assert(!std::is_copy_assignable_v<duct::scene_renderer::GpuMeshCache>);
    static_assert(!std::is_move_constructible_v<duct::scene_renderer::GpuMeshCache>);
    static_assert(!std::is_move_assignable_v<duct::scene_renderer::GpuMeshCache>);
}

} // namespace
