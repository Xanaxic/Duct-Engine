#include "engine/rendering/scene_renderer/gpu_mesh_cache.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/resource/resource_types/mesh_resource.h"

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

// ===========================================================================
// Mock device — based on test_gpu_mesh_upload.cpp MockDevice
// ===========================================================================

struct MockBuffer {
    BufferDesc desc{};
    std::vector<std::byte> storage{};
    bool destroyed = false;
};

class MockDevice final : public duct::rhi::RHIDevice {
public:
    MockDevice() { buffers_.emplace_back(); }

    [[nodiscard]] auto CreateBuffer(const BufferDesc& desc) -> duct::Result<BufferHandle> override {
        ++createCount_;
        if (failNextCreateBuffer_) {
            failNextCreateBuffer_ = false;
            return duct::Result<BufferHandle>::Err(ErrorCode::InvalidData,
                                                   "mock: create buffer failure");
        }
        if (failCreateOnCall_ > 0 && createCount_ == failCreateOnCall_) {
            return duct::Result<BufferHandle>::Err(ErrorCode::InvalidData,
                                                   "mock: create buffer failure on call");
        }
        std::uint32_t idx = nextIndex_++;
        if (idx >= buffers_.size())
            buffers_.resize(idx + 1);
        MockBuffer mb{};
        mb.desc = desc;
        mb.storage.resize(desc.size);
        mb.destroyed = false;
        buffers_[idx] = std::move(mb);
        return duct::Result<BufferHandle>::Ok(BufferHandle(idx, 1));
    }

    void DestroyBuffer(BufferHandle handle) noexcept override {
        if (!handle.IsValid() || handle.index >= buffers_.size())
            return;
        buffers_[handle.index].destroyed = true;
    }

    [[nodiscard]] auto GetBufferInfo(BufferHandle handle) const
        -> duct::Result<BufferInfo> override {
        if (!handle.IsValid() || handle.index >= buffers_.size() ||
            buffers_[handle.index].destroyed) {
            return duct::Result<BufferInfo>::Err(ErrorCode::InvalidData,
                                                 "mock: invalid or destroyed buffer");
        }
        const auto& mb = buffers_[handle.index];
        return duct::Result<BufferInfo>::Ok(
            BufferInfo{mb.desc.size, mb.desc.usage, mb.desc.memoryUsage});
    }

    [[nodiscard]] auto WriteBuffer(BufferHandle handle, std::uint64_t offset,
                                   std::span<const std::byte> data) -> duct::Result<void> override {
        ++writeCount_;
        if (failNextWriteBuffer_) {
            failNextWriteBuffer_ = false;
            return duct::Result<void>::Err(ErrorCode::InvalidData, "mock: write buffer failure");
        }
        if (failWriteOnCall_ > 0 && writeCount_ == failWriteOnCall_) {
            return duct::Result<void>::Err(ErrorCode::InvalidData,
                                           "mock: write buffer failure on call");
        }
        if (!handle.IsValid() || handle.index >= buffers_.size() ||
            buffers_[handle.index].destroyed) {
            return duct::Result<void>::Err(ErrorCode::InvalidData,
                                           "mock: invalid or destroyed buffer");
        }
        auto& storage = buffers_[handle.index].storage;
        if (offset + data.size() > storage.size()) {
            return duct::Result<void>::Err(ErrorCode::InvalidData,
                                           "mock: write exceeds buffer size");
        }
        std::memcpy(storage.data() + offset, data.data(), data.size());
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto CopyBuffer(BufferHandle src, BufferHandle dst, std::uint64_t srcOffset,
                                  std::uint64_t dstOffset, std::uint64_t size)
        -> duct::Result<void> override {
        ++copyCount_;
        if (failNextCopyBuffer_) {
            failNextCopyBuffer_ = false;
            return duct::Result<void>::Err(ErrorCode::InvalidData, "mock: copy buffer failure");
        }
        if (failCopyOnCall_ > 0 && copyCount_ == failCopyOnCall_) {
            return duct::Result<void>::Err(ErrorCode::InvalidData,
                                           "mock: copy buffer failure on call");
        }
        if (!src.IsValid() || src.index >= buffers_.size() || buffers_[src.index].destroyed) {
            return duct::Result<void>::Err(ErrorCode::InvalidData, "mock: invalid src");
        }
        if (!dst.IsValid() || dst.index >= buffers_.size() || buffers_[dst.index].destroyed) {
            return duct::Result<void>::Err(ErrorCode::InvalidData, "mock: invalid dst");
        }
        const auto& srcS = buffers_[src.index].storage;
        auto& dstS = buffers_[dst.index].storage;
        if (srcOffset + size > srcS.size() || dstOffset + size > dstS.size()) {
            return duct::Result<void>::Err(ErrorCode::InvalidData, "mock: copy bounds");
        }
        std::memcpy(dstS.data() + dstOffset, srcS.data() + srcOffset, size);
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto CopyBufferToTexture(BufferHandle, duct::rhi::TextureHandle,
                                           const duct::rhi::BufferTextureCopyRegion&)
        -> duct::Result<void> override {
        return duct::Result<void>::Err(ErrorCode::InvalidData, "mock");
    }

    // Stubs
    [[nodiscard]] duct::rhi::Backend GetBackend() const noexcept override {
        return duct::rhi::Backend::Vulkan;
    }
    auto BeginFrame() -> duct::Result<void> override { return duct::Result<void>::Ok(); }
    auto ClearAndPresent(const duct::rhi::ClearColor&) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto AbortFrame() noexcept -> void override {}
    void WaitIdle() noexcept override {}
    void OnFramebufferResize(std::uint32_t, std::uint32_t) override {}
    [[nodiscard]] auto GetSwapchain() const
        -> duct::Result<std::reference_wrapper<const duct::rhi::RHISwapchain>> override {
        return duct::Result<std::reference_wrapper<const duct::rhi::RHISwapchain>>::Err(
            ErrorCode::InvalidData, "mock");
    }
    [[nodiscard]] auto BeginCommandList() -> duct::Result<duct::rhi::RHICommandList*> override {
        return duct::Result<duct::rhi::RHICommandList*>::Err(ErrorCode::InvalidData, "mock");
    }
    [[nodiscard]] auto CreateShaderModule(const duct::rhi::ShaderModuleDesc&)
        -> duct::Result<duct::rhi::ShaderHandle> override {
        return duct::Result<duct::rhi::ShaderHandle>::Err(ErrorCode::InvalidData, "mock");
    }
    void DestroyShaderModule(duct::rhi::ShaderHandle) noexcept override {}
    [[nodiscard]] auto CreatePipelineLayout(const duct::rhi::PipelineLayoutDesc&)
        -> duct::Result<duct::rhi::PipelineHandle> override {
        return duct::Result<duct::rhi::PipelineHandle>::Err(ErrorCode::InvalidData, "mock");
    }
    void DestroyPipelineLayout(duct::rhi::PipelineHandle) noexcept override {}
    [[nodiscard]] auto CreateGraphicsPipeline(const duct::rhi::GraphicsPipelineDesc&)
        -> duct::Result<duct::rhi::PipelineHandle> override {
        return duct::Result<duct::rhi::PipelineHandle>::Err(ErrorCode::InvalidData, "mock");
    }
    void DestroyGraphicsPipeline(duct::rhi::PipelineHandle) noexcept override {}
    [[nodiscard]] auto CreateTexture(const duct::rhi::TextureDesc&)
        -> duct::Result<duct::rhi::TextureHandle> override {
        return duct::Result<duct::rhi::TextureHandle>::Err(ErrorCode::InvalidData, "mock");
    }
    void DestroyTexture(duct::rhi::TextureHandle) noexcept override {}
    [[nodiscard]] auto CreateSampler(const duct::rhi::SamplerDesc&)
        -> duct::Result<duct::rhi::SamplerHandle> override {
        return duct::Result<duct::rhi::SamplerHandle>::Err(ErrorCode::InvalidData, "mock");
    }
    void DestroySampler(duct::rhi::SamplerHandle) noexcept override {}
    [[nodiscard]] auto CreateDescriptorLayout(const duct::rhi::DescriptorLayoutDesc&)
        -> duct::Result<duct::rhi::DescriptorLayoutHandle> override {
        return duct::Result<duct::rhi::DescriptorLayoutHandle>::Err(ErrorCode::InvalidData, "mock");
    }
    void DestroyDescriptorLayout(duct::rhi::DescriptorLayoutHandle) noexcept override {}
    [[nodiscard]] auto AllocateDescriptorSet(duct::rhi::DescriptorLayoutHandle)
        -> duct::Result<duct::rhi::DescriptorSetHandle> override {
        return duct::Result<duct::rhi::DescriptorSetHandle>::Err(ErrorCode::InvalidData, "mock");
    }
    void FreeDescriptorSet(duct::rhi::DescriptorSetHandle) noexcept override {}
    [[nodiscard]] auto UpdateDescriptorSet(std::span<const duct::rhi::DescriptorWrite>)
        -> duct::Result<void> override {
        return duct::Result<void>::Err(ErrorCode::InvalidData, "mock");
    }
    [[nodiscard]] auto SubmitAndPresent(duct::rhi::RHICommandList&) -> duct::Result<void> override {
        return duct::Result<void>::Err(ErrorCode::InvalidData, "mock");
    }

    // Helpers
    [[nodiscard]] auto GetMockBuffer(BufferHandle h) -> MockBuffer& {
        return buffers_.at(h.index);
    }
    [[nodiscard]] auto GetMockBufferCount() const -> std::size_t {
        return buffers_.empty() ? 0 : buffers_.size() - 1;
    }
    [[nodiscard]] auto GetDestroyedCount() const -> std::size_t {
        std::size_t count = 0;
        for (std::size_t i = 1; i < buffers_.size(); ++i)
            if (buffers_[i].destroyed)
                ++count;
        return count;
    }
    void SetFailNextCreateBuffer(bool v) { failNextCreateBuffer_ = v; }
    void SetFailNextWriteBuffer(bool v) { failNextWriteBuffer_ = v; }
    void SetFailNextCopyBuffer(bool v) { failNextCopyBuffer_ = v; }
    void SetFailCreateOnCall(std::size_t idx) { failCreateOnCall_ = idx; }
    void SetFailWriteOnCall(std::size_t idx) { failWriteOnCall_ = idx; }
    void SetFailCopyOnCall(std::size_t idx) { failCopyOnCall_ = idx; }

private:
    std::vector<MockBuffer> buffers_{};
    std::uint32_t nextIndex_ = 1;
    bool failNextCreateBuffer_ = false;
    bool failNextWriteBuffer_ = false;
    bool failNextCopyBuffer_ = false;
    std::size_t createCount_ = 0;
    std::size_t writeCount_ = 0;
    std::size_t copyCount_ = 0;
    std::size_t failCreateOnCall_ = 0;
    std::size_t failWriteOnCall_ = 0;
    std::size_t failCopyOnCall_ = 0;
};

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
