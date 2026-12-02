#include "engine/rendering/d3d12/d3d12_resource_registry.h"
#include "engine/rendering/d3d12/execution/d3d12_recorded_uses.h"

#include <gtest/gtest.h>

#include <string_view>
#include <type_traits>

namespace {

using duct::ErrorCode;
using duct::rhi::AccelerationStructureHandle;
using duct::rhi::Backend;
using duct::rhi::BindGroupHandle;
using duct::rhi::BufferHandle;
using duct::rhi::PipelineHandle;
using duct::rhi::d3d12::BackendCapabilitySnapshot;
using duct::rhi::d3d12::GraphicsPipelineRecord;
using duct::rhi::d3d12::MakeFeatureProfile;
using duct::rhi::d3d12::MakeRequiredDeviceCapabilities;
using duct::rhi::d3d12::PipelineLayoutRecord;
using duct::rhi::d3d12::RegistryRecordState;
using duct::rhi::d3d12::ReleasePlacedBackingReference;
using duct::rhi::d3d12::RequiredCapabilitySet;
using duct::rhi::d3d12::ResourceRegistries;
using duct::rhi::d3d12::ShaderModuleRecord;
using duct::rhi::d3d12::ValidateRequiredCapabilities;
using duct::rhi::d3d12::ValidateRequiredDeviceCapabilities;

TEST(D3D12ResourceRegistry, RecordingTracksFullHandleIdentityAcrossEpochWrap) {
    duct::rhi::d3d12::CommandListUses uses;
    const BufferHandle original{7, 1}, replacement{7, 2};
    uses.Begin();
    for (auto handle : {original, replacement, original, replacement})
        uses.buffers.Track(handle, uses.recordEpoch);
    const auto first = uses.buffers.Handles();
    ASSERT_EQ(first.size(), 2U);
    EXPECT_EQ(first[0], original);
    EXPECT_EQ(first[1], replacement);
    uses.recordEpoch = UINT32_MAX;
    uses.Begin();
    EXPECT_TRUE(uses.buffers.Handles().empty());
    uses.buffers.Track(original, uses.recordEpoch);
    ASSERT_EQ(uses.buffers.Handles().size(), 1U);
    EXPECT_EQ(uses.buffers.Handles().front(), original);
    EXPECT_EQ(uses.buffers.Handles().data(), first.data());
}

TEST(D3D12ResourceRegistry, BufferLookupRejectsInvalidDestroyedAndStaleHandles) {
    ResourceRegistries registries;

    auto invalid = registries.buffers.Lookup(BufferHandle{}, "GetBufferInfo");
    ASSERT_TRUE(invalid.IsErr());
    EXPECT_EQ(invalid.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(invalid.GetError().Message().find("GetBufferInfo"), std::string_view::npos);
    EXPECT_NE(invalid.GetError().Message().find("invalid Buffer handle"), std::string_view::npos);

    auto handle = registries.buffers.Allocate("vertex-buffer");
    auto live = registries.buffers.Lookup(handle, "GetBufferInfo");
    ASSERT_TRUE(live.IsOk()) << live.GetError().Message();
    EXPECT_EQ(live.Unwrap().get().generation, handle.generation);
    EXPECT_EQ(live.Unwrap().get().state, RegistryRecordState::Live);
    live.Unwrap().get().info.size = 4096;
    live.Unwrap().get().desc.debugName = "old-buffer-desc";

    registries.buffers.Destroy(handle);
    auto destroyed = registries.buffers.Lookup(handle, "GetBufferInfo");
    ASSERT_TRUE(destroyed.IsErr());
    EXPECT_EQ(destroyed.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(destroyed.GetError().Message().find("stale or destroyed Buffer handle"),
              std::string_view::npos);

    auto next = registries.buffers.Allocate("vertex-buffer-2");
    EXPECT_EQ(next.index, handle.index);
    EXPECT_NE(next.generation, handle.generation);
    auto nextRecord = registries.buffers.Lookup(next, "GetBufferInfo");
    ASSERT_TRUE(nextRecord.IsOk()) << nextRecord.GetError().Message();
    EXPECT_EQ(nextRecord.Unwrap().get().info.size, 0u);
    EXPECT_EQ(nextRecord.Unwrap().get().desc.debugName, nullptr);

    auto stale = registries.buffers.Lookup(handle, "GetBufferInfo");
    ASSERT_TRUE(stale.IsErr());
    EXPECT_NE(stale.GetError().Message().find("stale or destroyed Buffer handle"),
              std::string_view::npos);
}

TEST(D3D12ResourceRegistry, PipelineLayoutAndGraphicsPipelineHandlesDoNotAlias) {
    ResourceRegistries registries;

    const PipelineHandle layout = registries.pipelineLayouts.Allocate("main-layout");
    const PipelineHandle pipeline = registries.graphicsPipelines.Allocate("main-pipeline");

    EXPECT_EQ(layout.index, pipeline.index);
    EXPECT_NE(layout.generation, pipeline.generation);

    auto wrongLayout =
        registries.pipelineLayouts.Lookup(pipeline, "CreateGraphicsPipeline pipelineLayout");
    EXPECT_TRUE(wrongLayout.IsErr());
    EXPECT_NE(wrongLayout.GetError().Message().find("PipelineLayout"), std::string_view::npos);

    auto wrongPipeline = registries.graphicsPipelines.Lookup(layout, "SetPipeline");
    EXPECT_TRUE(wrongPipeline.IsErr());
    EXPECT_NE(wrongPipeline.GetError().Message().find("GraphicsPipeline"), std::string_view::npos);

    auto realLayout = registries.pipelineLayouts.Lookup(layout, "CreateGraphicsPipeline");
    auto realPipeline = registries.graphicsPipelines.Lookup(pipeline, "SetPipeline");
    ASSERT_TRUE(realLayout.IsOk()) << realLayout.GetError().Message();
    ASSERT_TRUE(realPipeline.IsOk()) << realPipeline.GetError().Message();
    EXPECT_EQ(realLayout.Unwrap().get().generation, layout.generation);
    EXPECT_EQ(realPipeline.Unwrap().get().generation, pipeline.generation);
}

TEST(D3D12ResourceRegistry, NativeSlotIsNotRecycledUntilBothQueuePointsRetire) {
    using duct::rhi::GpuFrontier;
    for (bool graphicsFirst : {false, true}) {
        SCOPED_TRACE(graphicsFirst);
        ResourceRegistries registries;
        const auto shared = registries.buffers.Allocate("shared buffer");
        ASSERT_TRUE(registries.buffers.Retire(shared, {{11, 0, 3}, 42}).IsOk());
        registries.buffers.ReleaseRetired(graphicsFirst ? GpuFrontier{{11, 0, 0}, 42}
                                                        : GpuFrontier{{0, 0, 3}, 42});
        EXPECT_FALSE(registries.buffers.WasReleased(shared));
        EXPECT_NE(registries.buffers.Allocate("new buffer").index, shared.index);
        registries.buffers.ReleaseRetired({{11, 0, 3}, 42});
        EXPECT_TRUE(registries.buffers.WasReleased(shared));
        const auto recycled = registries.buffers.Allocate("recycled buffer");
        EXPECT_EQ(recycled.index, shared.index);
        EXPECT_NE(recycled.generation, shared.generation);
    }
}

TEST(D3D12ResourceRegistry, RetiredBindGroupLookupReturnsExplicitError) {
    ResourceRegistries registries;

    const BindGroupHandle handle = registries.bindGroups.Allocate("frame-bind-group");
    const auto zeroRetire = registries.bindGroups.Retire(handle, {});
    ASSERT_TRUE(zeroRetire.IsErr());
    EXPECT_EQ(zeroRetire.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(zeroRetire.GetError().Message().find("non-zero"), std::string_view::npos);

    const auto invalidRetire =
        registries.bindGroups.Retire(BindGroupHandle{}, duct::rhi::GpuFrontier{{17, 0, 0}, 1});
    ASSERT_TRUE(invalidRetire.IsErr());
    EXPECT_EQ(invalidRetire.GetError().Code(), ErrorCode::InvalidData);

    const auto retire = registries.bindGroups.Retire(handle, duct::rhi::GpuFrontier{{17, 0, 0}, 1});
    ASSERT_TRUE(retire.IsOk()) << retire.GetError().Message();

    auto retired = registries.bindGroups.Lookup(handle, "UpdateBindGroup");
    ASSERT_TRUE(retired.IsErr());
    EXPECT_EQ(retired.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(retired.GetError().Message().find("retired BindGroup handle"),
              std::string_view::npos);
    EXPECT_NE(retired.GetError().Message().find("frontier=(17,0,0)"), std::string_view::npos);
}

TEST(D3D12ResourceRegistry, AccelerationStructureRecordsAreTrackedSeparately) {
    ResourceRegistries registries;

    const AccelerationStructureHandle handle =
        registries.accelerationStructures.Allocate("scene-tlas");
    auto record = registries.accelerationStructures.Lookup(handle, "GetAccelerationStructureInfo");
    ASSERT_TRUE(record.IsOk()) << record.GetError().Message();
    EXPECT_EQ(record.Unwrap().get().generation, handle.generation);

    registries.accelerationStructures.Destroy(handle);
    auto destroyed =
        registries.accelerationStructures.Lookup(handle, "GetAccelerationStructureInfo");
    EXPECT_TRUE(destroyed.IsErr());
}

TEST(D3D12FeatureProfile, ResourceDrawProfileAdvertisesImplementedCapabilitiesOnly) {
    BackendCapabilitySnapshot captured{};
    captured.resourceBindingTier = 3;
    captured.rootSignatureVersionMajor = 1;
    captured.rootSignatureVersionMinor = 1;
    captured.dxrSupported = true;
    captured.memoryBudgetSupported = true;
    captured.copyOffsetAlignment = 1024;
    captured.copyRowPitchAlignment = 512;
    captured.placedBufferAlignment = 131072;
    captured.placedTextureAlignment = 262144;
    captured.backingBlockAlignment = 524288;

    const auto profile = MakeFeatureProfile(captured);

    EXPECT_EQ(profile.backend, Backend::D3D12);
    EXPECT_EQ(profile.maxPushConstantBytes, 128u);
    EXPECT_EQ(profile.maxBindGroups, 8u);
    EXPECT_TRUE(profile.supportsCombinedImageSampler);
    EXPECT_FALSE(profile.supportsSeparateTextureSampler);
    EXPECT_TRUE(profile.supportsAccelerationStructures);
    EXPECT_TRUE(profile.supportsMemoryBudget);
    EXPECT_EQ(profile.limits.bufferCopyOffsetAlignment, captured.copyOffsetAlignment);
    EXPECT_EQ(profile.limits.bufferCopyRowPitchAlignment, captured.copyRowPitchAlignment);
    EXPECT_EQ(profile.limits.placedBufferAlignment, captured.placedBufferAlignment);
    EXPECT_EQ(profile.limits.placedTextureAlignment, captured.placedTextureAlignment);
    EXPECT_EQ(profile.limits.backingBlockAlignment, captured.backingBlockAlignment);
}

TEST(D3D12FeatureProfile, RequiredCapabilityValidationProducesSetupTimeErrors) {
    BackendCapabilitySnapshot captured{};
    captured.resourceBindingTier = 1;
    captured.rootSignatureVersionMajor = 1;
    captured.rootSignatureVersionMinor = 0;
    captured.dxrSupported = false;
    captured.memoryBudgetSupported = false;
    captured.memoryBudgetDiagnostic = "DXGI budget query unavailable";

    RequiredCapabilitySet tierRequirement{};
    tierRequirement.minResourceBindingTier = 3;
    auto tier = ValidateRequiredCapabilities(captured, tierRequirement, "Forward setup");
    ASSERT_TRUE(tier.IsErr());
    EXPECT_EQ(tier.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(tier.GetError().Message().find("Forward setup"), std::string_view::npos);
    EXPECT_NE(tier.GetError().Message().find("binding tier 1"), std::string_view::npos);

    RequiredCapabilitySet rootSignatureRequirement{};
    rootSignatureRequirement.minRootSignatureVersionMinor = 1;
    auto root = ValidateRequiredCapabilities(captured, rootSignatureRequirement, "PSO setup");
    ASSERT_TRUE(root.IsErr());
    EXPECT_NE(root.GetError().Message().find("root signature version 1.0"), std::string_view::npos);

    RequiredCapabilitySet dxrRequirement{};
    dxrRequirement.requireDxr = true;
    auto dxr = ValidateRequiredCapabilities(captured, dxrRequirement, "RT setup");
    ASSERT_TRUE(dxr.IsErr());
    EXPECT_NE(dxr.GetError().Message().find("DXR support is required"), std::string_view::npos);

    RequiredCapabilitySet budgetRequirement{};
    budgetRequirement.requireMemoryBudget = true;
    auto budget = ValidateRequiredCapabilities(captured, budgetRequirement, "residency setup");
    ASSERT_TRUE(budget.IsErr());
    EXPECT_NE(budget.GetError().Message().find("DXGI budget query unavailable"),
              std::string_view::npos);

    RequiredCapabilitySet resourceDrawRequirement{};
    auto resourceDraw =
        ValidateRequiredCapabilities(captured, resourceDrawRequirement, "resource-draw setup");
    EXPECT_TRUE(resourceDraw.IsOk()) << resourceDraw.GetError().Message();
}

TEST(D3D12FeatureProfile, DeviceCreateContractRequiresRootSignatureOneOne) {
    const RequiredCapabilitySet requirements = MakeRequiredDeviceCapabilities();
    EXPECT_EQ(requirements.minRootSignatureVersionMajor, 1u);
    EXPECT_EQ(requirements.minRootSignatureVersionMinor, 1u);

    BackendCapabilitySnapshot captured{};
    captured.rootSignatureVersionMajor = 1;
    captured.rootSignatureVersionMinor = 0;

    auto missingRootSignature = ValidateRequiredDeviceCapabilities(captured);
    ASSERT_TRUE(missingRootSignature.IsErr());
    EXPECT_EQ(missingRootSignature.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(missingRootSignature.GetError().Message().find("Device::Create"),
              std::string_view::npos);
    EXPECT_NE(missingRootSignature.GetError().Message().find("root signature version 1.0"),
              std::string_view::npos);
    EXPECT_NE(missingRootSignature.GetError().Message().find("required version 1.1"),
              std::string_view::npos);

    captured.rootSignatureVersionMinor = 1;
    auto supported = ValidateRequiredDeviceCapabilities(captured);
    EXPECT_TRUE(supported.IsOk()) << supported.GetError().Message();
}

TEST(D3D12ResourceRegistry, PlacedResourceBackingReferenceReleaseRejectsZeroLiveCount) {
    duct::rhi::d3d12::BackingBlockRecord backing{};
    backing.livePlacedResourceCount = 2;

    auto first = ReleasePlacedBackingReference(backing, "ReleaseBuffer backing");
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    EXPECT_EQ(backing.livePlacedResourceCount, 1u);

    auto second = ReleasePlacedBackingReference(backing, "ReleaseTexture backing");
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_EQ(backing.livePlacedResourceCount, 0u);

    auto underflow = ReleasePlacedBackingReference(backing, "ReleaseTexture backing");
    ASSERT_TRUE(underflow.IsErr());
    EXPECT_EQ(underflow.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(backing.livePlacedResourceCount, 0u);
    EXPECT_NE(underflow.GetError().Message().find("ReleaseTexture backing"),
              std::string_view::npos);
    EXPECT_NE(underflow.GetError().Message().find("livePlacedResourceCount is already zero"),
              std::string_view::npos);
}

static_assert(!std::is_same_v<PipelineLayoutRecord, GraphicsPipelineRecord>);
static_assert(!std::is_same_v<ShaderModuleRecord, GraphicsPipelineRecord>);

} // namespace
