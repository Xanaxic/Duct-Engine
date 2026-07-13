#include "engine/rendering/d3d12/d3d12_resource_registry.h"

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
using duct::rhi::d3d12::D3D12BackendCapabilitySnapshot;
using duct::rhi::d3d12::D3D12GraphicsPipelineRecord;
using duct::rhi::d3d12::D3D12PipelineLayoutRecord;
using duct::rhi::d3d12::D3D12RegistryRecordState;
using duct::rhi::d3d12::D3D12RequiredCapabilitySet;
using duct::rhi::d3d12::D3D12ResourceRegistries;
using duct::rhi::d3d12::D3D12ShaderModuleRecord;
using duct::rhi::d3d12::MakeD3D12DeviceCreateRequiredCapabilities;
using duct::rhi::d3d12::MakeD3D12FeatureProfile;
using duct::rhi::d3d12::ReleaseD3D12PlacedResourceBackingReference;
using duct::rhi::d3d12::ValidateD3D12DeviceCreateRequiredCapabilities;
using duct::rhi::d3d12::ValidateD3D12RequiredCapabilities;

TEST(D3D12ResourceRegistry, BufferLookupRejectsInvalidDestroyedAndStaleHandles) {
    D3D12ResourceRegistries registries;

    auto invalid = registries.buffers.Lookup(BufferHandle{}, "GetBufferInfo");
    ASSERT_TRUE(invalid.IsErr());
    EXPECT_EQ(invalid.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(invalid.GetError().Message().find("GetBufferInfo"), std::string_view::npos);
    EXPECT_NE(invalid.GetError().Message().find("invalid Buffer handle"), std::string_view::npos);

    auto handle = registries.buffers.Allocate("vertex-buffer");
    auto live = registries.buffers.Lookup(handle, "GetBufferInfo");
    ASSERT_TRUE(live.IsOk()) << live.GetError().Message();
    EXPECT_EQ(live.Unwrap().get().generation, handle.generation);
    EXPECT_EQ(live.Unwrap().get().state, D3D12RegistryRecordState::Live);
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
    EXPECT_NE(stale.GetError().Message().find("stale or destroyed Buffer handle"), std::string_view::npos);
}

TEST(D3D12ResourceRegistry, PipelineLayoutAndGraphicsPipelineHandlesDoNotAlias) {
    D3D12ResourceRegistries registries;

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

TEST(D3D12ResourceRegistry, RetiredBindGroupLookupReturnsExplicitError) {
    D3D12ResourceRegistries registries;

    const BindGroupHandle handle = registries.bindGroups.Allocate("frame-bind-group");
    const auto zeroRetire = registries.bindGroups.Retire(handle, duct::rhi::GpuProgressValue{0});
    ASSERT_TRUE(zeroRetire.IsErr());
    EXPECT_EQ(zeroRetire.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(zeroRetire.GetError().Message().find("non-zero"), std::string_view::npos);

    const auto invalidRetire =
        registries.bindGroups.Retire(BindGroupHandle{}, duct::rhi::GpuProgressValue{17});
    ASSERT_TRUE(invalidRetire.IsErr());
    EXPECT_EQ(invalidRetire.GetError().Code(), ErrorCode::InvalidData);

    const auto retire = registries.bindGroups.Retire(handle, duct::rhi::GpuProgressValue{17});
    ASSERT_TRUE(retire.IsOk()) << retire.GetError().Message();

    auto retired = registries.bindGroups.Lookup(handle, "UpdateBindGroup");
    ASSERT_TRUE(retired.IsErr());
    EXPECT_EQ(retired.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(retired.GetError().Message().find("retired BindGroup handle"), std::string_view::npos);
    EXPECT_NE(retired.GetError().Message().find("progress=17"), std::string_view::npos);
}

TEST(D3D12ResourceRegistry, AccelerationStructureRecordsAreTrackedSeparately) {
    D3D12ResourceRegistries registries;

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
    D3D12BackendCapabilitySnapshot captured{};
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

    const auto profile = MakeD3D12FeatureProfile(captured);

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
    D3D12BackendCapabilitySnapshot captured{};
    captured.resourceBindingTier = 1;
    captured.rootSignatureVersionMajor = 1;
    captured.rootSignatureVersionMinor = 0;
    captured.dxrSupported = false;
    captured.memoryBudgetSupported = false;
    captured.memoryBudgetDiagnostic = "DXGI budget query unavailable";

    D3D12RequiredCapabilitySet tierRequirement{};
    tierRequirement.minResourceBindingTier = 3;
    auto tier = ValidateD3D12RequiredCapabilities(captured, tierRequirement, "Forward setup");
    ASSERT_TRUE(tier.IsErr());
    EXPECT_EQ(tier.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(tier.GetError().Message().find("Forward setup"), std::string_view::npos);
    EXPECT_NE(tier.GetError().Message().find("binding tier 1"), std::string_view::npos);

    D3D12RequiredCapabilitySet rootSignatureRequirement{};
    rootSignatureRequirement.minRootSignatureVersionMinor = 1;
    auto root = ValidateD3D12RequiredCapabilities(captured, rootSignatureRequirement, "PSO setup");
    ASSERT_TRUE(root.IsErr());
    EXPECT_NE(root.GetError().Message().find("root signature version 1.0"), std::string_view::npos);

    D3D12RequiredCapabilitySet dxrRequirement{};
    dxrRequirement.requireDxr = true;
    auto dxr = ValidateD3D12RequiredCapabilities(captured, dxrRequirement, "RT setup");
    ASSERT_TRUE(dxr.IsErr());
    EXPECT_NE(dxr.GetError().Message().find("DXR support is required"), std::string_view::npos);

    D3D12RequiredCapabilitySet budgetRequirement{};
    budgetRequirement.requireMemoryBudget = true;
    auto budget = ValidateD3D12RequiredCapabilities(captured, budgetRequirement, "residency setup");
    ASSERT_TRUE(budget.IsErr());
    EXPECT_NE(budget.GetError().Message().find("DXGI budget query unavailable"), std::string_view::npos);

    D3D12RequiredCapabilitySet resourceDrawRequirement{};
    auto resourceDraw =
        ValidateD3D12RequiredCapabilities(captured, resourceDrawRequirement, "resource-draw setup");
    EXPECT_TRUE(resourceDraw.IsOk()) << resourceDraw.GetError().Message();
}

TEST(D3D12FeatureProfile, DeviceCreateContractRequiresRootSignatureOneOne) {
    const D3D12RequiredCapabilitySet requirements =
        MakeD3D12DeviceCreateRequiredCapabilities();
    EXPECT_EQ(requirements.minRootSignatureVersionMajor, 1u);
    EXPECT_EQ(requirements.minRootSignatureVersionMinor, 1u);

    D3D12BackendCapabilitySnapshot captured{};
    captured.rootSignatureVersionMajor = 1;
    captured.rootSignatureVersionMinor = 0;

    auto missingRootSignature = ValidateD3D12DeviceCreateRequiredCapabilities(captured);
    ASSERT_TRUE(missingRootSignature.IsErr());
    EXPECT_EQ(missingRootSignature.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(missingRootSignature.GetError().Message().find("D3D12Device::Create"),
              std::string_view::npos);
    EXPECT_NE(missingRootSignature.GetError().Message().find("root signature version 1.0"),
              std::string_view::npos);
    EXPECT_NE(missingRootSignature.GetError().Message().find("required version 1.1"),
              std::string_view::npos);

    captured.rootSignatureVersionMinor = 1;
    auto supported = ValidateD3D12DeviceCreateRequiredCapabilities(captured);
    EXPECT_TRUE(supported.IsOk()) << supported.GetError().Message();
}

TEST(D3D12ResourceRegistry, PlacedResourceBackingReferenceReleaseRejectsZeroLiveCount) {
    duct::rhi::d3d12::D3D12BackingBlockRecord backing{};
    backing.livePlacedResourceCount = 2;

    auto first = ReleaseD3D12PlacedResourceBackingReference(backing, "ReleaseBuffer backing");
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    EXPECT_EQ(backing.livePlacedResourceCount, 1u);

    auto second = ReleaseD3D12PlacedResourceBackingReference(backing, "ReleaseTexture backing");
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_EQ(backing.livePlacedResourceCount, 0u);

    auto underflow =
        ReleaseD3D12PlacedResourceBackingReference(backing, "ReleaseTexture backing");
    ASSERT_TRUE(underflow.IsErr());
    EXPECT_EQ(underflow.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(backing.livePlacedResourceCount, 0u);
    EXPECT_NE(underflow.GetError().Message().find("ReleaseTexture backing"), std::string_view::npos);
    EXPECT_NE(underflow.GetError().Message().find("livePlacedResourceCount is already zero"),
              std::string_view::npos);
}

static_assert(!std::is_same_v<D3D12PipelineLayoutRecord, D3D12GraphicsPipelineRecord>);
static_assert(!std::is_same_v<D3D12ShaderModuleRecord, D3D12GraphicsPipelineRecord>);

} // namespace
