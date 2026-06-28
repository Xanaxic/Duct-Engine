#include "engine/rendering/render_residency/render_residency_manager.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/render_assets/material/standard_pbr_material.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <gtest/gtest.h>
#include <memory>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using duct::ErrorCode;
using duct::render_residency::EnvironmentResidencyPolicy;
using duct::render_residency::RenderResidencyManager;
using duct::render_residency::RenderResidencyState;
using duct::rhi::GpuMemoryHeapBudget;
using duct::rhi::GpuMemoryPressureLevel;
using duct::resource::EnvironmentResource;
using duct::resource::MaterialResource;
using duct::resource::MeshResource;
using duct::resource::ResourceHandle;
using duct::resource::StaticMeshVertex;
using duct::resource::TextureResource;
using duct::tests::rendering::MockDevice;

constexpr std::size_t kMaterialResidentBytesPerEntry = 48;

[[nodiscard]] auto MakeTriangleMesh() -> MeshResource {
    return MeshResource(
        std::vector<StaticMeshVertex>{
            {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        },
        std::vector<std::uint32_t>{0, 1, 2},
        std::vector<MeshResource::SubMesh>{{.indexOffset = 0, .indexCount = 3, .materialSlot = 7}});
}

[[nodiscard]] auto
MakeTexture(std::uint32_t width, std::uint32_t height,
            duct::resource::TextureFormat format = duct::resource::TextureFormat::R8G8B8A8_UNorm)
    -> TextureResource {
    const std::size_t bytesPerPixel =
        format == duct::resource::TextureFormat::R16G16B16A16_SFloat ? 8U : 4U;
    std::vector<std::byte> pixels(static_cast<std::size_t>(width) * height * bytesPerPixel,
                                  std::byte{0x7f});
    return TextureResource(width, height, format, std::move(pixels));
}

[[nodiscard]] auto MipChainTexelCount(std::uint32_t size, std::uint32_t mipLevels) -> std::size_t {
    std::size_t total = 0;
    for (std::uint32_t mip = 0; mip < mipLevels; ++mip) {
        const std::uint32_t extent = std::max(1U, size >> mip);
        total += static_cast<std::size_t>(extent) * extent;
    }
    return total;
}

[[nodiscard]] auto CubeBytes(std::uint32_t size, std::uint32_t mipLevels, std::byte fill)
    -> std::vector<std::byte> {
    return std::vector<std::byte>(6U * MipChainTexelCount(size, mipLevels) * 8U, fill);
}

[[nodiscard]] auto MakeEnvironment() -> EnvironmentResource {
    duct::resource::EnvironmentResourceDesc desc;
    desc.envCubemapSize = 2;
    desc.envCubemapMipLevels = 2;
    desc.irradianceSize = 1;
    desc.prefilterSize = 2;
    desc.prefilterMipLevels = 2;
    desc.maxPrefilterLod = 1.0F;
    desc.envCubemapPixels = CubeBytes(2, 2, std::byte{0x11});
    desc.irradiancePixels = CubeBytes(1, 1, std::byte{0x22});
    desc.prefilterPixels = CubeBytes(2, 2, std::byte{0x33});
    auto result = duct::resource::CreateEnvironmentResource(std::move(desc));
    EXPECT_TRUE(result.IsOk()) << result.GetMessage();
    return std::move(result).Unwrap();
}

struct ResidencyHarness {
    MockDevice device;
    std::unique_ptr<duct::gpu::GPUResourceBridge> bridge;
    std::unique_ptr<RenderResidencyManager> manager;

    ResidencyHarness() {
        device.SetSwapchain(64, 64, duct::rhi::Format::R8G8B8A8_UNorm);
        auto frame = device.BeginFrame();
        EXPECT_TRUE(frame.IsOk()) << frame.GetMessage();
        bridge = std::move(duct::gpu::GPUResourceBridge::Create(device)).Unwrap();
        auto materialLayout = duct::tests::rendering::CreateMockMaterialBindGroupLayout(device);
        auto environmentLayout = RenderResidencyManager::CreateEnvironmentBindGroupLayout(device);
        manager = std::make_unique<RenderResidencyManager>(device, *bridge, materialLayout,
                                                           environmentLayout.Unwrap());
    }

    ~ResidencyHarness() { device.AbortFrame(); }
};

} // namespace

TEST(RenderResidencyManager, MeshResidencyOwnsBuffersSubmeshesBoundsAndMetrics) {
    ResidencyHarness harness;
    auto mesh = MakeTriangleMesh();
    auto handle = ResourceHandle<MeshResource>{1, 1};

    auto result = harness.manager->GetOrUploadMesh(handle, mesh);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto& record = result.Unwrap().get();

    EXPECT_EQ(record.state, RenderResidencyState::Resident);
    EXPECT_EQ(record.resourceHandle, handle);
    EXPECT_TRUE(record.vertexBuffer.IsValid());
    EXPECT_TRUE(record.indexBuffer.IsValid());
    EXPECT_EQ(record.vertexCount, mesh.GetVertexCount());
    EXPECT_EQ(record.indexCount, mesh.GetIndexCount());
    ASSERT_EQ(record.subMeshes.size(), 1U);
    EXPECT_EQ(record.subMeshes[0].materialSlot, 7U);
    EXPECT_EQ(record.bounds.min.x, mesh.GetBoundingBox().min.x);
    EXPECT_EQ(record.residentByteSize,
              mesh.GetStaticVertexBytes().size() + std::as_bytes(mesh.GetIndices()).size());

    const auto& metrics = harness.manager->Metrics();
    EXPECT_EQ(metrics.residentMeshCount, 1U);
    EXPECT_EQ(metrics.residentBytes, record.residentByteSize);

    auto hit = harness.manager->GetOrUploadMesh(handle, mesh);
    ASSERT_TRUE(hit.IsOk()) << hit.GetMessage();
    EXPECT_EQ(hit.Unwrap().get().vertexBuffer, record.vertexBuffer);
    EXPECT_EQ(harness.manager->Metrics().residentMeshCount, 1U);
}

TEST(RenderResidencyManager, TextureResidencyTracksColorSpaceMipLayerReadinessAndFailedUploads) {
    ResidencyHarness harness;
    auto texture = MakeTexture(2, 2);
    auto handle = ResourceHandle<TextureResource>{2, 1};
    const duct::render_residency::TextureResidencyPolicy baseColorPolicy{
        .slot = duct::resource::MaterialTextureSlot::BaseColor,
        .colorSpace = duct::resource::MaterialColorSpace::SRGB,
    };

    auto uploaded = harness.manager->GetOrUploadTexture(handle, texture, baseColorPolicy);
    ASSERT_TRUE(uploaded.IsOk()) << uploaded.GetMessage();
    const auto& record = uploaded.Unwrap().get();

    EXPECT_EQ(record.state, RenderResidencyState::Resident);
    EXPECT_EQ(record.colorSpace, duct::resource::MaterialColorSpace::SRGB);
    EXPECT_EQ(record.mipReadiness.size(), 1U);
    EXPECT_TRUE(record.mipReadiness[0].resident);
    EXPECT_EQ(record.layerReadiness.size(), 1U);
    EXPECT_TRUE(record.layerReadiness[0].resident);
    EXPECT_TRUE(record.texture.IsValid());
    EXPECT_TRUE(record.sampler.IsValid());
    EXPECT_EQ(harness.manager->Metrics().residentTextureCount, 1U);

    auto cacheHit = harness.manager->GetOrUploadTexture(handle, texture, baseColorPolicy);
    ASSERT_TRUE(cacheHit.IsOk()) << cacheHit.GetMessage();
    EXPECT_EQ(cacheHit.Unwrap().get().handle, record.handle);

    auto normalPolicyUpload = harness.manager->GetOrUploadTexture(
        handle, texture,
        duct::render_residency::TextureResidencyPolicy{
            .slot = duct::resource::MaterialTextureSlot::Normal,
            .colorSpace = duct::resource::MaterialColorSpace::Normal,
        });
    ASSERT_TRUE(normalPolicyUpload.IsOk()) << normalPolicyUpload.GetMessage();
    const auto& normalRecord = normalPolicyUpload.Unwrap().get();
    EXPECT_EQ(normalRecord.resourceHandle, handle);
    EXPECT_EQ(normalRecord.slot, duct::resource::MaterialTextureSlot::Normal);
    EXPECT_EQ(normalRecord.colorSpace, duct::resource::MaterialColorSpace::Normal);
    EXPECT_NE(normalRecord.handle, record.handle);
    EXPECT_EQ(harness.manager->Metrics().residentTextureCount, 2U);

    harness.device.SetFailNextCopyBufferToTexture(true);
    auto failedTexture = MakeTexture(2, 2);
    auto failed = harness.manager->GetOrUploadTexture(
        ResourceHandle<TextureResource>{3, 1}, failedTexture,
        duct::render_residency::TextureResidencyPolicy{
            .slot = duct::resource::MaterialTextureSlot::Normal,
            .colorSpace = duct::resource::MaterialColorSpace::Normal,
        });
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(harness.manager->Metrics().failedRequests, 1U);
    EXPECT_EQ(harness.manager->Metrics().residentTextureCount, 2U);
}

TEST(RenderResidencyManager, MaterialResidencyKeyIncludesMaterialAndSelectedTexturePolicy) {
    ResidencyHarness harness;

    auto fallbackTexture = duct::render_assets::material::MakeStandardPBRFallbackTexture(
        duct::resource::MaterialTextureSlot::BaseColor);
    ASSERT_TRUE(fallbackTexture.IsOk());
    auto fallback = harness.manager->CreateExplicitTextureEntry(
        fallbackTexture.Unwrap(), "standard_pbr_policy_fallback_base_color",
        duct::resource::MaterialTextureSlot::BaseColor);
    ASSERT_TRUE(fallback.IsOk()) << fallback.GetMessage();

    auto uploadedTexture = MakeTexture(1, 1);
    auto uploaded = harness.manager->GetOrUploadTexture(
        ResourceHandle<TextureResource>{9, 1}, uploadedTexture,
        duct::render_residency::TextureResidencyPolicy{
            .slot = duct::resource::MaterialTextureSlot::BaseColor,
            .colorSpace = duct::resource::MaterialColorSpace::SRGB,
        });
    ASSERT_TRUE(uploaded.IsOk()) << uploaded.GetMessage();
    auto uploadedAsNormal = harness.manager->GetOrUploadTexture(
        ResourceHandle<TextureResource>{9, 1}, uploadedTexture,
        duct::render_residency::TextureResidencyPolicy{
            .slot = duct::resource::MaterialTextureSlot::Normal,
            .colorSpace = duct::resource::MaterialColorSpace::Normal,
        });
    ASSERT_TRUE(uploadedAsNormal.IsOk()) << uploadedAsNormal.GetMessage();
    ASSERT_NE(uploaded.Unwrap().get().handle, uploadedAsNormal.Unwrap().get().handle);

    MaterialResource material({0.3f, 0.4f, 0.5f, 1.0f}, 0.0f, 0.5f);
    auto materialHandle = ResourceHandle<MaterialResource>{4, 1};

    auto first = harness.manager->GetOrUploadMaterial(
        materialHandle, material, fallback.Unwrap().get(), fallback.Unwrap().get(),
        fallback.Unwrap().get(), fallback.Unwrap().get());
    ASSERT_TRUE(first.IsOk()) << first.GetMessage();
    auto second = harness.manager->GetOrUploadMaterial(
        materialHandle, material, uploaded.Unwrap().get(), fallback.Unwrap().get(),
        fallback.Unwrap().get(), fallback.Unwrap().get());
    ASSERT_TRUE(second.IsOk()) << second.GetMessage();
    auto third = harness.manager->GetOrUploadMaterial(
        materialHandle, material, uploaded.Unwrap().get(), uploadedAsNormal.Unwrap().get(),
        fallback.Unwrap().get(), fallback.Unwrap().get());
    ASSERT_TRUE(third.IsOk()) << third.GetMessage();

    EXPECT_NE(first.Unwrap().get().bindGroup, second.Unwrap().get().bindGroup);
    EXPECT_NE(second.Unwrap().get().bindGroup, third.Unwrap().get().bindGroup);
    EXPECT_NE(second.Unwrap().get().normalTexture, third.Unwrap().get().normalTexture);
    EXPECT_EQ(harness.manager->Metrics().residentMaterialCount, 3U);
    const auto expectedResidentBytes = harness.manager->Metrics().residentTextureBytes +
                                       harness.manager->Metrics().residentMaterialBytes;
    EXPECT_EQ(harness.manager->Metrics().residentBytes, expectedResidentBytes);
    EXPECT_EQ(harness.manager->Metrics().residentMaterialBytes,
              3U * kMaterialResidentBytesPerEntry);
}

TEST(RenderResidencyManager, ExplicitTextureAndMaterialEntriesAreIncludedInMetrics) {
    ResidencyHarness harness;
    auto fallbackTexture = duct::render_assets::material::MakeStandardPBRFallbackTexture(
        duct::resource::MaterialTextureSlot::BaseColor);
    ASSERT_TRUE(fallbackTexture.IsOk());

    auto explicitTexture = harness.manager->CreateExplicitTextureEntry(
        fallbackTexture.Unwrap(), "explicit_metrics_base_color",
        duct::resource::MaterialTextureSlot::BaseColor);
    ASSERT_TRUE(explicitTexture.IsOk()) << explicitTexture.GetMessage();
    EXPECT_EQ(harness.manager->Metrics().residentTextureCount, 1U);
    EXPECT_GT(harness.manager->Metrics().residentTextureBytes, 0U);

    MaterialResource material = duct::render_assets::material::MakeStandardPBRFallbackMaterial();
    auto explicitMaterial = harness.manager->CreateExplicitMaterialEntry(
        "explicit_metrics_material", material, explicitTexture.Unwrap().get(),
        explicitTexture.Unwrap().get(), explicitTexture.Unwrap().get(),
        explicitTexture.Unwrap().get());
    ASSERT_TRUE(explicitMaterial.IsOk()) << explicitMaterial.GetMessage();
    EXPECT_EQ(harness.manager->Metrics().residentMaterialCount, 1U);
    EXPECT_EQ(harness.manager->Metrics().residentMaterialBytes, kMaterialResidentBytesPerEntry);
    EXPECT_EQ(harness.manager->Metrics().residentBytes,
              harness.manager->Metrics().residentTextureBytes + kMaterialResidentBytesPerEntry);
}

TEST(RenderResidencyManager, ExplicitMaterialPolicyRejectsEmptyPolicyAndInvalidMaterial) {
    ResidencyHarness harness;
    auto fallbackTexture = duct::render_assets::material::MakeStandardPBRFallbackTexture(
        duct::resource::MaterialTextureSlot::BaseColor);
    ASSERT_TRUE(fallbackTexture.IsOk());
    auto fallback = harness.manager->CreateExplicitTextureEntry(
        fallbackTexture.Unwrap(), "fallback", duct::resource::MaterialTextureSlot::BaseColor);
    ASSERT_TRUE(fallback.IsOk()) << fallback.GetMessage();

    MaterialResource valid = duct::render_assets::material::MakeStandardPBRFallbackMaterial();
    auto emptyPolicy = harness.manager->CreateExplicitMaterialEntry(
        "", valid, fallback.Unwrap().get(), fallback.Unwrap().get(), fallback.Unwrap().get(),
        fallback.Unwrap().get());
    EXPECT_TRUE(emptyPolicy.IsErr());

    MaterialResource invalid({1.0f, 1.0f, 1.0f, 1.0f}, 1.5f, 0.5f);
    auto invalidResult = harness.manager->GetOrUploadMaterial(
        ResourceHandle<MaterialResource>{5, 1}, invalid, fallback.Unwrap().get(),
        fallback.Unwrap().get(), fallback.Unwrap().get(), fallback.Unwrap().get());
    EXPECT_TRUE(invalidResult.IsErr());
    EXPECT_EQ(invalidResult.GetError(), ErrorCode::InvalidData);
}

TEST(RenderResidencyManager, EnvironmentResidencyRequiresExplicitInertPolicy) {
    ResidencyHarness harness;

    auto denied =
        harness.manager->GetInertEnvironment(EnvironmentResidencyPolicy::RequireActiveEnvironment);
    EXPECT_TRUE(denied.IsErr());

    auto allowed =
        harness.manager->GetInertEnvironment(EnvironmentResidencyPolicy::AllowNoEnvironment);
    ASSERT_TRUE(allowed.IsOk()) << allowed.GetMessage();
    EXPECT_EQ(allowed.Unwrap().get().state, RenderResidencyState::Resident);
    EXPECT_TRUE(allowed.Unwrap().get().inert);
    EXPECT_EQ(harness.manager->Metrics().residentEnvironmentCount, 1U);
}

TEST(RenderResidencyManager, EnvironmentResidencyOwnsCubemapIrradiancePrefilterAndBrdfRecords) {
    ResidencyHarness harness;
    auto brdfTexture = MakeTexture(1, 1, duct::resource::TextureFormat::R16G16_SFloat);
    auto brdf = harness.manager->GetOrUploadTexture(
        ResourceHandle<TextureResource>{6, 1}, brdfTexture,
        duct::render_residency::TextureResidencyPolicy{
            .slot = duct::resource::MaterialTextureSlot::MetallicRoughness,
            .colorSpace = duct::resource::MaterialColorSpace::Data,
        });
    ASSERT_TRUE(brdf.IsOk()) << brdf.GetMessage();
    auto environment = MakeEnvironment();

    auto result = harness.manager->GetOrUploadEnvironment(ResourceHandle<EnvironmentResource>{7, 1},
                                                          environment, brdf.Unwrap().get());
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto& record = result.Unwrap().get();

    EXPECT_TRUE(record.envCubemap.texture.IsValid());
    EXPECT_TRUE(record.irradianceCubemap.texture.IsValid());
    EXPECT_TRUE(record.prefilterCubemap.texture.IsValid());
    EXPECT_EQ(record.brdfLut.texture, brdf.Unwrap().get().texture);
    EXPECT_EQ(record.prefilterCubemap.mipReadiness.size(), environment.GetPrefilterMipLevels());
    EXPECT_EQ(record.maxPrefilterLod, environment.GetMaxPrefilterLod());
    EXPECT_EQ(harness.manager->Metrics().residentEnvironmentCount, 1U);
}

TEST(RenderResidencyManager, PressureSignalRequestsEvictionWithoutDestroyingResidencyRecords) {
    ResidencyHarness harness;
    auto mesh = MakeTriangleMesh();
    const auto meshHandle = ResourceHandle<MeshResource>{30, 1};
    auto meshRecord = harness.manager->GetOrUploadMesh(meshHandle, mesh);
    ASSERT_TRUE(meshRecord.IsOk()) << meshRecord.GetMessage();

    auto texture = MakeTexture(2, 2);
    const auto textureHandle = ResourceHandle<TextureResource>{31, 1};
    auto textureRecord = harness.manager->GetOrUploadTexture(
        textureHandle, texture,
        duct::render_residency::TextureResidencyPolicy{
            .slot = duct::resource::MaterialTextureSlot::BaseColor,
            .colorSpace = duct::resource::MaterialColorSpace::SRGB,
        });
    ASSERT_TRUE(textureRecord.IsOk()) << textureRecord.GetMessage();

    duct::rhi::GpuMemoryBudgetSnapshot criticalBudget;
    criticalBudget.sampleSerial = 7;
    criticalBudget.heaps.push_back(GpuMemoryHeapBudget{
        .domain = duct::rhi::GpuMemoryDomain::DeviceLocal,
        .budgetClass = duct::rhi::GpuMemoryBudgetClass::Default,
        .usageBytes = 960,
        .budgetBytes = 1000,
        .pressureLevel = GpuMemoryPressureLevel::Critical,
        .budgetSupported = true,
        .debugName = "deterministic heap",
    });

    auto signal = harness.manager->CapturePressureSignal(criticalBudget);
    EXPECT_TRUE(signal.evictionRequested);
    EXPECT_EQ(signal.pressureLevel, GpuMemoryPressureLevel::Critical);
    EXPECT_EQ(signal.budgetSampleSerial, 7u);
    EXPECT_GE(signal.candidates.size(), 2U);
    EXPECT_EQ(harness.manager->Metrics().evictionRequests, 1U);
    EXPECT_EQ(harness.manager->GetMesh(meshHandle)->state, RenderResidencyState::Resident);
    EXPECT_EQ(harness.manager
                  ->GetTexture(textureHandle,
                               duct::render_residency::TextureResidencyPolicy{
                                   .slot = duct::resource::MaterialTextureSlot::BaseColor,
                                   .colorSpace = duct::resource::MaterialColorSpace::SRGB,
                               })
                  ->state,
              RenderResidencyState::Resident);
}

TEST(RenderResidencyManager, DeviceLostInvalidatesRecordsAndShutdownDestroysInExplicitOrder) {
    ResidencyHarness harness;

    auto mesh = MakeTriangleMesh();
    auto meshResult = harness.manager->GetOrUploadMesh(ResourceHandle<MeshResource>{8, 1}, mesh);
    ASSERT_TRUE(meshResult.IsOk()) << meshResult.GetMessage();
    auto texture = MakeTexture(1, 1);
    auto textureResult = harness.manager->GetOrUploadTexture(
        ResourceHandle<TextureResource>{9, 1}, texture,
        duct::render_residency::TextureResidencyPolicy{
            .slot = duct::resource::MaterialTextureSlot::BaseColor,
            .colorSpace = duct::resource::MaterialColorSpace::SRGB,
        });
    ASSERT_TRUE(textureResult.IsOk()) << textureResult.GetMessage();

    harness.manager->InvalidateForDeviceLost();
    EXPECT_EQ(harness.manager->Metrics().deviceLostInvalidationCount, 1U);
    EXPECT_EQ(harness.manager->GetMesh(ResourceHandle<MeshResource>{8, 1})->state,
              RenderResidencyState::DeviceLost);
    const duct::render_residency::TextureResidencyPolicy texturePolicy{
        .slot = duct::resource::MaterialTextureSlot::BaseColor,
        .colorSpace = duct::resource::MaterialColorSpace::SRGB,
    };
    EXPECT_EQ(
        harness.manager->GetTexture(ResourceHandle<TextureResource>{9, 1}, texturePolicy)->state,
        RenderResidencyState::DeviceLost);
    EXPECT_TRUE(
        harness.manager->GetOrUploadMesh(ResourceHandle<MeshResource>{10, 1}, mesh).IsErr());

    harness.manager->Shutdown();
    const auto& order = harness.manager->LastShutdownDestroyOrder();
    ASSERT_GE(order.size(), 2U);
    EXPECT_EQ(order[0], duct::render_residency::RenderResidencyDestroyKind::Environment);
    EXPECT_EQ(order[1], duct::render_residency::RenderResidencyDestroyKind::Material);
    EXPECT_EQ(harness.manager->Metrics().residentMeshCount, 0U);
    EXPECT_EQ(harness.manager->Metrics().residentTextureCount, 0U);
    EXPECT_EQ(harness.manager->Metrics().residentBytes, 0U);
}

TEST(RenderResidencyManager, NonCopyableNonMovable) {
    static_assert(!std::is_copy_constructible_v<RenderResidencyManager>);
    static_assert(!std::is_copy_assignable_v<RenderResidencyManager>);
    static_assert(!std::is_move_constructible_v<RenderResidencyManager>);
    static_assert(!std::is_move_assignable_v<RenderResidencyManager>);
}
