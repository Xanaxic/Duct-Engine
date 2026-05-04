#include "engine/rendering/gpu_upload/mesh_upload.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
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

struct MockBuffer {
    duct::rhi::BufferDesc desc{};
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
        std::uint32_t index = nextIndex_++;
        if (index >= buffers_.size())
            buffers_.resize(index + 1);
        MockBuffer mb{};
        mb.desc = desc;
        mb.storage.resize(desc.size);
        mb.destroyed = false;
        buffers_[index] = std::move(mb);
        return duct::Result<BufferHandle>::Ok(BufferHandle(index, 1));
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
    [[nodiscard]] auto GetMockBuffer(duct::rhi::BufferHandle h) -> MockBuffer& {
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
