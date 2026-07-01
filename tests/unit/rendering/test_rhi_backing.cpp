#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

namespace {

using duct::rhi::BufferDesc;
using duct::rhi::BufferUsage;
using duct::rhi::Format;
using duct::rhi::GpuMappingCoherency;
using duct::rhi::GpuMemoryDomain;
using duct::rhi::MemoryUsage;
using duct::rhi::ResourceState;
using duct::rhi::RhiBackingBlockDesc;
using duct::rhi::RhiPlacedBufferDesc;
using duct::rhi::RhiPlacedResourceInitialization;
using duct::rhi::RhiPlacedResourceKind;
using duct::rhi::RhiPlacedResourceRequirements;
using duct::rhi::RhiPlacedTextureDesc;
using duct::rhi::TextureDesc;
using duct::rhi::TextureDimension;
using duct::rhi::TextureUsage;
using duct::tests::rendering::MockDevice;

TEST(RhiBacking, BackingBlockDescRejectsInvalidSizeAlignmentAndKind) {
    RhiBackingBlockDesc desc{
        .size = 4096,
        .alignment = 256,
        .requiredResourceSize = 4096,
        .requiredResourceAlignment = 256,
        .memoryTypeBits = 0x1,
        .domain = GpuMemoryDomain::DeviceLocal,
        .allowedResourceKinds = RhiPlacedResourceKind::Buffer,
        .mappingCoherency = GpuMappingCoherency::NonMappable,
        .debugName = "unit backing block",
    };
    EXPECT_TRUE(Validate(desc).IsOk());

    desc.size = 0;
    EXPECT_TRUE(Validate(desc).IsErr());
    desc.size = 4096;
    desc.alignment = 3;
    EXPECT_TRUE(Validate(desc).IsErr());
    desc.alignment = 256;
    desc.allowedResourceKinds = RhiPlacedResourceKind::None;
    EXPECT_TRUE(Validate(desc).IsErr());
    desc.allowedResourceKinds = static_cast<RhiPlacedResourceKind>(0x8);
    EXPECT_TRUE(Validate(desc).IsErr());
    desc.allowedResourceKinds = RhiPlacedResourceKind::Buffer | RhiPlacedResourceKind::Texture;
    EXPECT_TRUE(Validate(desc).IsOk());
}

TEST(RhiBacking, PlacedBufferRequiresValidBackingAndAliasingInitialization) {
    const RhiBackingBlockDesc block{
        .size = 4096,
        .alignment = 256,
        .requiredResourceSize = 4096,
        .requiredResourceAlignment = 256,
        .memoryTypeBits = 0x1,
        .domain = GpuMemoryDomain::DeviceLocal,
        .allowedResourceKinds = RhiPlacedResourceKind::Buffer,
        .mappingCoherency = GpuMappingCoherency::NonMappable,
        .debugName = "unit backing block",
    };
    const BufferDesc buffer{
        .size = 1024,
        .usage = BufferUsage::Vertex | BufferUsage::TransferDst,
        .memoryUsage = MemoryUsage::GpuOnly,
        .debugName = "placed vertex buffer",
    };

    RhiPlacedBufferDesc desc{
        .backingBlock = duct::rhi::RhiBackingBlockHandle{1, 1},
        .offset = 256,
        .requiredAllocationSize = 1024,
        .requiredAllocationAlignment = 256,
        .memoryTypeBits = 0x1,
        .buffer = buffer,
        .initialState = ResourceState::CopyDst,
        .initialization = RhiPlacedResourceInitialization::FullOverwrite,
        .physicalAliasingEnabled = true,
    };
    EXPECT_TRUE(Validate(desc, block).IsOk());

    desc.initialization = RhiPlacedResourceInitialization::Uninitialized;
    EXPECT_TRUE(Validate(desc, block).IsErr());
}

TEST(RhiBacking, RequirementsBuildBackingBlockDescWithoutCallerGuessing) {
    const RhiPlacedResourceRequirements requirements{
        .resourceKind = RhiPlacedResourceKind::Buffer,
        .requiredAllocationSize = 2048,
        .requiredAllocationAlignment = 256,
        .memoryCompatibilityMask = 0x3,
        .backingBlockAlignment = 512,
        .domain = GpuMemoryDomain::TransientFrame,
        .mappingCoherency = GpuMappingCoherency::NonMappable,
    };

    auto backing = MakeRhiBackingBlockDescForPlacedResource(requirements, 4096, "query backing");
    ASSERT_TRUE(backing.IsOk()) << backing.GetMessage();
    const RhiBackingBlockDesc desc = backing.Unwrap();
    EXPECT_EQ(desc.size, 4096u);
    EXPECT_EQ(desc.alignment, 512u);
    EXPECT_EQ(desc.requiredResourceSize, 2048u);
    EXPECT_EQ(desc.requiredResourceAlignment, 256u);
    EXPECT_EQ(desc.memoryTypeBits, 0x3u);
    EXPECT_EQ(desc.domain, GpuMemoryDomain::TransientFrame);
    EXPECT_EQ(desc.allowedResourceKinds, RhiPlacedResourceKind::Buffer);

    auto undersized = MakeRhiBackingBlockDescForPlacedResource(requirements, 1024, "too small");
    EXPECT_TRUE(undersized.IsErr());

    RhiPlacedResourceRequirements invalidKind = requirements;
    invalidKind.resourceKind = RhiPlacedResourceKind::Buffer | RhiPlacedResourceKind::Texture;
    EXPECT_TRUE(
        MakeRhiBackingBlockDescForPlacedResource(invalidKind, 4096, "invalid kind").IsErr());
}

TEST(RhiBacking, MockDeviceQueriesPlacedRequirementsFromDeviceLimits) {
    MockDevice device;
    duct::rhi::RHIDeviceLimits limits{};
    limits.placedBufferAlignment = 256;
    limits.placedTextureAlignment = 512;
    limits.backingBlockAlignment = 1024;
    device.SetDeviceLimits(limits);

    const BufferDesc buffer{
        .size = 512,
        .usage = BufferUsage::Vertex | BufferUsage::TransferDst,
        .memoryUsage = MemoryUsage::GpuOnly,
        .debugName = "mock placed buffer requirements",
    };
    auto bufferRequirements =
        device.GetPlacedBufferRequirements(buffer, GpuMemoryDomain::TransientFrame);
    ASSERT_TRUE(bufferRequirements.IsOk()) << bufferRequirements.GetMessage();
    const auto bufferReq = bufferRequirements.Unwrap();
    EXPECT_EQ(bufferReq.resourceKind, RhiPlacedResourceKind::Buffer);
    EXPECT_EQ(bufferReq.requiredAllocationSize, 512u);
    EXPECT_EQ(bufferReq.requiredAllocationAlignment, 256u);
    EXPECT_EQ(bufferReq.memoryCompatibilityMask, 0x1u);
    EXPECT_EQ(bufferReq.backingBlockAlignment, 1024u);
    EXPECT_EQ(bufferReq.domain, GpuMemoryDomain::TransientFrame);

    TextureDesc texture{
        .width = 16,
        .height = 16,
        .depth = 1,
        .mipLevels = 1,
        .arrayLayers = 1,
        .format = Format::R8G8B8A8_UNorm,
        .dimension = TextureDimension::Texture2D,
        .usage = TextureUsage::Sampled | TextureUsage::TransferDst,
        .samples = 1,
    };
    auto textureRequirements =
        device.GetPlacedTextureRequirements(texture, GpuMemoryDomain::DeviceLocal);
    ASSERT_TRUE(textureRequirements.IsOk()) << textureRequirements.GetMessage();
    const auto textureReq = textureRequirements.Unwrap();
    EXPECT_EQ(textureReq.resourceKind, RhiPlacedResourceKind::Texture);
    EXPECT_EQ(textureReq.requiredAllocationSize, 1024u);
    EXPECT_EQ(textureReq.requiredAllocationAlignment, 512u);
    EXPECT_EQ(textureReq.memoryCompatibilityMask, 0x1u);
    EXPECT_EQ(textureReq.backingBlockAlignment, 1024u);

    texture.usage = TextureUsage::None;
    EXPECT_TRUE(device.GetPlacedTextureRequirements(texture, GpuMemoryDomain::DeviceLocal).IsErr());
}

TEST(RhiBacking, MockDeviceAllocatesPlacedBuffersWithoutNativeAllocatorExposure) {
    MockDevice device;
    const BufferDesc buffer{
        .size = 512,
        .usage = BufferUsage::Vertex | BufferUsage::TransferDst,
        .memoryUsage = MemoryUsage::GpuOnly,
        .debugName = "mock placed buffer",
    };
    auto requirements = device.GetPlacedBufferRequirements(
        buffer, duct::rhi::GpuMemoryDomainForMemoryUsage(buffer.memoryUsage));
    ASSERT_TRUE(requirements.IsOk()) << requirements.GetMessage();
    const RhiPlacedResourceRequirements requirementDesc = requirements.Unwrap();

    auto backingDesc =
        MakeRhiBackingBlockDescForPlacedResource(requirementDesc, 4096, "mock backing block");
    ASSERT_TRUE(backingDesc.IsOk()) << backingDesc.GetMessage();
    const RhiBackingBlockDesc block = backingDesc.Unwrap();

    auto blockResult = device.AllocateBackingBlock(block);
    ASSERT_TRUE(blockResult.IsOk()) << blockResult.GetMessage();
    const auto blockHandle = blockResult.Unwrap();
    EXPECT_TRUE(blockHandle.IsValid());

    const RhiPlacedBufferDesc placed{
        .backingBlock = blockHandle,
        .offset = 0,
        .requiredAllocationSize = requirementDesc.requiredAllocationSize,
        .requiredAllocationAlignment = requirementDesc.requiredAllocationAlignment,
        .memoryTypeBits = requirementDesc.memoryCompatibilityMask,
        .buffer = buffer,
        .initialState = ResourceState::CopyDst,
        .initialization = RhiPlacedResourceInitialization::FullOverwrite,
        .physicalAliasingEnabled = false,
    };

    auto bufferResult = device.CreatePlacedBuffer(placed);
    ASSERT_TRUE(bufferResult.IsOk()) << bufferResult.GetMessage();
    EXPECT_TRUE(bufferResult.Unwrap().IsValid());

    device.ReleaseBackingBlock(blockHandle);
}

TEST(RhiBacking, PlacedTextureRejectsUndersizedAndIncompatibleBackingBeforeBind) {
    const RhiBackingBlockDesc block{
        .size = 1024,
        .alignment = 256,
        .requiredResourceSize = 1024,
        .requiredResourceAlignment = 256,
        .memoryTypeBits = 0x1,
        .domain = GpuMemoryDomain::DeviceLocal,
        .allowedResourceKinds = RhiPlacedResourceKind::Texture,
        .mappingCoherency = GpuMappingCoherency::NonMappable,
        .debugName = "texture backing block",
    };

    const TextureDesc texture{
        .width = 16,
        .height = 16,
        .depth = 1,
        .mipLevels = 1,
        .arrayLayers = 1,
        .format = Format::R8G8B8A8_UNorm,
        .dimension = TextureDimension::Texture2D,
        .usage = TextureUsage::Sampled | TextureUsage::TransferDst,
        .samples = 1,
        .debugName = "placed texture",
    };

    RhiPlacedTextureDesc placed{
        .backingBlock = duct::rhi::RhiBackingBlockHandle{1, 1},
        .offset = 0,
        .requiredAllocationSize = 2048,
        .requiredAllocationAlignment = 256,
        .memoryTypeBits = 0x1,
        .texture = texture,
        .initialState = ResourceState::CopyDst,
        .initialization = RhiPlacedResourceInitialization::FullOverwrite,
    };
    EXPECT_TRUE(Validate(placed, block).IsErr());

    placed.requiredAllocationSize = 1024;
    placed.memoryTypeBits = 0x2;
    EXPECT_TRUE(Validate(placed, block).IsErr());
}

} // namespace
