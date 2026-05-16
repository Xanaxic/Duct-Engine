#include "engine/rendering/scene_renderer/gpu_texture_cache.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/resource/resource_types/texture_resource.h"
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
