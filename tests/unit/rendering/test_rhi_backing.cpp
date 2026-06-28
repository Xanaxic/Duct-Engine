#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

namespace {

using duct::rhi::BufferDesc;
using duct::rhi::BufferUsage;
using duct::rhi::GpuMappingCoherency;
using duct::rhi::GpuMemoryDomain;
using duct::rhi::MemoryUsage;
using duct::rhi::ResourceState;
using duct::rhi::RhiBackingBlockDesc;
using duct::rhi::RhiPlacedBufferDesc;
using duct::rhi::RhiPlacedTextureDesc;
using duct::rhi::RhiPlacedResourceInitialization;
using duct::rhi::RhiPlacedResourceKind;
using duct::rhi::TextureDesc;
using duct::rhi::TextureUsage;
using duct::rhi::TextureDimension;
using duct::rhi::Format;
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

TEST(RhiBacking, MockDeviceAllocatesPlacedBuffersWithoutNativeAllocatorExposure) {
    MockDevice device;
    const RhiBackingBlockDesc block{
        .size = 4096,
        .alignment = 256,
        .requiredResourceSize = 4096,
        .requiredResourceAlignment = 256,
        .memoryTypeBits = 0x1,
        .domain = GpuMemoryDomain::DeviceLocal,
        .allowedResourceKinds = RhiPlacedResourceKind::Buffer,
        .mappingCoherency = GpuMappingCoherency::NonMappable,
        .debugName = "mock backing block",
    };

    auto blockResult = device.AllocateBackingBlock(block);
    ASSERT_TRUE(blockResult.IsOk()) << blockResult.GetMessage();
    const auto blockHandle = blockResult.Unwrap();
    EXPECT_TRUE(blockHandle.IsValid());

    const RhiPlacedBufferDesc placed{
        .backingBlock = blockHandle,
        .offset = 0,
        .requiredAllocationSize = 512,
        .requiredAllocationAlignment = 256,
        .memoryTypeBits = 0x1,
        .buffer =
            BufferDesc{
                .size = 512,
                .usage = BufferUsage::Vertex | BufferUsage::TransferDst,
                .memoryUsage = MemoryUsage::GpuOnly,
                .debugName = "mock placed buffer",
            },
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
