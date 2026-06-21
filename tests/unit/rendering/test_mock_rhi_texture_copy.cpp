#include "tests/shared/rendering/mock_rhi_device.h"

#include <cstddef>
#include <gtest/gtest.h>
#include <span>
#include <utility>
#include <vector>

namespace {

using duct::tests::rendering::MockDevice;

TEST(MockCopyBufferToTexture, Rgba16fCopySizeUsesEightBpp) {
    MockDevice device;

    duct::rhi::BufferDesc srcDesc{};
    srcDesc.size = 128;
    srcDesc.usage = duct::rhi::BufferUsage::TransferSrc;
    srcDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    auto srcResult = device.CreateBuffer(srcDesc);
    ASSERT_TRUE(srcResult.IsOk()) << srcResult.GetMessage();
    auto src = std::move(srcResult).Unwrap();
    std::vector<std::byte> pixels(128, std::byte{0x5A});
    auto writeResult = device.WriteBuffer(src, 0, std::span<const std::byte>(pixels));
    ASSERT_TRUE(writeResult.IsOk()) << writeResult.GetMessage();

    duct::rhi::TextureDesc dstDesc{};
    dstDesc.width = 4;
    dstDesc.height = 4;
    dstDesc.depth = 1;
    dstDesc.mipLevels = 1;
    dstDesc.arrayLayers = 6;
    dstDesc.format = duct::rhi::Format::R16G16B16A16_SFloat;
    dstDesc.dimension = duct::rhi::TextureDimension::TextureCube;
    dstDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    auto textureResult = device.CreateTexture(dstDesc);
    ASSERT_TRUE(textureResult.IsOk()) << textureResult.GetMessage();
    auto texture = std::move(textureResult).Unwrap();

    duct::rhi::BufferTextureCopyRegion region{};
    region.subresource.arrayLayer = 3;
    region.width = 4;
    region.height = 4;
    region.depth = 1;
    auto copyResult = device.CopyBufferToTexture(src, texture, region);
    EXPECT_TRUE(copyResult.IsOk()) << copyResult.GetMessage();
    EXPECT_TRUE(device.GetTextureStorage(texture).size() == 128);
}

} // namespace
