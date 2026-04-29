#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/core/error/result.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>
#include <vector>

namespace {

class MockDevice final : public duct::rhi::RHIDevice {
public:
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
            duct::ErrorCode::InvalidData, "mock: no swapchain");
    }
    auto BeginCommandList() -> duct::Result<duct::rhi::RHICommandList*> override {
        return duct::Result<duct::rhi::RHICommandList*>::Err(duct::ErrorCode::InvalidData,
                                                             "mock: no command list");
    }
    auto CreateBuffer(const duct::rhi::BufferDesc&) -> duct::Result<duct::rhi::BufferHandle> override {
        return duct::Result<duct::rhi::BufferHandle>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    void DestroyBuffer(duct::rhi::BufferHandle) noexcept override {}
    auto GetBufferInfo(duct::rhi::BufferHandle) const -> duct::Result<duct::rhi::BufferInfo> override {
        return duct::Result<duct::rhi::BufferInfo>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    auto WriteBuffer(duct::rhi::BufferHandle, std::uint64_t, std::span<const std::byte>)
        -> duct::Result<void> override {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    auto CopyBuffer(duct::rhi::BufferHandle, duct::rhi::BufferHandle,
                    std::uint64_t, std::uint64_t, std::uint64_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    auto CopyBufferToTexture(duct::rhi::BufferHandle, duct::rhi::TextureHandle,
                              const duct::rhi::BufferTextureCopyRegion&)
        -> duct::Result<void> override {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    auto CreateDescriptorLayout(const duct::rhi::DescriptorLayoutDesc&)
        -> duct::Result<duct::rhi::DescriptorLayoutHandle> override {
        return duct::Result<duct::rhi::DescriptorLayoutHandle>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    void DestroyDescriptorLayout(duct::rhi::DescriptorLayoutHandle) noexcept override {}
    auto AllocateDescriptorSet(duct::rhi::DescriptorLayoutHandle)
        -> duct::Result<duct::rhi::DescriptorSetHandle> override {
        return duct::Result<duct::rhi::DescriptorSetHandle>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    void FreeDescriptorSet(duct::rhi::DescriptorSetHandle) noexcept override {}
    auto UpdateDescriptorSet(std::span<const duct::rhi::DescriptorWrite>)
        -> duct::Result<void> override {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    auto CreateShaderModule(const duct::rhi::ShaderModuleDesc&)
        -> duct::Result<duct::rhi::ShaderHandle> override {
        return duct::Result<duct::rhi::ShaderHandle>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    void DestroyShaderModule(duct::rhi::ShaderHandle) noexcept override {}
    auto CreatePipelineLayout(const duct::rhi::PipelineLayoutDesc&)
        -> duct::Result<duct::rhi::PipelineHandle> override {
        return duct::Result<duct::rhi::PipelineHandle>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    void DestroyPipelineLayout(duct::rhi::PipelineHandle) noexcept override {}
    auto CreateGraphicsPipeline(const duct::rhi::GraphicsPipelineDesc&)
        -> duct::Result<duct::rhi::PipelineHandle> override {
        return duct::Result<duct::rhi::PipelineHandle>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    void DestroyGraphicsPipeline(duct::rhi::PipelineHandle) noexcept override {}
    auto CreateTexture(const duct::rhi::TextureDesc&)
        -> duct::Result<duct::rhi::TextureHandle> override {
        return duct::Result<duct::rhi::TextureHandle>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    void DestroyTexture(duct::rhi::TextureHandle) noexcept override {}
    auto CreateSampler(const duct::rhi::SamplerDesc&)
        -> duct::Result<duct::rhi::SamplerHandle> override {
        return duct::Result<duct::rhi::SamplerHandle>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    void DestroySampler(duct::rhi::SamplerHandle) noexcept override {}
    auto SubmitAndPresent(duct::rhi::RHICommandList&)
        -> duct::Result<void> override {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "mock");
    }
};

// ---------------------------------------------------------------------------
// UploadRequest — default construction
// ---------------------------------------------------------------------------

void TestUploadRequestDefaults() {
    const duct::gpu::UploadRequest req;
    assert(!req.dst.IsValid());
    assert(req.dstOffset == 0);
    assert(req.data.empty());
}

// ---------------------------------------------------------------------------
// UploadRequest — populated fields
// ---------------------------------------------------------------------------

void TestUploadRequestPopulated() {
    const std::byte payload[]{std::byte{0x01}, std::byte{0x02}, std::byte{0x03}};

    duct::rhi::BufferHandle handle(7, 1);
    duct::gpu::UploadRequest req;
    req.dst = handle;
    req.dstOffset = 256;
    req.data = {payload, 3};

    assert(req.dst.IsValid());
    assert(req.dst.index == 7);
    assert(req.dst.generation == 1);
    assert(req.dstOffset == 256);
    assert(req.data.size() == 3);
    assert(req.data[0] == std::byte{0x01});
}

// ---------------------------------------------------------------------------
// UploadRequest — zero-length data span
// ---------------------------------------------------------------------------

void TestUploadRequestEmptyData() {
    duct::rhi::BufferHandle handle(1, 0);
    duct::gpu::UploadRequest req;
    req.dst = handle;
    req.data = {};

    assert(req.dst.IsValid());
    assert(req.data.empty());
}

// ---------------------------------------------------------------------------
// UploadRequest — large offset (no overflow)
// ---------------------------------------------------------------------------

void TestUploadRequestLargeOffset() {
    const std::byte payload[]{std::byte{0xFF}};

    duct::rhi::BufferHandle handle(10, 2);
    duct::gpu::UploadRequest req;
    req.dst = handle;
    req.dstOffset = 1024;
    req.data = {payload, 1};

    assert(req.dst.IsValid());
    assert(req.dstOffset == 1024);
    assert(req.data.size() == 1);
}

// ---------------------------------------------------------------------------
// UploadRequest — overflow detection
// ---------------------------------------------------------------------------

void TestUploadRequestOverflow() {
    // offset + size wraps around — this is the validation the bridge checks
    const std::byte payload[]{std::byte{0x00}};

    duct::rhi::BufferHandle handle(1, 0);
    duct::gpu::UploadRequest req;
    req.dst = handle;
    req.dstOffset = std::uint64_t(-1); // max uint64
    req.data = {payload, 1};            // offset + 1 overflows

    // The request struct itself doesn't validate — that's the bridge's job.
    // Verify the overflow condition is detectable:
    const bool overflows = (req.dstOffset + req.data.size() < req.dstOffset);
    assert(overflows);
}

// ---------------------------------------------------------------------------
// GPUResourceBridge — cannot create without a real device
// (We test the type system and error paths only, no GPU needed.)
// ---------------------------------------------------------------------------

void TestGPUResourceBridgeMoveSemantics() {
    // Verify that GPUResourceBridge is move-constructible and
    // move-assignable (required by the unique_ptr factory pattern).
    static_assert(std::is_move_constructible_v<duct::gpu::GPUResourceBridge>,
                  "GPUResourceBridge must be move-constructible");
    static_assert(std::is_move_assignable_v<duct::gpu::GPUResourceBridge>,
                  "GPUResourceBridge must be move-assignable");

    // Verify non-copyable
    static_assert(!std::is_copy_constructible_v<duct::gpu::GPUResourceBridge>,
                  "GPUResourceBridge must not be copy-constructible");
    static_assert(!std::is_copy_assignable_v<duct::gpu::GPUResourceBridge>,
                  "GPUResourceBridge must not be copy-assignable");
}

// ---------------------------------------------------------------------------
// UploadRequest — span from vector
// ---------------------------------------------------------------------------

void TestUploadRequestFromVector() {
    std::vector<std::byte> buffer(64, std::byte{0xAB});

    duct::rhi::BufferHandle handle(3, 1);
    duct::gpu::UploadRequest req;
    req.dst = handle;
    req.dstOffset = 0;
    req.data = {buffer.data(), buffer.size()};

    assert(req.dst.IsValid());
    assert(req.data.size() == 64);
    assert(req.data[0] == std::byte{0xAB});
    assert(req.data[63] == std::byte{0xAB});
}

// ---------------------------------------------------------------------------
// UploadRequest — span from struct (simulating vertex data)
// ---------------------------------------------------------------------------

struct Vec3 {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
};

void TestUploadRequestFromStructArray() {
    alignas(Vec3) const std::byte data[sizeof(Vec3) * 3]{};

    duct::rhi::BufferHandle handle(5, 0);
    duct::gpu::UploadRequest req;
    req.dst = handle;
    req.dstOffset = 0;
    req.data = {data, sizeof(data)};

    assert(req.data.size() == sizeof(Vec3) * 3);
    assert(req.data.size() == 36); // 3 * 12 bytes
}

// ---------------------------------------------------------------------------
// BufferHandle interaction — invalid handle rejected by bridge
// ---------------------------------------------------------------------------

void TestInvalidHandleRejected() {
    MockDevice device;
    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(device);
    assert(bridgeResult.IsOk());

    duct::rhi::BufferHandle invalid;
    duct::gpu::UploadRequest req;
    req.dst = invalid;
    req.data = {reinterpret_cast<const std::byte*>("test"), 4};

    auto result = bridgeResult.Unwrap()->UploadBuffer(req);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestUploadBufferOverflowRejected() {
    MockDevice device;
    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(device);
    assert(bridgeResult.IsOk());

    const std::byte payload[]{std::byte{0x00}};
    duct::gpu::UploadRequest req;
    req.dst = duct::rhi::BufferHandle(1, 0);
    req.dstOffset = std::uint64_t(-1);
    req.data = {payload, 1};

    auto result = bridgeResult.Unwrap()->UploadBuffer(req);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestUploadBufferRejectedByMockDevice() {
    // A valid upload request with a handle from the mock device should still fail
    // because the mock device returns errors for all resource operations.
    MockDevice device;
    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(device);
    assert(bridgeResult.IsOk());

    const std::byte payload[]{std::byte{0x01}, std::byte{0x02}};
    duct::gpu::UploadRequest req;
    req.dst = duct::rhi::BufferHandle(1, 0);
    req.data = {payload, 2};

    auto result = bridgeResult.Unwrap()->UploadBuffer(req);
    // Mock device returns InvalidData from GetBufferInfo, which the bridge propagates.
    assert(result.IsErr());
}

// ---------------------------------------------------------------------------
// MemoryUsage enum — host-visible types
// ---------------------------------------------------------------------------

void TestMemoryUsageEnum() {
    using duct::rhi::MemoryUsage;

    // Verify enum values exist and are distinct
    assert(MemoryUsage::GpuOnly != MemoryUsage::CpuToGpu);
    assert(MemoryUsage::GpuOnly != MemoryUsage::GpuToCpu);
    assert(MemoryUsage::CpuToGpu != MemoryUsage::GpuToCpu);

    // Verify the underlying type is uint8_t (compact)
    static_assert(std::is_same_v<std::underlying_type_t<MemoryUsage>, std::uint8_t>,
                  "MemoryUsage underlying type must be uint8_t");
}

// ---------------------------------------------------------------------------
// BufferDesc — CpuToGpu buffer description
// ---------------------------------------------------------------------------

void TestBufferDescCpuToGpu() {
    duct::rhi::BufferDesc desc;
    desc.size = 1024;
    desc.usage = duct::rhi::BufferUsage::Vertex;
    desc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    desc.debugName = "test_vertex_buffer";

    assert(desc.size == 1024);
    assert(desc.memoryUsage == duct::rhi::MemoryUsage::CpuToGpu);
    assert(duct::rhi::HasAnyFlag(desc.usage, duct::rhi::BufferUsage::Vertex));

    // Validate should pass
    auto result = duct::rhi::Validate(desc);
    assert(result.IsOk());
}

// ---------------------------------------------------------------------------
// BufferDesc — GpuOnly buffer description
// ---------------------------------------------------------------------------

void TestBufferDescGpuOnly() {
    duct::rhi::BufferDesc desc;
    desc.size = 2048;
    desc.usage = duct::rhi::BufferUsage::Storage;
    desc.memoryUsage = duct::rhi::MemoryUsage::GpuOnly;

    assert(desc.memoryUsage == duct::rhi::MemoryUsage::GpuOnly);

    auto result = duct::rhi::Validate(desc);
    assert(result.IsOk());
}

} // namespace

int main() {
    TestUploadRequestDefaults();
    TestUploadRequestPopulated();
    TestUploadRequestEmptyData();
    TestUploadRequestLargeOffset();
    TestUploadRequestOverflow();
    TestGPUResourceBridgeMoveSemantics();
    TestUploadRequestFromVector();
    TestUploadRequestFromStructArray();
    TestInvalidHandleRejected();
    TestUploadBufferOverflowRejected();
    TestUploadBufferRejectedByMockDevice();
    TestMemoryUsageEnum();
    TestBufferDescCpuToGpu();
    TestBufferDescGpuOnly();
    return 0;
}
