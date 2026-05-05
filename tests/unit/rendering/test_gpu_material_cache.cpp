#include "engine/rendering/scene_renderer/gpu_material_cache.h"
#include "engine/rendering/scene_renderer/gpu_texture_cache.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_descriptor.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <array>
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
using duct::resource::MaterialResource;
using duct::resource::ResourceHandle;
using duct::resource::TextureResource;
using duct::scene_renderer::GpuTextureEntry;

// ===========================================================================
// Mock device (buffer + texture + sampler + descriptor support)
// ===========================================================================

struct MockBuffer {
    duct::rhi::BufferDesc desc{};
    std::vector<std::byte> storage{};
    bool destroyed = false;
};

struct MockTexture {
    duct::rhi::TextureDesc desc{};
    bool destroyed = false;
};

struct MockSampler {
    duct::rhi::SamplerDesc desc{};
    bool destroyed = false;
};

struct MockDescriptorSet {
    std::uint32_t layoutIndex = 0;
    bool freed = false;
};

class MockDevice final : public duct::rhi::RHIDevice {
  public:
    MockDevice() {
        buffers_.emplace_back();
        textures_.emplace_back();
        samplers_.emplace_back();
        descSets_.emplace_back();
    }

    [[nodiscard]] auto CreateBuffer(const duct::rhi::BufferDesc& desc)
        -> duct::Result<duct::rhi::BufferHandle> override {
        std::uint32_t idx = nextBufIdx_++;
        if (idx >= buffers_.size())
            buffers_.resize(idx + 1);
        buffers_[idx] =
            MockBuffer{desc, std::vector<std::byte>(static_cast<std::size_t>(desc.size)), false};
        return duct::Result<duct::rhi::BufferHandle>::Ok(duct::rhi::BufferHandle(idx, 1));
    }

    void DestroyBuffer(duct::rhi::BufferHandle handle) noexcept override {
        if (handle.IsValid() && handle.index < buffers_.size())
            buffers_[handle.index].destroyed = true;
    }

    [[nodiscard]] auto GetBufferInfo(duct::rhi::BufferHandle handle) const
        -> duct::Result<duct::rhi::BufferInfo> override {
        if (!handle.IsValid() || handle.index >= buffers_.size() ||
            buffers_[handle.index].destroyed)
            return duct::Result<duct::rhi::BufferInfo>::Err(ErrorCode::InvalidData, "mock");
        const auto& mb = buffers_[handle.index];
        return duct::Result<duct::rhi::BufferInfo>::Ok(
            duct::rhi::BufferInfo{mb.desc.size, mb.desc.usage, mb.desc.memoryUsage});
    }

    [[nodiscard]] auto WriteBuffer(duct::rhi::BufferHandle handle, std::uint64_t offset,
                                   std::span<const std::byte> data) -> duct::Result<void> override {
        if (!handle.IsValid() || handle.index >= buffers_.size() ||
            buffers_[handle.index].destroyed)
            return duct::Result<void>::Err(ErrorCode::InvalidData, "mock");
        auto& s = buffers_[handle.index].storage;
        if (offset + data.size() > s.size())
            return duct::Result<void>::Err(ErrorCode::InvalidData, "mock");
        std::memcpy(s.data() + offset, data.data(), data.size());
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto CopyBuffer(duct::rhi::BufferHandle src, duct::rhi::BufferHandle dst,
                                  std::uint64_t srcOff, std::uint64_t dstOff, std::uint64_t size)
        -> duct::Result<void> override {
        auto& sS = buffers_[src.index].storage;
        auto& dS = buffers_[dst.index].storage;
        std::memcpy(dS.data() + dstOff, sS.data() + srcOff, size);
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto CopyBufferToTexture(duct::rhi::BufferHandle, duct::rhi::TextureHandle,
                                           const duct::rhi::BufferTextureCopyRegion&)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto CreateTexture(const duct::rhi::TextureDesc& desc)
        -> duct::Result<duct::rhi::TextureHandle> override {
        std::uint32_t idx = nextTexIdx_++;
        if (idx >= textures_.size())
            textures_.resize(idx + 1);
        textures_[idx] = MockTexture{desc, false};
        return duct::Result<duct::rhi::TextureHandle>::Ok(duct::rhi::TextureHandle(idx, 1));
    }

    void DestroyTexture(duct::rhi::TextureHandle handle) noexcept override {
        if (handle.IsValid() && handle.index < textures_.size())
            textures_[handle.index].destroyed = true;
    }

    [[nodiscard]] auto CreateSampler(const duct::rhi::SamplerDesc& desc)
        -> duct::Result<duct::rhi::SamplerHandle> override {
        std::uint32_t idx = nextSamplerIdx_++;
        if (idx >= samplers_.size())
            samplers_.resize(idx + 1);
        samplers_[idx] = MockSampler{desc, false};
        return duct::Result<duct::rhi::SamplerHandle>::Ok(duct::rhi::SamplerHandle(idx, 1));
    }

    void DestroySampler(duct::rhi::SamplerHandle handle) noexcept override {
        if (handle.IsValid() && handle.index < samplers_.size())
            samplers_[handle.index].destroyed = true;
    }

    [[nodiscard]] auto CreateDescriptorLayout(const duct::rhi::DescriptorLayoutDesc&)
        -> duct::Result<duct::rhi::DescriptorLayoutHandle> override {
        std::uint32_t idx = nextLayoutIdx_++;
        return duct::Result<duct::rhi::DescriptorLayoutHandle>::Ok(
            duct::rhi::DescriptorLayoutHandle(idx, 1));
    }

    void DestroyDescriptorLayout(duct::rhi::DescriptorLayoutHandle) noexcept override {}

    [[nodiscard]] auto AllocateDescriptorSet(duct::rhi::DescriptorLayoutHandle layout)
        -> duct::Result<duct::rhi::DescriptorSetHandle> override {
        ++allocDescSetCount_;
        std::uint32_t idx = nextDescSetIdx_++;
        if (idx >= descSets_.size())
            descSets_.resize(idx + 1);
        descSets_[idx] = MockDescriptorSet{layout.index, false};
        return duct::Result<duct::rhi::DescriptorSetHandle>::Ok(
            duct::rhi::DescriptorSetHandle(idx, 1));
    }

    void FreeDescriptorSet(duct::rhi::DescriptorSetHandle set) noexcept override {
        if (set.IsValid() && set.index < descSets_.size())
            descSets_[set.index].freed = true;
    }

    [[nodiscard]] auto UpdateDescriptorSet(std::span<const duct::rhi::DescriptorWrite>)
        -> duct::Result<void> override {
        ++updateDescCount_;
        return duct::Result<void>::Ok();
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
    [[nodiscard]] auto SubmitAndPresent(duct::rhi::RHICommandList&) -> duct::Result<void> override {
        return duct::Result<void>::Err(ErrorCode::InvalidData, "mock");
    }

    [[nodiscard]] auto GetAllocDescSetCount() const -> std::size_t { return allocDescSetCount_; }
    [[nodiscard]] auto GetUpdateDescCount() const -> std::size_t { return updateDescCount_; }
    [[nodiscard]] auto GetDescSetFreed(std::uint32_t index) const -> bool {
        return index < descSets_.size() && descSets_[index].freed;
    }

  private:
    std::vector<MockBuffer> buffers_{};
    std::vector<MockTexture> textures_{};
    std::vector<MockSampler> samplers_{};
    std::vector<MockDescriptorSet> descSets_{};

    std::uint32_t nextBufIdx_ = 1;
    std::uint32_t nextTexIdx_ = 1;
    std::uint32_t nextSamplerIdx_ = 1;
    std::uint32_t nextLayoutIdx_ = 1;
    std::uint32_t nextDescSetIdx_ = 1;

    std::size_t allocDescSetCount_ = 0;
    std::size_t updateDescCount_ = 0;
};

// ===========================================================================
// Helper: create a dummy GpuTextureEntry with real GPU handles
// ===========================================================================

[[nodiscard]] auto
MakeTextureEntry(MockDevice& device,
                 ResourceHandle<TextureResource> resourceHandle = ResourceHandle<TextureResource>{})
    -> GpuTextureEntry {
    GpuTextureEntry entry;

    duct::rhi::TextureDesc texDesc;
    texDesc.width = 1;
    texDesc.height = 1;
    texDesc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    texDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;

    auto texResult = device.CreateTexture(texDesc);
    assert(texResult.IsOk());
    entry.texture = std::move(texResult).Unwrap();

    duct::rhi::SamplerDesc samplerDesc;
    samplerDesc.minFilter = duct::rhi::FilterMode::Linear;
    samplerDesc.magFilter = duct::rhi::FilterMode::Linear;
    samplerDesc.addressU = duct::rhi::AddressMode::Repeat;
    samplerDesc.addressV = duct::rhi::AddressMode::Repeat;

    auto samplerResult = device.CreateSampler(samplerDesc);
    assert(samplerResult.IsOk());
    entry.sampler = std::move(samplerResult).Unwrap();
    entry.resourceHandle = resourceHandle;

    return entry;
}

// ===========================================================================
// U5: Fallback material entry
// ===========================================================================

void TestFallbackMaterialEntry() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());

    // Create a material descriptor layout (set=1 with 2 bindings).
    std::array<duct::rhi::DescriptorBindingDesc, 2> bindings{{
        {.binding = 0,
         .type = duct::rhi::DescriptorType::UniformBuffer,
         .stages = duct::rhi::ShaderStageMask::Fragment},
        {.binding = 1,
         .type = duct::rhi::DescriptorType::CombinedImageSampler,
         .stages = duct::rhi::ShaderStageMask::Fragment},
    }};
    duct::rhi::DescriptorLayoutDesc layoutDesc;
    layoutDesc.bindings = bindings;
    auto layoutResult = device.CreateDescriptorLayout(layoutDesc);
    assert(layoutResult.IsOk());
    auto layout = std::move(layoutResult).Unwrap();

    auto fallbackTex = MakeTextureEntry(device);

    duct::scene_renderer::GpuMaterialCache cache(device, *bridge, layout);

    auto result = cache.GetFallbackEntry(fallbackTex);
    assert(result.IsOk());
    const auto& entry = result.Unwrap().get();
    assert(entry.materialUBO.IsValid());
    assert(entry.descriptorSet.IsValid());
    const auto white = duct::math::float4{1.0f, 1.0f, 1.0f, 1.0f};
    assert(entry.baseColorFactor == white);
    assert(device.GetAllocDescSetCount() >= 1);
    assert(device.GetUpdateDescCount() >= 1);

    // Second call reuses same entry.
    const auto descSetCountBefore = device.GetAllocDescSetCount();
    auto r2 = cache.GetFallbackEntry(fallbackTex);
    assert(r2.IsOk());
    const auto& e2 = r2.Unwrap().get();
    assert(e2.descriptorSet == entry.descriptorSet);
    assert(device.GetAllocDescSetCount() == descSetCountBefore);
}

// ===========================================================================
// U6: Material binds albedo texture
// ===========================================================================

void TestMaterialBindsAlbedoTexture() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());

    std::array<duct::rhi::DescriptorBindingDesc, 2> bindings{{
        {.binding = 0,
         .type = duct::rhi::DescriptorType::UniformBuffer,
         .stages = duct::rhi::ShaderStageMask::Fragment},
        {.binding = 1,
         .type = duct::rhi::DescriptorType::CombinedImageSampler,
         .stages = duct::rhi::ShaderStageMask::Fragment},
    }};
    duct::rhi::DescriptorLayoutDesc layoutDesc;
    layoutDesc.bindings = bindings;
    auto layout = std::move(device.CreateDescriptorLayout(layoutDesc).Unwrap());

    auto texEntry = MakeTextureEntry(device);

    duct::scene_renderer::GpuMaterialCache cache(device, *bridge, layout);

    MaterialResource mat({0.5f, 0.2f, 0.8f, 1.0f}, 0.0f, 0.5f, 1.0f, {0.0f, 0.0f, 0.0f});
    auto handle = ResourceHandle<MaterialResource>{1, 1};

    auto result = cache.GetOrUpload(handle, mat, texEntry);
    assert(result.IsOk());
    const auto& entry = result.Unwrap().get();
    assert(entry.materialUBO.IsValid());
    assert(entry.descriptorSet.IsValid());
    const auto expectedColor = duct::math::float4{0.5f, 0.2f, 0.8f, 1.0f};
    assert(entry.baseColorFactor == expectedColor);
    assert(device.GetAllocDescSetCount() >= 1);
    assert(device.GetUpdateDescCount() >= 1);
}

// ===========================================================================
// U7: Material cache hit
// ===========================================================================

void TestMaterialCacheHit() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());

    std::array<duct::rhi::DescriptorBindingDesc, 2> bindings{{
        {.binding = 0,
         .type = duct::rhi::DescriptorType::UniformBuffer,
         .stages = duct::rhi::ShaderStageMask::Fragment},
        {.binding = 1,
         .type = duct::rhi::DescriptorType::CombinedImageSampler,
         .stages = duct::rhi::ShaderStageMask::Fragment},
    }};
    duct::rhi::DescriptorLayoutDesc layoutDesc;
    layoutDesc.bindings = bindings;
    auto layout = std::move(device.CreateDescriptorLayout(layoutDesc).Unwrap());

    auto texEntry = MakeTextureEntry(device);
    duct::scene_renderer::GpuMaterialCache cache(device, *bridge, layout);

    MaterialResource mat({1.0f, 0.0f, 0.0f, 1.0f}, 0.0f, 0.5f);
    auto handle = ResourceHandle<MaterialResource>{1, 1};

    auto r1 = cache.GetOrUpload(handle, mat, texEntry);
    assert(r1.IsOk());
    const auto& e1 = r1.Unwrap().get();

    const auto allocBefore = device.GetAllocDescSetCount();
    const auto updateBefore = device.GetUpdateDescCount();

    auto r2 = cache.GetOrUpload(handle, mat, texEntry);
    assert(r2.IsOk());
    const auto& e2 = r2.Unwrap().get();

    assert(e2.descriptorSet == e1.descriptorSet);
    assert(e2.materialUBO == e1.materialUBO);
    assert(device.GetAllocDescSetCount() == allocBefore);
    assert(device.GetUpdateDescCount() == updateBefore);
}

// ===========================================================================
// U9: Material cache key includes albedo identity
// ===========================================================================

void TestMaterialCacheKeyIncludesAlbedoIdentity() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());

    std::array<duct::rhi::DescriptorBindingDesc, 2> bindings{{
        {.binding = 0,
         .type = duct::rhi::DescriptorType::UniformBuffer,
         .stages = duct::rhi::ShaderStageMask::Fragment},
        {.binding = 1,
         .type = duct::rhi::DescriptorType::CombinedImageSampler,
         .stages = duct::rhi::ShaderStageMask::Fragment},
    }};
    duct::rhi::DescriptorLayoutDesc layoutDesc;
    layoutDesc.bindings = bindings;
    auto layout = std::move(device.CreateDescriptorLayout(layoutDesc).Unwrap());

    auto fallbackTex = MakeTextureEntry(device);
    auto uploadedTex = MakeTextureEntry(device, ResourceHandle<TextureResource>{2, 1});
    duct::scene_renderer::GpuMaterialCache cache(device, *bridge, layout);

    MaterialResource mat({0.3f, 0.4f, 0.5f, 1.0f}, 0.0f, 0.5f);
    auto materialHandle = ResourceHandle<MaterialResource>{1, 1};

    auto fallbackResult = cache.GetOrUpload(materialHandle, mat, fallbackTex);
    assert(fallbackResult.IsOk());
    const auto& fallbackEntry = fallbackResult.Unwrap().get();

    auto uploadedResult = cache.GetOrUpload(materialHandle, mat, uploadedTex);
    assert(uploadedResult.IsOk());
    const auto& uploadedEntry = uploadedResult.Unwrap().get();

    assert(fallbackEntry.descriptorSet != uploadedEntry.descriptorSet);
    assert(fallbackEntry.materialUBO != uploadedEntry.materialUBO);
    assert(cache.GetEntryCount() == 2);

    const auto allocBefore = device.GetAllocDescSetCount();
    auto uploadedHit = cache.GetOrUpload(materialHandle, mat, uploadedTex);
    assert(uploadedHit.IsOk());
    assert(uploadedHit.Unwrap().get().descriptorSet == uploadedEntry.descriptorSet);
    assert(device.GetAllocDescSetCount() == allocBefore);
}

// ===========================================================================
// Non-copyable / non-movable
// ===========================================================================

void TestNonCopyableNonMovable() {
    static_assert(!std::is_copy_constructible_v<duct::scene_renderer::GpuMaterialCache>);
    static_assert(!std::is_copy_assignable_v<duct::scene_renderer::GpuMaterialCache>);
    static_assert(!std::is_move_constructible_v<duct::scene_renderer::GpuMaterialCache>);
    static_assert(!std::is_move_assignable_v<duct::scene_renderer::GpuMaterialCache>);
}

} // namespace

int main() {
    TestFallbackMaterialEntry();
    TestMaterialBindsAlbedoTexture();
    TestMaterialCacheHit();
    TestMaterialCacheKeyIncludesAlbedoIdentity();
    TestNonCopyableNonMovable();
    return 0;
}
