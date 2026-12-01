#include "engine/rendering/d3d12/d3d12_device.h"
#include "engine/rendering/d3d12/d3d12_gpu_allocator.h"

#include <gtest/gtest.h>

#include <array>
#include <span>
#include <string>

using duct::rhi::BackingBlockDesc;
using duct::rhi::BindGroupLayoutDesc;
using duct::rhi::BindGroupLayoutEntry;
using duct::rhi::BindingType;
using duct::rhi::BufferDesc;
using duct::rhi::BufferUsage;
using duct::rhi::DomainForGpuMemoryDomain;
using duct::rhi::DomainForMemoryUsage;
using duct::rhi::Format;
using duct::rhi::GpuAllocationDomain;
using duct::rhi::GpuAllocationResourceKind;
using duct::rhi::GpuMappingCoherency;
using duct::rhi::GpuMemoryBudgetClass;
using duct::rhi::GpuMemoryDomain;
using duct::rhi::GpuMemoryPressureLevel;
using duct::rhi::MemoryUsage;
using duct::rhi::PlacedResourceKind;
using duct::rhi::ShaderStageMask;
using duct::rhi::TextureDesc;
using duct::rhi::TextureDimension;
using duct::rhi::TextureUsage;
using duct::rhi::d3d12::BuildGpuAllocationPolicy;
using duct::rhi::d3d12::BuildMemoryBudgetSnapshot;
using duct::rhi::d3d12::Device;
using duct::rhi::d3d12::GpuAllocation;
using duct::rhi::d3d12::GpuAllocationCreateInfo;
using duct::rhi::d3d12::GpuAllocator;
using duct::rhi::d3d12::GpuBudgetSnapshot;
using duct::rhi::d3d12::MakeBackingAllocationCreateInfo;
using duct::rhi::d3d12::MakeBufferResourceDesc;
using duct::rhi::d3d12::MakeOptimizedClearValue;
using duct::rhi::d3d12::MakeTextureResourceDesc;
using duct::rhi::d3d12::PlacedResourceCompatibilityMask;
using duct::rhi::d3d12::RequiresGpuVirtualAddress;

TEST(D3D12GpuAllocator, MapsRf10DomainsToD3D12Policies) {
    EXPECT_EQ(DomainForMemoryUsage(MemoryUsage::GpuOnly), GpuAllocationDomain::DeviceLocal);
    EXPECT_EQ(DomainForMemoryUsage(MemoryUsage::CpuToGpu), GpuAllocationDomain::Upload);
    EXPECT_EQ(DomainForMemoryUsage(MemoryUsage::GpuToCpu), GpuAllocationDomain::Readback);
    EXPECT_EQ(DomainForGpuMemoryDomain(GpuMemoryDomain::DeviceLocalHostVisible),
              GpuAllocationDomain::DeviceLocalHostVisible);
    EXPECT_EQ(DomainForGpuMemoryDomain(GpuMemoryDomain::TransientFrame),
              GpuAllocationDomain::TransientFrame);
    EXPECT_EQ(DomainForGpuMemoryDomain(GpuMemoryDomain::AccelerationStructureScratch),
              GpuAllocationDomain::DeviceLocal);

    const auto uploadPolicy = BuildGpuAllocationPolicy(GpuAllocationDomain::Upload);
    EXPECT_EQ(uploadPolicy.heapType, D3D12_HEAP_TYPE_UPLOAD);
    EXPECT_TRUE(uploadPolicy.cpuVisible);

    const auto readbackPolicy = BuildGpuAllocationPolicy(GpuAllocationDomain::Readback);
    EXPECT_EQ(readbackPolicy.heapType, D3D12_HEAP_TYPE_READBACK);
    EXPECT_TRUE(readbackPolicy.cpuVisible);

    const auto deviceLocalPolicy = BuildGpuAllocationPolicy(GpuAllocationDomain::DeviceLocal);
    EXPECT_EQ(deviceLocalPolicy.heapType, D3D12_HEAP_TYPE_DEFAULT);
    EXPECT_FALSE(deviceLocalPolicy.cpuVisible);
}

TEST(D3D12GpuAllocator, BackingBlockMetadataPreservesRf10AllocationContract) {
    const BackingBlockDesc desc{
        .size = 4096,
        .alignment = 256,
        .requiredResourceSize = 4096,
        .requiredResourceAlignment = 256,
        .memoryTypeBits = 0x1,
        .domain = GpuMemoryDomain::DeviceLocalHostVisible,
        .allowedResourceKinds = PlacedResourceKind::Buffer | PlacedResourceKind::Texture,
        .mappingCoherency = GpuMappingCoherency::PersistentMapped,
        .budgetClass = GpuMemoryBudgetClass::Streaming,
        .debugName = "rf10 d3d12 backing",
    };

    auto infoResult = MakeBackingAllocationCreateInfo(desc);
    ASSERT_TRUE(infoResult.IsOk()) << std::string(infoResult.GetError().Message());

    const auto info = infoResult.Unwrap();
    EXPECT_EQ(info.size, 4096u);
    EXPECT_EQ(info.alignment, 256u);
    EXPECT_EQ(info.domain, GpuAllocationDomain::DeviceLocalHostVisible);
    EXPECT_EQ(info.resourceKind, GpuAllocationResourceKind::BackendPrivate);
    EXPECT_EQ(info.budgetClass, GpuMemoryBudgetClass::Streaming);
    EXPECT_STREQ(info.debugName, "rf10 d3d12 backing");
}

TEST(D3D12GpuAllocator, DeviceAddressableBuffersRequireGpuVirtualAddressCapability) {
    const BufferDesc deviceAddressable{
        .size = 1024,
        .usage = BufferUsage::Storage | BufferUsage::DeviceAddressable,
        .memoryUsage = MemoryUsage::GpuOnly,
        .debugName = "gpuva buffer",
    };
    const BufferDesc ordinary{
        .size = 1024,
        .usage = BufferUsage::Vertex,
        .memoryUsage = MemoryUsage::GpuOnly,
        .debugName = "ordinary buffer",
    };

    EXPECT_TRUE(RequiresGpuVirtualAddress(deviceAddressable));
    EXPECT_FALSE(RequiresGpuVirtualAddress(ordinary));
}

TEST(D3D12GpuAllocator, PlacedCompatibilityMaskSeparatesDomainAndResourceFamily) {
    const BufferDesc buffer{
        .size = 1024,
        .usage = BufferUsage::Vertex,
        .memoryUsage = MemoryUsage::GpuOnly,
        .debugName = "compat buffer",
    };
    const TextureDesc sampledTexture{
        .width = 16,
        .height = 16,
        .depth = 1,
        .mipLevels = 1,
        .arrayLayers = 1,
        .format = Format::R8G8B8A8_UNorm,
        .dimension = TextureDimension::Texture2D,
        .usage = TextureUsage::Sampled,
        .samples = 1,
        .debugName = "compat sampled texture",
    };
    const TextureDesc renderTargetTexture{
        .width = 16,
        .height = 16,
        .depth = 1,
        .mipLevels = 1,
        .arrayLayers = 1,
        .format = Format::R8G8B8A8_UNorm,
        .dimension = TextureDimension::Texture2D,
        .usage = TextureUsage::ColorAttachment,
        .samples = 1,
        .debugName = "compat rt texture",
    };

    auto bufferDesc = MakeBufferResourceDesc(buffer);
    ASSERT_TRUE(bufferDesc.IsOk()) << bufferDesc.GetError().Message();
    auto sampledDesc = MakeTextureResourceDesc(sampledTexture);
    ASSERT_TRUE(sampledDesc.IsOk()) << sampledDesc.GetError().Message();
    auto renderTargetDesc = MakeTextureResourceDesc(renderTargetTexture);
    ASSERT_TRUE(renderTargetDesc.IsOk()) << renderTargetDesc.GetError().Message();

    auto deviceLocalBuffer = PlacedResourceCompatibilityMask(
        PlacedResourceKind::Buffer, GpuMemoryDomain::DeviceLocal, bufferDesc.Unwrap());
    ASSERT_TRUE(deviceLocalBuffer.IsOk()) << deviceLocalBuffer.GetError().Message();
    auto uploadBuffer = PlacedResourceCompatibilityMask(
        PlacedResourceKind::Buffer, GpuMemoryDomain::Upload, bufferDesc.Unwrap());
    ASSERT_TRUE(uploadBuffer.IsOk()) << uploadBuffer.GetError().Message();
    auto sampledTextureMask = PlacedResourceCompatibilityMask(
        PlacedResourceKind::Texture, GpuMemoryDomain::DeviceLocal, sampledDesc.Unwrap());
    ASSERT_TRUE(sampledTextureMask.IsOk()) << sampledTextureMask.GetError().Message();
    auto renderTargetTextureMask = PlacedResourceCompatibilityMask(
        PlacedResourceKind::Texture, GpuMemoryDomain::DeviceLocal, renderTargetDesc.Unwrap());
    ASSERT_TRUE(renderTargetTextureMask.IsOk()) << renderTargetTextureMask.GetError().Message();

    EXPECT_NE(deviceLocalBuffer.Unwrap(), uploadBuffer.Unwrap());
    EXPECT_NE(deviceLocalBuffer.Unwrap(), sampledTextureMask.Unwrap());
    EXPECT_NE(sampledTextureMask.Unwrap(), renderTargetTextureMask.Unwrap());

    auto invalidKind =
        PlacedResourceCompatibilityMask(PlacedResourceKind::Buffer | PlacedResourceKind::Texture,
                                        GpuMemoryDomain::DeviceLocal, bufferDesc.Unwrap());
    EXPECT_TRUE(invalidKind.IsErr());
}

TEST(D3D12GpuAllocator, ConvertsBackendNeutralOptimizedClearValues) {
    TextureDesc colorTexture{
        .width = 16,
        .height = 16,
        .format = Format::R16G16B16A16_SFloat,
        .usage = TextureUsage::ColorAttachment,
        .optimizedClearValue =
            duct::rhi::TextureOptimizedClearValue{
                .color = {0.2F, 0.4F, 0.6F, 1.0F},
            },
    };
    auto colorResult = MakeOptimizedClearValue(colorTexture);
    ASSERT_TRUE(colorResult.IsOk()) << colorResult.GetError().Message();
    ASSERT_TRUE(colorResult.Unwrap().has_value());
    EXPECT_EQ(colorResult.Unwrap()->Format, DXGI_FORMAT_R16G16B16A16_FLOAT);
    EXPECT_FLOAT_EQ(colorResult.Unwrap()->Color[0], 0.2F);
    EXPECT_FLOAT_EQ(colorResult.Unwrap()->Color[3], 1.0F);

    TextureDesc depthTexture{
        .width = 16,
        .height = 16,
        .format = Format::D32_SFloat,
        .usage = TextureUsage::DepthStencilAttachment,
        .optimizedClearValue = duct::rhi::TextureOptimizedClearValue{.depth = 0.75F},
    };
    auto depthResult = MakeOptimizedClearValue(depthTexture);
    ASSERT_TRUE(depthResult.IsOk()) << depthResult.GetError().Message();
    ASSERT_TRUE(depthResult.Unwrap().has_value());
    EXPECT_EQ(depthResult.Unwrap()->Format, DXGI_FORMAT_D32_FLOAT);
    EXPECT_FLOAT_EQ(depthResult.Unwrap()->DepthStencil.Depth, 0.75F);
    EXPECT_EQ(depthResult.Unwrap()->DepthStencil.Stencil, 0U);

    colorTexture.optimizedClearValue.reset();
    auto absentResult = MakeOptimizedClearValue(colorTexture);
    ASSERT_TRUE(absentResult.IsOk()) << absentResult.GetError().Message();
    EXPECT_FALSE(absentResult.Unwrap().has_value());
}

TEST(D3D12GpuAllocator, SampledDepthTextureUsesTypelessResourceFormat) {
    TextureDesc depthTexture{
        .width = 16,
        .height = 16,
        .format = Format::D32_SFloat,
        .usage = TextureUsage::DepthStencilAttachment | TextureUsage::Sampled,
    };

    auto resourceDesc = MakeTextureResourceDesc(depthTexture);

    ASSERT_TRUE(resourceDesc.IsOk()) << resourceDesc.GetError().Message();
    EXPECT_EQ(resourceDesc.Unwrap().Format, DXGI_FORMAT_R32_TYPELESS);

    depthTexture.format = Format::D16_UNorm;
    resourceDesc = MakeTextureResourceDesc(depthTexture);

    ASSERT_TRUE(resourceDesc.IsOk()) << resourceDesc.GetError().Message();
    EXPECT_EQ(resourceDesc.Unwrap().Format, DXGI_FORMAT_R16_TYPELESS);
}

TEST(D3D12GpuAllocator, UninitializedAllocatorReportsD3D12MABoundary) {
    GpuAllocator allocator;
    const BackingBlockDesc desc{
        .size = 4096,
        .alignment = 256,
        .requiredResourceSize = 4096,
        .requiredResourceAlignment = 256,
        .memoryTypeBits = 0x1,
        .domain = GpuMemoryDomain::DeviceLocal,
        .allowedResourceKinds = PlacedResourceKind::Buffer,
        .mappingCoherency = GpuMappingCoherency::NonMappable,
        .budgetClass = GpuMemoryBudgetClass::Default,
        .debugName = "uninitialized backing",
    };

    auto result = allocator.AllocateBackingBlock(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::NotInitialized);
    EXPECT_EQ(result.GetError().Subsystem(), duct::ErrorSubsystem::Rendering);
    EXPECT_NE(std::string(result.GetError().Message()).find("D3D12MA"), std::string::npos);
}

TEST(D3D12GpuAllocator, UninitializedAllocatorRejectsResourceCreationConsistently) {
    GpuAllocator allocator;
    const GpuAllocationCreateInfo createInfo{};
    const D3D12_RESOURCE_DESC resourceDesc{};

    auto committed = allocator.CreateCommittedResource(createInfo, resourceDesc,
                                                       D3D12_RESOURCE_STATE_COMMON, nullptr);
    ASSERT_TRUE(committed.IsErr());
    EXPECT_EQ(committed.GetError().Code(), duct::ErrorCode::NotInitialized);
    EXPECT_EQ(committed.GetError().Subsystem(), duct::ErrorSubsystem::Rendering);

    GpuAllocation backingAllocation;
    auto placed = allocator.CreatePlacedResource(backingAllocation, 0, resourceDesc,
                                                 D3D12_RESOURCE_STATE_COMMON, nullptr);
    ASSERT_TRUE(placed.IsErr());
    EXPECT_EQ(placed.GetError().Code(), duct::ErrorCode::NotInitialized);
    EXPECT_EQ(placed.GetError().Subsystem(), duct::ErrorSubsystem::Rendering);
}

TEST(D3D12GpuAllocator, ResidencyRiskPlacementEmitsPressureDiagnostic) {
    duct::rhi::d3d12::GpuAllocatorStats stats;

    stats.RecordResidencyRiskPlacement(GpuAllocationDomain::DeviceLocal,
                                       GpuAllocationResourceKind::Texture,
                                       "streaming albedo texture", 8192);

    EXPECT_EQ(stats.residencyRiskPlacementCount, 1U);
    const auto diagnostics = stats.CapturePlacementDiagnostics();
    ASSERT_EQ(diagnostics.size(), 1U);
    EXPECT_EQ(diagnostics[0].pressureLevel, GpuMemoryPressureLevel::Warning);
    EXPECT_EQ(diagnostics[0].owner, std::string_view("RHI/D3D12"));
    EXPECT_EQ(diagnostics[0].handleKind, std::string_view("Texture"));
    EXPECT_EQ(diagnostics[0].debugName, std::string_view("streaming albedo texture"));
}

TEST(D3D12Device, DefaultConstructedDeviceRejectsPublicResourceCreation) {
    Device device;
    const BufferDesc desc{
        .size = 256,
        .usage = BufferUsage::Vertex,
        .memoryUsage = MemoryUsage::GpuOnly,
        .debugName = "rf11 public resource gate",
    };

    auto result = device.CreateBuffer(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::NotInitialized);
    EXPECT_EQ(result.GetError().Subsystem(), duct::ErrorSubsystem::Rendering);
    EXPECT_NE(std::string(result.GetError().Message()).find("requires an initialized device"),
              std::string::npos);
}

TEST(D3D12Device, DefaultConstructedDeviceRejectsPlacedRequirementQueries) {
    Device device;
    const BufferDesc buffer{
        .size = 256,
        .usage = BufferUsage::Vertex,
        .memoryUsage = MemoryUsage::GpuOnly,
        .debugName = "uninitialized placed buffer requirements",
    };
    auto bufferResult = device.GetPlacedBufferRequirements(buffer, GpuMemoryDomain::DeviceLocal);
    ASSERT_TRUE(bufferResult.IsErr());
    EXPECT_EQ(bufferResult.GetError().Code(), duct::ErrorCode::NotInitialized);
    EXPECT_EQ(bufferResult.GetError().Subsystem(), duct::ErrorSubsystem::Rendering);
    EXPECT_NE(std::string(bufferResult.GetError().Message()).find("requires an initialized device"),
              std::string::npos);

    const TextureDesc texture{
        .width = 16,
        .height = 16,
        .depth = 1,
        .mipLevels = 1,
        .arrayLayers = 1,
        .format = Format::R8G8B8A8_UNorm,
        .dimension = TextureDimension::Texture2D,
        .usage = TextureUsage::Sampled,
        .samples = 1,
        .debugName = "uninitialized placed texture requirements",
    };
    auto textureResult = device.GetPlacedTextureRequirements(texture, GpuMemoryDomain::DeviceLocal);
    ASSERT_TRUE(textureResult.IsErr());
    EXPECT_EQ(textureResult.GetError().Code(), duct::ErrorCode::NotInitialized);
    EXPECT_EQ(textureResult.GetError().Subsystem(), duct::ErrorSubsystem::Rendering);
    EXPECT_NE(
        std::string(textureResult.GetError().Message()).find("requires an initialized device"),
        std::string::npos);
}

TEST(D3D12GpuAllocator, MapsSampledBudgetToPublicSnapshot) {
    GpuBudgetSnapshot sample;
    sample.supported = true;
    sample.localUsage = 800;
    sample.localBudget = 1000;
    sample.nonLocalUsage = 100;
    sample.nonLocalBudget = 500;

    const auto budget = BuildMemoryBudgetSnapshot(sample);

    ASSERT_EQ(budget.heaps.size(), 2U);
    EXPECT_EQ(budget.heaps[0].domain, GpuMemoryDomain::DeviceLocal);
    EXPECT_TRUE(budget.heaps[0].budgetSupported);
    EXPECT_EQ(budget.heaps[0].usageBytes, 800U);
    EXPECT_EQ(budget.heaps[0].budgetBytes, 1000U);
    EXPECT_EQ(budget.heaps[0].pressureLevel, GpuMemoryPressureLevel::Warning);
    EXPECT_EQ(budget.heaps[1].domain, GpuMemoryDomain::BackendPrivate);
    EXPECT_TRUE(budget.heaps[1].budgetSupported);
    EXPECT_EQ(budget.heaps[1].usageBytes, 100U);
    EXPECT_EQ(budget.heaps[1].budgetBytes, 500U);
    EXPECT_EQ(budget.totalUsageBytes, 900U);
    EXPECT_EQ(budget.totalBudgetBytes, 1500U);
    EXPECT_EQ(budget.pressureLevel, GpuMemoryPressureLevel::Warning);
}

TEST(D3D12GpuAllocator, UnsupportedBudgetSampleCarriesExplicitDiagnostic) {
    GpuBudgetSnapshot sample;
    sample.diagnostic = "D3D12MA allocator is not initialized";

    const auto budget = BuildMemoryBudgetSnapshot(sample);

    EXPECT_TRUE(budget.heaps.empty());
    EXPECT_EQ(budget.totalBudgetBytes, 0U);
    EXPECT_EQ(budget.pressureLevel, GpuMemoryPressureLevel::Normal);
    ASSERT_EQ(budget.diagnostics.size(), 1U);
    EXPECT_EQ(budget.diagnostics[0].kind, duct::rhi::GpuPressureDiagnosticKind::UnsupportedFeature);
    EXPECT_NE(budget.diagnostics[0].message.find("D3D12MA allocator"), std::string::npos);
}

TEST(D3D12GpuAllocator, UnavailableNonLocalSegmentDoesNotMaskAnEmptyLocalSegment) {
    const auto budget = BuildMemoryBudgetSnapshot(
        GpuBudgetSnapshot{.supported = true,
                          .localUsage = 0,
                          .localBudget = 1024,
                          .nonLocalDiagnostic = "QueryVideoMemoryInfo(NON_LOCAL) failed"});
    ASSERT_EQ(budget.heaps.size(), 2u);
    EXPECT_TRUE(budget.heaps[0].budgetSupported);
    EXPECT_EQ(budget.heaps[0].usageBytes, 0u);
    EXPECT_EQ(budget.heaps[0].budgetBytes, 1024u);
    EXPECT_FALSE(budget.heaps[1].budgetSupported);
    EXPECT_EQ(budget.heaps[1].diagnostic, "QueryVideoMemoryInfo(NON_LOCAL) failed");
    EXPECT_EQ(budget.totalBudgetBytes, 1024u);
    EXPECT_EQ(budget.pressureLevel, GpuMemoryPressureLevel::Normal);
}

TEST(D3D12Device, DefaultConstructedDeviceReportsUnsupportedMemoryBudget) {
    Device device;

    const auto budget = device.CaptureMemoryBudget();

    EXPECT_TRUE(budget.heaps.empty());
    EXPECT_EQ(budget.totalBudgetBytes, 0U);
    EXPECT_EQ(budget.pressureLevel, GpuMemoryPressureLevel::Normal);
    ASSERT_EQ(budget.diagnostics.size(), 1U);
    EXPECT_EQ(budget.diagnostics[0].kind, duct::rhi::GpuPressureDiagnosticKind::UnsupportedFeature);
}

TEST(D3D12Device, DefaultConstructedDeviceRejectsCreateBindGroupLayout) {
    Device device;
    const BindGroupLayoutEntry entry{
        .binding = 0,
        .type = BindingType::UniformBuffer,
        .stages = ShaderStageMask::Vertex,
        .count = 1,
    };
    const BindGroupLayoutDesc desc{
        .bindings = std::span<const BindGroupLayoutEntry>(&entry, 1),
        .debugName = "uninitialized d3d12 layout",
    };

    auto result = device.CreateBindGroupLayout(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::NotInitialized);
    EXPECT_EQ(result.GetError().Subsystem(), duct::ErrorSubsystem::Rendering);
    EXPECT_NE(std::string(result.GetError().Message()).find("requires an initialized device"),
              std::string::npos);
}

TEST(D3D12GpuAllocator, PackedHeapCompatibilityMatchesTierAndPreservesMaximumMemberSize) {
    using namespace duct::rhi;
    using namespace duct::rhi::d3d12;
    constexpr std::uint64_t KiB = 1024;
    constexpr auto domain = GpuMemoryDomain::TransientFrame;
    const auto member = [](PlacedResourceKind kind, PlacedHeapClass cls, std::uint32_t key,
                           std::uint64_t size, std::uint64_t alignment) {
        return PlacedResourceRequirements{.resourceKind = kind,
                                          .requiredAllocationSize = size,
                                          .requiredAllocationAlignment = alignment,
                                          .memoryCompatibilityMask = key,
                                          .backingBlockAlignment = alignment,
                                          .domain = domain,
                                          .heapClass = cls};
    };
    const auto bufferKey = PlacedResourceCompatibilityMask(
        PlacedResourceKind::Buffer, domain, {.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER});
    const auto textureKey = PlacedResourceCompatibilityMask(
        PlacedResourceKind::Texture, domain, {.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D});
    const auto rtKey =
        PlacedResourceCompatibilityMask(PlacedResourceKind::Texture, domain,
                                        {.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D,
                                         .Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET});
    ASSERT_TRUE(bufferKey.IsOk());
    ASSERT_TRUE(textureKey.IsOk());
    ASSERT_TRUE(rtKey.IsOk());
    const std::array req{
        member(PlacedResourceKind::Buffer, PlacedHeapClass::Buffer, bufferKey.Unwrap(), 64 * KiB,
               64 * KiB),
        member(PlacedResourceKind::Texture, PlacedHeapClass::NonAttachmentTexture,
               textureKey.Unwrap(), 64 * KiB, 64 * KiB),
        member(PlacedResourceKind::Texture, PlacedHeapClass::AttachmentTexture, rtKey.Unwrap(),
               4096 * KiB, 4096 * KiB),
    };
    for (std::size_t i = 0; i < req.size(); ++i) {
        auto singleton =
            MergeD3D12PlacedRequirements(std::span(&req[i], 1), D3D12_RESOURCE_HEAP_TIER_1);
        ASSERT_TRUE(singleton.IsOk());
        EXPECT_TRUE(singleton.Unwrap().compatible);
        EXPECT_EQ(singleton.Unwrap().heapClass, req[i].heapClass);
        for (std::size_t j = i + 1; j < req.size(); ++j) {
            const std::array pair{req[i], req[j]};
            auto split = MergeD3D12PlacedRequirements(pair, D3D12_RESOURCE_HEAP_TIER_1);
            ASSERT_TRUE(split.IsOk());
            EXPECT_FALSE(split.Unwrap().compatible);
        }
    }
    auto merged = MergeD3D12PlacedRequirements(req, D3D12_RESOURCE_HEAP_TIER_2);
    ASSERT_TRUE(merged.IsOk());
    EXPECT_TRUE(merged.Unwrap().compatible);
    EXPECT_EQ(merged.Unwrap().heapClass, PlacedHeapClass::Mixed);
    EXPECT_EQ(merged.Unwrap().allowedKinds,
              PlacedResourceKind::Buffer | PlacedResourceKind::Texture);
    EXPECT_EQ(merged.Unwrap().requiredAllocationSize, 4096 * KiB);
    EXPECT_EQ(merged.Unwrap().backingBlockAlignment, 4096 * KiB);
}
