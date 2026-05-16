#include "engine/rendering/scene_renderer/gpu_mesh_cache.h"

#include "engine/core/error/error_code.h"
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

// ===========================================================================
// Cache miss calls UploadMeshBuffers and stores result
// ===========================================================================

void TestCacheMissCallsUpload() {
    MockDevice device;
    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(device);
    assert(bridgeResult.IsOk());
    auto bridge = std::move(bridgeResult).Unwrap();

    duct::scene_renderer::GpuMeshCache cache(device, *bridge);

    auto mesh = MakeTriangleMesh();
    auto handle = ResourceHandle<MeshResource>{1, 1};

    assert(cache.GetEntryCount() == 0);
    assert(!cache.HasEntry(handle));

    auto result = cache.GetOrUpload(handle, mesh);
    assert(result.IsOk());
    const auto& buffers = result.Unwrap().get();
    assert(buffers.vertexBuffer.IsValid());
    assert(buffers.indexBuffer.IsValid());
    assert(buffers.vertexCount == mesh.GetVertexCount());
    assert(buffers.indexCount == mesh.GetIndexCount());
    assert(cache.GetEntryCount() == 1);
    assert(cache.HasEntry(handle));
}

// ===========================================================================
// Cache hit does not call UploadMeshBuffers again
// ===========================================================================

void TestCacheHitDoesNotUploadAgain() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache cache(device, *bridge);

    auto mesh = MakeTriangleMesh();
    auto handle = ResourceHandle<MeshResource>{1, 1};

    auto r1 = cache.GetOrUpload(handle, mesh);
    assert(r1.IsOk());
    const auto& buf1 = r1.Unwrap().get();
    auto vbuf1 = buf1.vertexBuffer;
    auto ibuf1 = buf1.indexBuffer;

    // Same mesh handle again — should be cache hit
    auto r2 = cache.GetOrUpload(handle, mesh);
    assert(r2.IsOk());
    const auto& buf2 = r2.Unwrap().get();

    // Should return the same buffers (same handle values)
    assert(buf2.vertexBuffer == vbuf1);
    assert(buf2.indexBuffer == ibuf1);
    assert(cache.GetEntryCount() == 1);
}

// ===========================================================================
// Upload failure leaves cache unchanged (no entry added)
// ===========================================================================

void TestUploadFailureLeavesCacheUnchanged() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache cache(device, *bridge);

    // First upload a mesh to populate cache
    auto mesh1 = MakeTriangleMesh();
    auto handle1 = ResourceHandle<MeshResource>{1, 1};
    auto r1 = cache.GetOrUpload(handle1, mesh1);
    assert(r1.IsOk());
    assert(cache.GetEntryCount() == 1);

    // Now cause upload failure for a second mesh
    // Fail the first create buffer call so no buffers are created
    device.SetFailNextCreateBuffer(true);

    auto mesh2 = MakeTriangleMesh();
    auto handle2 = ResourceHandle<MeshResource>{2, 1};
    auto r2 = cache.GetOrUpload(handle2, mesh2);
    assert(r2.IsErr());

    // Cache should still have only 1 entry (the failed upload didn't add anything)
    assert(cache.GetEntryCount() == 1);
    assert(cache.HasEntry(handle1));
    assert(!cache.HasEntry(handle2));
    // handle1 should still be usable
    auto r3 = cache.GetOrUpload(handle1, mesh1);
    assert(r3.IsOk());
}

// ===========================================================================
// DestroyAll destroys all buffers
// ===========================================================================

void TestDestroyAllDestroysAllBuffers() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache cache(device, *bridge);

    auto mesh = MakeTriangleMesh();
    auto handle1 = ResourceHandle<MeshResource>{1, 1};
    auto handle2 = ResourceHandle<MeshResource>{2, 1};

    auto r1 = cache.GetOrUpload(handle1, mesh);
    assert(r1.IsOk());
    auto r2 = cache.GetOrUpload(handle2, mesh);
    assert(r2.IsOk());
    assert(cache.GetEntryCount() == 2);

    cache.DestroyAll();

    // Check that buffers were destroyed
    assert(device.GetDestroyedCount() >= 2);
    assert(cache.GetEntryCount() == 0);
    assert(!cache.HasEntry(handle1));
    assert(!cache.HasEntry(handle2));
}

// ===========================================================================
// HasEntry returns correct results
// ===========================================================================

void TestHasEntryCorrectness() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache cache(device, *bridge);

    auto handle = ResourceHandle<MeshResource>{1, 1};
    assert(!cache.HasEntry(handle));

    auto mesh = MakeTriangleMesh();
    auto r = cache.GetOrUpload(handle, mesh);
    assert(r.IsOk());
    assert(cache.HasEntry(handle));

    // Different handle should not be found
    auto otherHandle = ResourceHandle<MeshResource>{2, 1};
    assert(!cache.HasEntry(otherHandle));

    // Handle with same index but different generation
    auto diffGenHandle = ResourceHandle<MeshResource>{1, 2};
    assert(!cache.HasEntry(diffGenHandle));
}

// ===========================================================================
// GetEntryCount returns correct count
// ===========================================================================

void TestGetEntryCount() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache cache(device, *bridge);

    assert(cache.GetEntryCount() == 0);

    auto mesh = MakeTriangleMesh();

    auto r1 = cache.GetOrUpload(ResourceHandle<MeshResource>{1, 1}, mesh);
    assert(r1.IsOk());
    assert(cache.GetEntryCount() == 1);

    auto r2 = cache.GetOrUpload(ResourceHandle<MeshResource>{2, 1}, mesh);
    assert(r2.IsOk());
    assert(cache.GetEntryCount() == 2);

    auto r3 = cache.GetOrUpload(ResourceHandle<MeshResource>{3, 1}, mesh);
    assert(r3.IsOk());
    assert(cache.GetEntryCount() == 3);
}

// ===========================================================================
// GpuMeshCache is non-copyable, non-movable
// ===========================================================================

void TestGpuMeshCacheNonCopyableNonMovable() {
    static_assert(!std::is_copy_constructible_v<duct::scene_renderer::GpuMeshCache>);
    static_assert(!std::is_copy_assignable_v<duct::scene_renderer::GpuMeshCache>);
    static_assert(!std::is_move_constructible_v<duct::scene_renderer::GpuMeshCache>);
    static_assert(!std::is_move_assignable_v<duct::scene_renderer::GpuMeshCache>);
}

} // namespace

int main() {
    TestCacheMissCallsUpload();
    TestCacheHitDoesNotUploadAgain();
    TestUploadFailureLeavesCacheUnchanged();
    TestDestroyAllDestroysAllBuffers();
    TestHasEntryCorrectness();
    TestGetEntryCount();
    TestGpuMeshCacheNonCopyableNonMovable();
    return 0;
}
