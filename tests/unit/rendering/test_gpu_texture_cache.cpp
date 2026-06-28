#include "engine/rendering/scene_renderer/gpu_texture_cache.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/render_assets/material/standard_pbr_material.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <gtest/gtest.h>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using duct::ErrorCode;
using duct::resource::ResourceHandle;
using duct::resource::TextureResource;
using duct::tests::rendering::MockDevice;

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

[[nodiscard]] auto MakeRgba16fTexture(std::uint32_t w, std::uint32_t h) -> TextureResource {
    std::vector<std::byte> pixels(static_cast<std::size_t>(w) * h * 8);
    const std::uint16_t px[4] = {0x3C00, 0x3800, 0x3400, 0x3C00};
    for (std::size_t i = 0; i < static_cast<std::size_t>(w) * h; ++i) {
        std::memcpy(pixels.data() + i * 8, px, 8);
    }
    return TextureResource(w, h, duct::resource::TextureFormat::R16G16B16A16_SFloat,
                           std::move(pixels));
}

[[nodiscard]] auto TextureResidentBytes(const TextureResource& texture) -> std::size_t {
    return texture.GetData().size();
}

// ===========================================================================
// U1: Upload valid RGBA8 UNorm texture
// ===========================================================================

TEST(GpuTextureCache, UploadValidTexture) {
    MockDevice device;
    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(device);
    ASSERT_TRUE(bridgeResult.IsOk());
    auto bridge = std::move(bridgeResult).Unwrap();

    duct::scene_renderer::GpuTextureCache cache(device, *bridge);

    auto tex = MakeTestTexture(2, 2, duct::resource::TextureFormat::R8G8B8A8_UNorm, 255, 0, 0, 255);
    auto handle = ResourceHandle<TextureResource>{1, 1};

    auto result = cache.GetOrUpload(handle, tex);
    ASSERT_TRUE(result.IsOk());
    const auto& entry = result.Unwrap().get();
    EXPECT_TRUE(entry.texture.IsValid());
    EXPECT_TRUE(entry.sampler.IsValid());
    EXPECT_TRUE(device.GetTextureCreateCount() >= 1);
    EXPECT_TRUE(device.GetSamplerCreateCount() >= 1);
    EXPECT_TRUE(cache.GetEntryCount() == 1);
    EXPECT_TRUE(cache.GetResidentCount() == 1);
    EXPECT_TRUE(cache.GetResidentBytes() == TextureResidentBytes(tex));
}

TEST(GpuTextureCache, MockTextureCreateDoesNotPersistBorrowedDebugNamePointer) {
    MockDevice device;

    duct::rhi::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    desc.usage = duct::rhi::TextureUsage::Sampled;

    std::string debugName = "temporary_texture_debug_name";
    desc.debugName = debugName.c_str();
    auto result = device.CreateTexture(desc);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto handle = result.Unwrap();

    debugName.assign("mutated_after_create");
    EXPECT_TRUE(device.GetTextureDesc(handle).debugName == nullptr);
    EXPECT_TRUE(device.GetTextureDebugName(handle) == "temporary_texture_debug_name");
}

// ===========================================================================
// U2: Cache hit
// ===========================================================================

TEST(GpuTextureCache, TextureCacheHit) {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuTextureCache cache(device, *bridge);

    auto tex = MakeTestTexture(2, 2, duct::resource::TextureFormat::R8G8B8A8_UNorm, 255, 0, 0, 255);
    auto handle = ResourceHandle<TextureResource>{1, 1};

    auto r1 = cache.GetOrUpload(handle, tex);
    ASSERT_TRUE(r1.IsOk());
    const auto& e1 = r1.Unwrap().get();
    const auto residentCountBefore = cache.GetResidentCount();
    const auto residentBytesBefore = cache.GetResidentBytes();

    const auto texCountBefore = device.GetTextureCreateCount();
    const auto samplerCountBefore = device.GetSamplerCreateCount();

    auto r2 = cache.GetOrUpload(handle, tex);
    ASSERT_TRUE(r2.IsOk());
    const auto& e2 = r2.Unwrap().get();

    // Same entry, no new GPU objects.
    EXPECT_TRUE(e2.texture == e1.texture);
    EXPECT_TRUE(e2.sampler == e1.sampler);
    EXPECT_TRUE(device.GetTextureCreateCount() == texCountBefore);
    EXPECT_TRUE(device.GetSamplerCreateCount() == samplerCountBefore);
    EXPECT_TRUE(cache.GetEntryCount() == 1);
    EXPECT_TRUE(cache.GetResidentCount() == residentCountBefore);
    EXPECT_TRUE(cache.GetResidentBytes() == residentBytesBefore);
}

TEST(GpuTextureCache, UploadsRgba16fViaMockDevice) {
    MockDevice device;
    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(device);
    ASSERT_TRUE(bridgeResult.IsOk()) << bridgeResult.GetMessage();
    auto bridge = std::move(bridgeResult).Unwrap();
    duct::scene_renderer::GpuTextureCache cache(device, *bridge);

    auto tex = MakeRgba16fTexture(2, 2);
    auto handle = ResourceHandle<TextureResource>{2, 1};

    auto result = cache.GetOrUpload(handle, tex);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto& entry = result.Unwrap().get();
    EXPECT_TRUE(entry.texture.IsValid());
    EXPECT_TRUE(entry.sampler.IsValid());
    EXPECT_TRUE(device.GetTextureCreateCount() >= 1);
    EXPECT_TRUE(device.GetCopyToTexCount() >= 1);
    EXPECT_TRUE(cache.GetResidentBytes() == TextureResidentBytes(tex));
}

// ===========================================================================
// U3: Explicit policy entries
// ===========================================================================

TEST(GpuTextureCache, ExplicitPolicyTextureEntry) {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuTextureCache cache(device, *bridge);

    auto fallbackTexture = duct::render_assets::material::MakeStandardPBRFallbackTexture(
        duct::resource::MaterialTextureSlot::BaseColor);
    ASSERT_TRUE(fallbackTexture.IsOk());
    auto r1 =
        cache.CreateExplicitTextureEntry(fallbackTexture.Unwrap(), "test_explicit_base_color");
    ASSERT_TRUE(r1.IsOk());
    const auto& e1 = r1.Unwrap().get();
    EXPECT_TRUE(e1.texture.IsValid());
    EXPECT_TRUE(e1.sampler.IsValid());
    EXPECT_TRUE(
        (device.GetTextureStorage(e1.texture) ==
         std::vector<std::byte>{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}}));
    EXPECT_TRUE(cache.GetResidentCount() == 0);
    EXPECT_TRUE(cache.GetResidentBytes() == 0);
}

TEST(GpuTextureCache, ExplicitPolicyTextureEntryReusesPolicyKey) {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuTextureCache cache(device, *bridge);

    auto fallbackTexture = duct::render_assets::material::MakeStandardPBRFallbackTexture(
        duct::resource::MaterialTextureSlot::BaseColor);
    ASSERT_TRUE(fallbackTexture.IsOk());

    auto first =
        cache.CreateExplicitTextureEntry(fallbackTexture.Unwrap(), "test_explicit_base_color");
    ASSERT_TRUE(first.IsOk());
    const auto& firstEntry = first.Unwrap().get();
    const auto textureCreates = device.GetTextureCreateCount();
    const auto samplerCreates = device.GetSamplerCreateCount();

    auto second =
        cache.CreateExplicitTextureEntry(fallbackTexture.Unwrap(), "test_explicit_base_color");
    ASSERT_TRUE(second.IsOk());
    const auto& secondEntry = second.Unwrap().get();

    EXPECT_TRUE(secondEntry.texture == firstEntry.texture);
    EXPECT_TRUE(secondEntry.sampler == firstEntry.sampler);
    EXPECT_TRUE(device.GetTextureCreateCount() == textureCreates);
    EXPECT_TRUE(device.GetSamplerCreateCount() == samplerCreates);
    EXPECT_TRUE(cache.GetResidentCount() == 0);
    EXPECT_TRUE(cache.GetResidentBytes() == 0);
}

TEST(GpuTextureCache, StandardPBRPolicyProvidesRoleSpecificFallbackEntries) {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuTextureCache cache(device, *bridge);

    auto albedoTexture = duct::render_assets::material::MakeStandardPBRFallbackTexture(
        duct::resource::MaterialTextureSlot::BaseColor);
    auto normalTexture = duct::render_assets::material::MakeStandardPBRFallbackTexture(
        duct::resource::MaterialTextureSlot::Normal);
    auto mrTexture = duct::render_assets::material::MakeStandardPBRFallbackTexture(
        duct::resource::MaterialTextureSlot::MetallicRoughness);
    auto emissiveTexture = duct::render_assets::material::MakeStandardPBRFallbackTexture(
        duct::resource::MaterialTextureSlot::Emissive);

    ASSERT_TRUE(albedoTexture.IsOk());
    ASSERT_TRUE(normalTexture.IsOk());
    ASSERT_TRUE(mrTexture.IsOk());
    ASSERT_TRUE(emissiveTexture.IsOk());

    auto albedoResult =
        cache.CreateExplicitTextureEntry(albedoTexture.Unwrap(), "test_explicit_base_color");
    auto normalResult =
        cache.CreateExplicitTextureEntry(normalTexture.Unwrap(), "test_explicit_normal");
    auto mrResult = cache.CreateExplicitTextureEntry(mrTexture.Unwrap(), "test_explicit_mr");
    auto emissiveResult =
        cache.CreateExplicitTextureEntry(emissiveTexture.Unwrap(), "test_explicit_emissive");

    ASSERT_TRUE(albedoResult.IsOk());
    ASSERT_TRUE(normalResult.IsOk());
    ASSERT_TRUE(mrResult.IsOk());
    ASSERT_TRUE(emissiveResult.IsOk());

    const auto& albedo = albedoResult.Unwrap().get();
    const auto& normal = normalResult.Unwrap().get();
    const auto& mr = mrResult.Unwrap().get();
    const auto& emissive = emissiveResult.Unwrap().get();

    EXPECT_TRUE(albedo.texture != normal.texture);
    EXPECT_TRUE(normal.texture != mr.texture);
    EXPECT_TRUE(mr.texture != emissive.texture);

    EXPECT_TRUE(
        (device.GetTextureStorage(albedo.texture) ==
         std::vector<std::byte>{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}}));
    EXPECT_TRUE(
        (device.GetTextureStorage(normal.texture) ==
         std::vector<std::byte>{std::byte{128}, std::byte{128}, std::byte{255}, std::byte{255}}));
    EXPECT_TRUE(
        (device.GetTextureStorage(mr.texture) ==
         std::vector<std::byte>{std::byte{255}, std::byte{255}, std::byte{0}, std::byte{255}}));
    EXPECT_TRUE((device.GetTextureStorage(emissive.texture) ==
                 std::vector<std::byte>{std::byte{0}, std::byte{0}, std::byte{0}, std::byte{255}}));
}

TEST(GpuTextureCache, InvalidExplicitPolicyTextureRejected) {
    auto result = duct::render_assets::material::MakeStandardPBRFallbackTexture(
        static_cast<duct::resource::MaterialTextureSlot>(255));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == ErrorCode::InvalidData);
}

// ===========================================================================
// U4: Upload failure cleans up the partially-created GPU texture
// ===========================================================================

TEST(GpuTextureCache, UploadFailureCleansUpTexture) {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuTextureCache cache(device, *bridge);

    auto tex =
        MakeTestTexture(2, 2, duct::resource::TextureFormat::R8G8B8A8_UNorm, 255, 255, 255, 255);
    auto handle = ResourceHandle<TextureResource>{1, 1};

    device.SetFailNextCopyBufferToTexture(true);

    auto result = cache.GetOrUpload(handle, tex);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == ErrorCode::InvalidData);
    EXPECT_TRUE(device.GetTextureCreateCount() == 1);
    EXPECT_TRUE(device.GetTextureDestroyed(1));
    EXPECT_TRUE(device.GetSamplerCreateCount() == 0);
    EXPECT_TRUE(cache.GetEntryCount() == 0);
    EXPECT_TRUE(cache.GetResidentCount() == 0);
    EXPECT_TRUE(cache.GetResidentBytes() == 0);
}

TEST(GpuTextureCache, UnsupportedTextureFormatRejected) {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuTextureCache cache(device, *bridge);

    TextureResource tex;
    auto handle = ResourceHandle<TextureResource>{1, 1};

    auto result = cache.GetOrUpload(handle, tex);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == ErrorCode::InvalidData);
    EXPECT_TRUE(device.GetTextureCreateCount() == 0);
    EXPECT_TRUE(device.GetSamplerCreateCount() == 0);
    EXPECT_TRUE(cache.GetEntryCount() == 0);
    EXPECT_TRUE(cache.GetResidentCount() == 0);
    EXPECT_TRUE(cache.GetResidentBytes() == 0);
}

// ===========================================================================
// Non-copyable / non-movable
// ===========================================================================

TEST(GpuTextureCache, NonCopyableNonMovable) {
    static_assert(!std::is_copy_constructible_v<duct::scene_renderer::GpuTextureCache>);
    static_assert(!std::is_copy_assignable_v<duct::scene_renderer::GpuTextureCache>);
    static_assert(!std::is_move_constructible_v<duct::scene_renderer::GpuTextureCache>);
    static_assert(!std::is_move_assignable_v<duct::scene_renderer::GpuTextureCache>);
}

} // namespace
