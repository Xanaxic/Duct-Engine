#include "engine/rendering/scene_renderer/gpu_texture_cache.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/resource/resource_types/texture_resource.h"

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
using duct::resource::ResourceHandle;
using duct::resource::TextureResource;

// ===========================================================================
// Extended mock device — buffer + texture + sampler + descriptor support
// ===========================================================================

struct MockBuffer {
    duct::rhi::BufferDesc desc{};
    std::vector<std::byte> storage{};
    bool destroyed = false;
};

struct MockTexture {
    duct::rhi::TextureDesc desc{};
    std::vector<std::byte> storage{};
    bool destroyed = false;
};

struct MockSampler {
    duct::rhi::SamplerDesc desc{};
    bool destroyed = false;
};

struct MockDescriptorLayout {
    duct::rhi::DescriptorLayoutDesc desc{};
    bool destroyed = false;
};

struct MockDescriptorSet {
    std::uint32_t layoutIndex = 0;
    std::vector<duct::rhi::DescriptorWrite> writes{};
    bool freed = false;
};

class MockDevice final : public duct::rhi::RHIDevice {
  public:
    MockDevice() {
        buffers_.emplace_back();
        textures_.emplace_back();
        samplers_.emplace_back();
        layouts_.emplace_back();
        descSets_.emplace_back();
    }

    // ── Buffer ─────────────────────────────────────────────────────

    [[nodiscard]] auto CreateBuffer(const duct::rhi::BufferDesc& desc)
        -> duct::Result<duct::rhi::BufferHandle> override {
        if (failNextCreateBuffer_) {
            failNextCreateBuffer_ = false;
            return duct::Result<duct::rhi::BufferHandle>::Err(ErrorCode::InvalidData, "mock");
        }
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
        if (!src.IsValid() || !dst.IsValid())
            return duct::Result<void>::Err(ErrorCode::InvalidData, "mock");
        auto& sS = buffers_[src.index].storage;
        auto& dS = buffers_[dst.index].storage;
        if (srcOff + size > sS.size() || dstOff + size > dS.size())
            return duct::Result<void>::Err(ErrorCode::InvalidData, "mock");
        std::memcpy(dS.data() + dstOff, sS.data() + srcOff, size);
        return duct::Result<void>::Ok();
    }

    // ── Texture ─────────────────────────────────────────────────────

    [[nodiscard]] auto CreateTexture(const duct::rhi::TextureDesc& desc)
        -> duct::Result<duct::rhi::TextureHandle> override {
        ++textureCreateCount_;
        if (failNextCreateTexture_) {
            failNextCreateTexture_ = false;
            return duct::Result<duct::rhi::TextureHandle>::Err(ErrorCode::InvalidData, "mock");
        }
        std::uint32_t idx = nextTexIdx_++;
        if (idx >= textures_.size())
            textures_.resize(idx + 1);
        textures_[idx] = MockTexture{desc, {}, false};
        return duct::Result<duct::rhi::TextureHandle>::Ok(duct::rhi::TextureHandle(idx, 1));
    }

    void DestroyTexture(duct::rhi::TextureHandle handle) noexcept override {
        if (handle.IsValid() && handle.index < textures_.size())
            textures_[handle.index].destroyed = true;
    }

    // ── Sampler ─────────────────────────────────────────────────────

    [[nodiscard]] auto CreateSampler(const duct::rhi::SamplerDesc& desc)
        -> duct::Result<duct::rhi::SamplerHandle> override {
        ++samplerCreateCount_;
        if (failNextCreateSampler_) {
            failNextCreateSampler_ = false;
            return duct::Result<duct::rhi::SamplerHandle>::Err(ErrorCode::InvalidData, "mock");
        }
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

    // ── CopyBufferToTexture ─────────────────────────────────────────

    [[nodiscard]] auto CopyBufferToTexture(duct::rhi::BufferHandle src,
                                           duct::rhi::TextureHandle dst,
                                           const duct::rhi::BufferTextureCopyRegion& region)
        -> duct::Result<void> override {
        ++copyToTexCount_;
        if (failNextCopyBufferToTexture_) {
            failNextCopyBufferToTexture_ = false;
            return duct::Result<void>::Err(ErrorCode::InvalidData, "mock");
        }
        if (!src.IsValid() || !dst.IsValid())
            return duct::Result<void>::Err(ErrorCode::InvalidData, "mock");
        // Simulate: copy source buffer bytes into texture storage.
        const auto& srcBuf = buffers_[src.index];
        auto& tex = textures_[dst.index];
        std::size_t copySize =
            static_cast<std::size_t>(region.width) * static_cast<std::size_t>(region.height) * 4;
        if (tex.storage.size() < copySize)
            tex.storage.resize(copySize);
        std::memcpy(tex.storage.data(), srcBuf.storage.data() + region.bufferOffset, copySize);
        return duct::Result<void>::Ok();
    }

    // ── Descriptor Layout ───────────────────────────────────────────

    [[nodiscard]] auto CreateDescriptorLayout(const duct::rhi::DescriptorLayoutDesc& desc)
        -> duct::Result<duct::rhi::DescriptorLayoutHandle> override {
        std::uint32_t idx = nextLayoutIdx_++;
        if (idx >= layouts_.size())
            layouts_.resize(idx + 1);
        layouts_[idx] = MockDescriptorLayout{desc, false};
        return duct::Result<duct::rhi::DescriptorLayoutHandle>::Ok(
            duct::rhi::DescriptorLayoutHandle(idx, 1));
    }

    void DestroyDescriptorLayout(duct::rhi::DescriptorLayoutHandle handle) noexcept override {
        if (handle.IsValid() && handle.index < layouts_.size())
            layouts_[handle.index].destroyed = true;
    }

    // ── Descriptor Set ──────────────────────────────────────────────

    [[nodiscard]] auto AllocateDescriptorSet(duct::rhi::DescriptorLayoutHandle layout)
        -> duct::Result<duct::rhi::DescriptorSetHandle> override {
        std::uint32_t idx = nextDescSetIdx_++;
        if (idx >= descSets_.size())
            descSets_.resize(idx + 1);
        descSets_[idx] = MockDescriptorSet{layout.index, {}, false};
        return duct::Result<duct::rhi::DescriptorSetHandle>::Ok(
            duct::rhi::DescriptorSetHandle(idx, 1));
    }

    void FreeDescriptorSet(duct::rhi::DescriptorSetHandle set) noexcept override {
        if (set.IsValid() && set.index < descSets_.size())
            descSets_[set.index].freed = true;
    }

    [[nodiscard]] auto UpdateDescriptorSet(std::span<const duct::rhi::DescriptorWrite> writes)
        -> duct::Result<void> override {
        ++updateDescCount_;
        for (const auto& w : writes) {
            if (w.set.IsValid() && w.set.index < descSets_.size()) {
                descSets_[w.set.index].writes.push_back(w);
            }
        }
        return duct::Result<void>::Ok();
    }

    // ── Stubs ───────────────────────────────────────────────────────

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

    // ── Test injection ──────────────────────────────────────────────

    void SetFailNextCreateBuffer(bool v) { failNextCreateBuffer_ = v; }
    void SetFailNextCreateTexture(bool v) { failNextCreateTexture_ = v; }
    void SetFailNextCreateSampler(bool v) { failNextCreateSampler_ = v; }
    void SetFailNextCopyBufferToTexture(bool v) { failNextCopyBufferToTexture_ = v; }

    [[nodiscard]] auto GetTextureCreateCount() const -> std::size_t { return textureCreateCount_; }
    [[nodiscard]] auto GetSamplerCreateCount() const -> std::size_t { return samplerCreateCount_; }
    [[nodiscard]] auto GetCopyToTexCount() const -> std::size_t { return copyToTexCount_; }
    [[nodiscard]] auto GetUpdateDescCount() const -> std::size_t { return updateDescCount_; }

    [[nodiscard]] auto GetTextureDestroyed(std::uint32_t index) const -> bool {
        return index < textures_.size() && textures_[index].destroyed;
    }
    [[nodiscard]] auto GetSamplerDestroyed(std::uint32_t index) const -> bool {
        return index < samplers_.size() && samplers_[index].destroyed;
    }
    [[nodiscard]] auto GetTextureStorage(duct::rhi::TextureHandle handle) const
        -> const std::vector<std::byte>& {
        assert(handle.IsValid());
        assert(handle.index < textures_.size());
        return textures_[handle.index].storage;
    }

  private:
    std::vector<MockBuffer> buffers_{};
    std::vector<MockTexture> textures_{};
    std::vector<MockSampler> samplers_{};
    std::vector<MockDescriptorLayout> layouts_{};
    std::vector<MockDescriptorSet> descSets_{};

    std::uint32_t nextBufIdx_ = 1;
    std::uint32_t nextTexIdx_ = 1;
    std::uint32_t nextSamplerIdx_ = 1;
    std::uint32_t nextLayoutIdx_ = 1;
    std::uint32_t nextDescSetIdx_ = 1;

    bool failNextCreateBuffer_ = false;
    bool failNextCreateTexture_ = false;
    bool failNextCreateSampler_ = false;
    bool failNextCopyBufferToTexture_ = false;

    std::size_t textureCreateCount_ = 0;
    std::size_t samplerCreateCount_ = 0;
    std::size_t copyToTexCount_ = 0;
    std::size_t updateDescCount_ = 0;
};

// ===========================================================================
// Helper: create a small test texture
// ===========================================================================

[[nodiscard]] auto MakeTestTexture(std::uint32_t w, std::uint32_t h,
                                   duct::resource::TextureFormat fmt, std::uint8_t r,
                                   std::uint8_t g, std::uint8_t b, std::uint8_t a)
    -> TextureResource {
    std::vector<std::byte> pixels(w * h * 4);
    for (std::uint32_t i = 0; i < w * h; ++i) {
        pixels[i * 4 + 0] = static_cast<std::byte>(r);
        pixels[i * 4 + 1] = static_cast<std::byte>(g);
        pixels[i * 4 + 2] = static_cast<std::byte>(b);
        pixels[i * 4 + 3] = static_cast<std::byte>(a);
    }
    return TextureResource(w, h, fmt, std::move(pixels));
}

// ===========================================================================
// U1: Upload valid RGBA8 UNorm texture
// ===========================================================================

void TestUploadValidTexture() {
    MockDevice device;
    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(device);
    assert(bridgeResult.IsOk());
    auto bridge = std::move(bridgeResult).Unwrap();

    duct::scene_renderer::GpuTextureCache cache(device, *bridge);

    auto tex = MakeTestTexture(2, 2, duct::resource::TextureFormat::R8G8B8A8_UNorm, 255, 0, 0, 255);
    auto handle = ResourceHandle<TextureResource>{1, 1};

    auto result = cache.GetOrUpload(handle, tex);
    assert(result.IsOk());
    const auto& entry = result.Unwrap().get();
    assert(entry.texture.IsValid());
    assert(entry.sampler.IsValid());
    assert(device.GetTextureCreateCount() >= 1);
    assert(device.GetSamplerCreateCount() >= 1);
    assert(cache.GetEntryCount() == 1);
}

// ===========================================================================
// U2: Cache hit
// ===========================================================================

void TestTextureCacheHit() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuTextureCache cache(device, *bridge);

    auto tex = MakeTestTexture(2, 2, duct::resource::TextureFormat::R8G8B8A8_UNorm, 255, 0, 0, 255);
    auto handle = ResourceHandle<TextureResource>{1, 1};

    auto r1 = cache.GetOrUpload(handle, tex);
    assert(r1.IsOk());
    const auto& e1 = r1.Unwrap().get();

    const auto texCountBefore = device.GetTextureCreateCount();
    const auto samplerCountBefore = device.GetSamplerCreateCount();

    auto r2 = cache.GetOrUpload(handle, tex);
    assert(r2.IsOk());
    const auto& e2 = r2.Unwrap().get();

    // Same entry, no new GPU objects.
    assert(e2.texture == e1.texture);
    assert(e2.sampler == e1.sampler);
    assert(device.GetTextureCreateCount() == texCountBefore);
    assert(device.GetSamplerCreateCount() == samplerCountBefore);
    assert(cache.GetEntryCount() == 1);
}

// ===========================================================================
// U3: Fallback entry reused
// ===========================================================================

void TestFallbackEntryReused() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuTextureCache cache(device, *bridge);

    auto r1 = cache.GetFallbackEntry();
    assert(r1.IsOk());
    const auto& e1 = r1.Unwrap().get();
    assert(e1.texture.IsValid());
    assert(e1.sampler.IsValid());

    const auto texCountBefore = device.GetTextureCreateCount();

    auto r2 = cache.GetFallbackEntry();
    assert(r2.IsOk());
    const auto& e2 = r2.Unwrap().get();

    // Same entry, no new GPU objects.
    assert(e2.texture == e1.texture);
    assert(e2.sampler == e1.sampler);
    assert(device.GetTextureCreateCount() == texCountBefore);
}

void TestRoleSpecificFallbackEntries() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuTextureCache cache(device, *bridge);

    auto albedoResult =
        cache.GetFallbackEntry(duct::scene_renderer::MaterialFallbackTexture::Albedo);
    auto normalResult =
        cache.GetFallbackEntry(duct::scene_renderer::MaterialFallbackTexture::Normal);
    auto mrResult =
        cache.GetFallbackEntry(duct::scene_renderer::MaterialFallbackTexture::MetallicRoughness);
    auto emissiveResult =
        cache.GetFallbackEntry(duct::scene_renderer::MaterialFallbackTexture::Emissive);

    assert(albedoResult.IsOk());
    assert(normalResult.IsOk());
    assert(mrResult.IsOk());
    assert(emissiveResult.IsOk());

    const auto& albedo = albedoResult.Unwrap().get();
    const auto& normal = normalResult.Unwrap().get();
    const auto& mr = mrResult.Unwrap().get();
    const auto& emissive = emissiveResult.Unwrap().get();

    assert(albedo.texture != normal.texture);
    assert(normal.texture != mr.texture);
    assert(mr.texture != emissive.texture);

    assert(
        (device.GetTextureStorage(albedo.texture) ==
         std::vector<std::byte>{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}}));
    assert(
        (device.GetTextureStorage(normal.texture) ==
         std::vector<std::byte>{std::byte{128}, std::byte{128}, std::byte{255}, std::byte{255}}));
    assert((device.GetTextureStorage(mr.texture) ==
            std::vector<std::byte>{std::byte{255}, std::byte{255}, std::byte{0}, std::byte{255}}));
    assert((device.GetTextureStorage(emissive.texture) ==
            std::vector<std::byte>{std::byte{0}, std::byte{0}, std::byte{0}, std::byte{255}}));
}

void TestInvalidFallbackKindRejected() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuTextureCache cache(device, *bridge);

    auto result =
        cache.GetFallbackEntry(static_cast<duct::scene_renderer::MaterialFallbackTexture>(255));
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
    assert(device.GetTextureCreateCount() == 0);
}

// ===========================================================================
// U4: Upload failure cleans up the partially-created GPU texture
// ===========================================================================

void TestUploadFailureCleansUpTexture() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuTextureCache cache(device, *bridge);

    auto tex =
        MakeTestTexture(2, 2, duct::resource::TextureFormat::R8G8B8A8_UNorm, 255, 255, 255, 255);
    auto handle = ResourceHandle<TextureResource>{1, 1};

    device.SetFailNextCopyBufferToTexture(true);

    auto result = cache.GetOrUpload(handle, tex);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
    assert(device.GetTextureCreateCount() == 1);
    assert(device.GetTextureDestroyed(1));
    assert(device.GetSamplerCreateCount() == 0);
    assert(cache.GetEntryCount() == 0);
}

void TestUnsupportedTextureFormatRejected() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuTextureCache cache(device, *bridge);

    TextureResource tex;
    auto handle = ResourceHandle<TextureResource>{1, 1};

    auto result = cache.GetOrUpload(handle, tex);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
    assert(device.GetTextureCreateCount() == 0);
    assert(device.GetSamplerCreateCount() == 0);
    assert(cache.GetEntryCount() == 0);
}

// ===========================================================================
// Non-copyable / non-movable
// ===========================================================================

void TestNonCopyableNonMovable() {
    static_assert(!std::is_copy_constructible_v<duct::scene_renderer::GpuTextureCache>);
    static_assert(!std::is_copy_assignable_v<duct::scene_renderer::GpuTextureCache>);
    static_assert(!std::is_move_constructible_v<duct::scene_renderer::GpuTextureCache>);
    static_assert(!std::is_move_assignable_v<duct::scene_renderer::GpuTextureCache>);
}

} // namespace

int main() {
    TestUploadValidTexture();
    TestTextureCacheHit();
    TestFallbackEntryReused();
    TestRoleSpecificFallbackEntries();
    TestInvalidFallbackKindRejected();
    TestUploadFailureCleansUpTexture();
    TestUnsupportedTextureFormatRejected();
    TestNonCopyableNonMovable();
    return 0;
}
