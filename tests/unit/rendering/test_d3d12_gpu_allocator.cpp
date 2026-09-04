#include "engine/rendering/d3d12/d3d12_device.h"
#include "engine/rendering/d3d12/d3d12_gpu_allocator.h"

#include <gtest/gtest.h>

#include <span>
#include <string>

using duct::rhi::BindGroupLayoutDesc;
using duct::rhi::BindGroupLayoutEntry;
using duct::rhi::BindingType;
using duct::rhi::BufferDesc;
using duct::rhi::BufferUsage;
using duct::rhi::Format;
using duct::rhi::GpuMappingCoherency;
using duct::rhi::GpuMemoryBudgetClass;
using duct::rhi::GpuMemoryDomain;
using duct::rhi::GpuMemoryPressureLevel;
using duct::rhi::MemoryUsage;
using duct::rhi::RhiBackingBlockDesc;
using duct::rhi::RhiPlacedResourceKind;
using duct::rhi::ShaderStageMask;
using duct::rhi::TextureDesc;
using duct::rhi::TextureDimension;
using duct::rhi::TextureUsage;
using duct::rhi::d3d12::BuildD3D12GpuAllocationPolicy;
using duct::rhi::d3d12::D3D12Device;
using duct::rhi::d3d12::D3D12GpuAllocation;
using duct::rhi::d3d12::D3D12GpuAllocationCreateInfo;
using duct::rhi::d3d12::D3D12GpuAllocationDomain;
using duct::rhi::d3d12::D3D12GpuAllocationResourceKind;
using duct::rhi::d3d12::D3D12GpuAllocator;
using duct::rhi::d3d12::D3D12PlacedResourceCompatibilityMask;
using duct::rhi::d3d12::DomainForGpuMemoryDomain;
using duct::rhi::d3d12::DomainForMemoryUsage;
using duct::rhi::d3d12::MakeD3D12BackingAllocationCreateInfo;
using duct::rhi::d3d12::MakeD3D12BufferResourceDesc;
using duct::rhi::d3d12::MakeD3D12OptimizedClearValue;
using duct::rhi::d3d12::MakeD3D12TextureResourceDesc;
using duct::rhi::d3d12::RequiresD3D12GpuVirtualAddress;

TEST(D3D12GpuAllocator, MapsRf10DomainsToD3D12Policies) {
    EXPECT_EQ(DomainForMemoryUsage(MemoryUsage::GpuOnly), D3D12GpuAllocationDomain::DeviceLocal);
    EXPECT_EQ(DomainForMemoryUsage(MemoryUsage::CpuToGpu), D3D12GpuAllocationDomain::Upload);
    EXPECT_EQ(DomainForMemoryUsage(MemoryUsage::GpuToCpu), D3D12GpuAllocationDomain::Readback);
    EXPECT_EQ(DomainForGpuMemoryDomain(GpuMemoryDomain::DeviceLocalHostVisible),
              D3D12GpuAllocationDomain::DeviceLocalHostVisible);
    EXPECT_EQ(DomainForGpuMemoryDomain(GpuMemoryDomain::TransientFrame),
              D3D12GpuAllocationDomain::TransientFrame);
    EXPECT_EQ(DomainForGpuMemoryDomain(GpuMemoryDomain::AccelerationStructureScratch),
              D3D12GpuAllocationDomain::DeviceLocal);

    const auto uploadPolicy = BuildD3D12GpuAllocationPolicy(D3D12GpuAllocationDomain::Upload);
    EXPECT_EQ(uploadPolicy.heapType, D3D12_HEAP_TYPE_UPLOAD);
    EXPECT_TRUE(uploadPolicy.cpuVisible);

    const auto readbackPolicy = BuildD3D12GpuAllocationPolicy(D3D12GpuAllocationDomain::Readback);
    EXPECT_EQ(readbackPolicy.heapType, D3D12_HEAP_TYPE_READBACK);
    EXPECT_TRUE(readbackPolicy.cpuVisible);

    const auto deviceLocalPolicy =
        BuildD3D12GpuAllocationPolicy(D3D12GpuAllocationDomain::DeviceLocal);
    EXPECT_EQ(deviceLocalPolicy.heapType, D3D12_HEAP_TYPE_DEFAULT);
    EXPECT_FALSE(deviceLocalPolicy.cpuVisible);
}

TEST(D3D12GpuAllocator, BackingBlockMetadataPreservesRf10AllocationContract) {
    const RhiBackingBlockDesc desc{
        .size = 4096,
        .alignment = 256,
        .requiredResourceSize = 4096,
        .requiredResourceAlignment = 256,
        .memoryTypeBits = 0x1,
        .domain = GpuMemoryDomain::DeviceLocalHostVisible,
        .allowedResourceKinds = RhiPlacedResourceKind::Buffer | RhiPlacedResourceKind::Texture,
        .mappingCoherency = GpuMappingCoherency::PersistentMapped,
        .budgetClass = GpuMemoryBudgetClass::Streaming,
        .debugName = "rf10 d3d12 backing",
    };

    auto infoResult = MakeD3D12BackingAllocationCreateInfo(desc);
    ASSERT_TRUE(infoResult.IsOk()) << std::string(infoResult.GetError().Message());

    const auto info = infoResult.Unwrap();
    EXPECT_EQ(info.size, 4096u);
    EXPECT_EQ(info.alignment, 256u);
    EXPECT_EQ(info.domain, D3D12GpuAllocationDomain::DeviceLocalHostVisible);
    EXPECT_EQ(info.resourceKind, D3D12GpuAllocationResourceKind::BackendPrivate);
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

    EXPECT_TRUE(RequiresD3D12GpuVirtualAddress(deviceAddressable));
    EXPECT_FALSE(RequiresD3D12GpuVirtualAddress(ordinary));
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

    auto bufferDesc = MakeD3D12BufferResourceDesc(buffer);
    ASSERT_TRUE(bufferDesc.IsOk()) << bufferDesc.GetError().Message();
    auto sampledDesc = MakeD3D12TextureResourceDesc(sampledTexture);
    ASSERT_TRUE(sampledDesc.IsOk()) << sampledDesc.GetError().Message();
    auto renderTargetDesc = MakeD3D12TextureResourceDesc(renderTargetTexture);
    ASSERT_TRUE(renderTargetDesc.IsOk()) << renderTargetDesc.GetError().Message();

    auto deviceLocalBuffer = D3D12PlacedResourceCompatibilityMask(
        RhiPlacedResourceKind::Buffer, GpuMemoryDomain::DeviceLocal, bufferDesc.Unwrap());
    ASSERT_TRUE(deviceLocalBuffer.IsOk()) << deviceLocalBuffer.GetError().Message();
    auto uploadBuffer = D3D12PlacedResourceCompatibilityMask(
        RhiPlacedResourceKind::Buffer, GpuMemoryDomain::Upload, bufferDesc.Unwrap());
    ASSERT_TRUE(uploadBuffer.IsOk()) << uploadBuffer.GetError().Message();
    auto sampledTextureMask = D3D12PlacedResourceCompatibilityMask(
        RhiPlacedResourceKind::Texture, GpuMemoryDomain::DeviceLocal, sampledDesc.Unwrap());
    ASSERT_TRUE(sampledTextureMask.IsOk()) << sampledTextureMask.GetError().Message();
    auto renderTargetTextureMask = D3D12PlacedResourceCompatibilityMask(
        RhiPlacedResourceKind::Texture, GpuMemoryDomain::DeviceLocal, renderTargetDesc.Unwrap());
    ASSERT_TRUE(renderTargetTextureMask.IsOk()) << renderTargetTextureMask.GetError().Message();

    EXPECT_NE(deviceLocalBuffer.Unwrap(), uploadBuffer.Unwrap());
    EXPECT_NE(deviceLocalBuffer.Unwrap(), sampledTextureMask.Unwrap());
    EXPECT_NE(sampledTextureMask.Unwrap(), renderTargetTextureMask.Unwrap());

    auto invalidKind = D3D12PlacedResourceCompatibilityMask(
        RhiPlacedResourceKind::Buffer | RhiPlacedResourceKind::Texture,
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
    auto colorResult = MakeD3D12OptimizedClearValue(colorTexture);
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
    auto depthResult = MakeD3D12OptimizedClearValue(depthTexture);
    ASSERT_TRUE(depthResult.IsOk()) << depthResult.GetError().Message();
    ASSERT_TRUE(depthResult.Unwrap().has_value());
    EXPECT_EQ(depthResult.Unwrap()->Format, DXGI_FORMAT_D32_FLOAT);
    EXPECT_FLOAT_EQ(depthResult.Unwrap()->DepthStencil.Depth, 0.75F);
    EXPECT_EQ(depthResult.Unwrap()->DepthStencil.Stencil, 0U);

    colorTexture.optimizedClearValue.reset();
    auto absentResult = MakeD3D12OptimizedClearValue(colorTexture);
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

    auto resourceDesc = MakeD3D12TextureResourceDesc(depthTexture);

    ASSERT_TRUE(resourceDesc.IsOk()) << resourceDesc.GetError().Message();
    EXPECT_EQ(resourceDesc.Unwrap().Format, DXGI_FORMAT_R32_TYPELESS);

    depthTexture.format = Format::D16_UNorm;
    resourceDesc = MakeD3D12TextureResourceDesc(depthTexture);

    ASSERT_TRUE(resourceDesc.IsOk()) << resourceDesc.GetError().Message();
    EXPECT_EQ(resourceDesc.Unwrap().Format, DXGI_FORMAT_R16_TYPELESS);
}

TEST(D3D12GpuAllocator, UninitializedAllocatorReportsD3D12MABoundary) {
    D3D12GpuAllocator allocator;
    const RhiBackingBlockDesc desc{
        .size = 4096,
        .alignment = 256,
        .requiredResourceSize = 4096,
        .requiredResourceAlignment = 256,
        .memoryTypeBits = 0x1,
        .domain = GpuMemoryDomain::DeviceLocal,
        .allowedResourceKinds = RhiPlacedResourceKind::Buffer,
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
    D3D12GpuAllocator allocator;
    const D3D12GpuAllocationCreateInfo createInfo{};
    const D3D12_RESOURCE_DESC resourceDesc{};

    auto committed = allocator.CreateCommittedResource(createInfo, resourceDesc,
                                                       D3D12_RESOURCE_STATE_COMMON, nullptr);
    ASSERT_TRUE(committed.IsErr());
    EXPECT_EQ(committed.GetError().Code(), duct::ErrorCode::NotInitialized);
    EXPECT_EQ(committed.GetError().Subsystem(), duct::ErrorSubsystem::Rendering);

    D3D12GpuAllocation backingAllocation;
    auto placed = allocator.CreatePlacedResource(backingAllocation, 0, resourceDesc,
                                                 D3D12_RESOURCE_STATE_COMMON, nullptr);
    ASSERT_TRUE(placed.IsErr());
    EXPECT_EQ(placed.GetError().Code(), duct::ErrorCode::NotInitialized);
    EXPECT_EQ(placed.GetError().Subsystem(), duct::ErrorSubsystem::Rendering);
}

TEST(D3D12GpuAllocator, ResidencyRiskPlacementEmitsPressureDiagnostic) {
    duct::rhi::d3d12::D3D12GpuAllocatorStats stats;

    stats.RecordResidencyRiskPlacement(D3D12GpuAllocationDomain::DeviceLocal,
                                       D3D12GpuAllocationResourceKind::Texture,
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
    D3D12Device device;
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
    D3D12Device device;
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

TEST(D3D12Device, DefaultConstructedDeviceRejectsCreateBindGroupLayout) {
    D3D12Device device;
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
