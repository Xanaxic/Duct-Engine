#include "tests/shared/rendering/mock_rhi_device.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <gtest/gtest.h>
#include <span>
#include <utility>
#include <vector>

namespace {

using duct::tests::rendering::MockDevice;

TEST(MockTextureReadback, NativeDepthFootprintsKeepUploadsAndShortRowsInvalid) {
    using namespace duct::rhi;
    MockDevice device;
    for (const auto format : {Format::D16_UNorm, Format::D32_SFloat}) {
        const auto pitch = format == Format::D16_UNorm ? 256U : 512U;
        TextureInfo depth{.width = 65,
                          .height = 7,
                          .depth = 1,
                          .mipLevels = 1,
                          .arrayLayers = 1,
                          .format = format,
                          .usage = TextureUsage::DepthStencilAttachment |
                                   TextureUsage::TransferSrc | TextureUsage::TransferDst};
        BufferInfo dst{.size = 7ULL * pitch,
                       .usage = BufferUsage::TransferDst,
                       .memoryUsage = MemoryUsage::GpuToCpu};
        EXPECT_TRUE(ValidateTextureReadback(depth, dst, pitch, 256).IsOk());
        EXPECT_TRUE(ValidateTextureReadback(depth, dst, pitch - 1, 256).IsErr());
        --dst.size;
        EXPECT_TRUE(ValidateTextureReadback(depth, dst, pitch, 256).IsErr());
        dst.size++;
        depth.usage = TextureUsage::DepthStencilAttachment;
        EXPECT_TRUE(ValidateTextureReadback(depth, dst, pitch, 256).IsErr());
        auto image = device.CreateTexture({.width = 65,
                                           .height = 7,
                                           .format = format,
                                           .usage = depth.usage | TextureUsage::TransferDst});
        auto upload = device.CreateBuffer({.size = dst.size,
                                           .usage = BufferUsage::TransferSrc,
                                           .memoryUsage = MemoryUsage::CpuToGpu});
        ASSERT_TRUE(image.IsOk() && upload.IsOk());
        EXPECT_TRUE(
            device.CopyBufferToTexture(upload.Unwrap(), image.Unwrap(), {.width = 65, .height = 7})
                .IsErr());
    }
}

TEST(MockCopyBufferToTexture, Rgba16fCopySizeUsesEightBpp) {
    MockDevice device;

    duct::rhi::BufferDesc srcDesc{};
    srcDesc.size = 128;
    srcDesc.usage = duct::rhi::BufferUsage::TransferSrc;
    srcDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    auto srcResult = device.CreateBuffer(srcDesc);
    ASSERT_TRUE(srcResult.IsOk()) << srcResult.GetError().Message();
    auto src = std::move(srcResult).Unwrap();
    std::vector<std::byte> pixels(128, std::byte{0x5A});
    auto writeResult = device.WriteBuffer(src, 0, std::span<const std::byte>(pixels));
    ASSERT_TRUE(writeResult.IsOk()) << writeResult.GetError().Message();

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
    ASSERT_TRUE(textureResult.IsOk()) << textureResult.GetError().Message();
    auto texture = std::move(textureResult).Unwrap();

    duct::rhi::BufferTextureCopyRegion region{};
    region.subresource.arrayLayer = 3;
    region.width = 4;
    region.height = 4;
    region.depth = 1;
    auto copyResult = device.CopyBufferToTexture(src, texture, region);
    EXPECT_TRUE(copyResult.IsOk()) << copyResult.GetError().Message();
    const auto& storage = device.GetTextureStorage(texture);
    ASSERT_GE(storage.size(), 512u);
    const auto layerOffset = 3u * 128u;
    EXPECT_EQ(
        std::vector<std::byte>(storage.begin() + layerOffset, storage.begin() + layerOffset + 128u),
        pixels);
}

TEST(MockCopyBufferToTexture, BufferRowLengthSkipsSourcePadding) {
    MockDevice device;

    constexpr std::uint32_t kWidth = 2;
    constexpr std::uint32_t kHeight = 2;
    constexpr std::size_t kBytesPerPixel = 4;
    constexpr std::size_t kSourceRowStride = 4 * kBytesPerPixel;
    constexpr std::size_t kSourceBytes = kSourceRowStride * kHeight;

    duct::rhi::BufferDesc srcDesc{};
    srcDesc.size = kSourceBytes;
    srcDesc.usage = duct::rhi::BufferUsage::TransferSrc;
    srcDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    auto srcResult = device.CreateBuffer(srcDesc);
    ASSERT_TRUE(srcResult.IsOk()) << srcResult.GetError().Message();
    auto src = std::move(srcResult).Unwrap();

    std::vector<std::byte> paddedPixels(kSourceBytes, std::byte{0xEE});
    const std::vector<std::byte> expected{
        std::byte{0x01}, std::byte{0x02}, std::byte{0x03}, std::byte{0x04},
        std::byte{0x05}, std::byte{0x06}, std::byte{0x07}, std::byte{0x08},
        std::byte{0x11}, std::byte{0x12}, std::byte{0x13}, std::byte{0x14},
        std::byte{0x15}, std::byte{0x16}, std::byte{0x17}, std::byte{0x18},
    };
    std::copy_n(expected.begin(), kWidth * kBytesPerPixel, paddedPixels.begin());
    std::copy_n(expected.begin() + kWidth * kBytesPerPixel, kWidth * kBytesPerPixel,
                paddedPixels.begin() + kSourceRowStride);

    auto writeResult = device.WriteBuffer(src, 0, std::span<const std::byte>(paddedPixels));
    ASSERT_TRUE(writeResult.IsOk()) << writeResult.GetError().Message();

    duct::rhi::TextureDesc dstDesc{};
    dstDesc.width = kWidth;
    dstDesc.height = kHeight;
    dstDesc.depth = 1;
    dstDesc.mipLevels = 1;
    dstDesc.arrayLayers = 1;
    dstDesc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    dstDesc.dimension = duct::rhi::TextureDimension::Texture2D;
    dstDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    auto textureResult = device.CreateTexture(dstDesc);
    ASSERT_TRUE(textureResult.IsOk()) << textureResult.GetError().Message();
    auto texture = std::move(textureResult).Unwrap();

    duct::rhi::BufferTextureCopyRegion region{};
    region.bufferRowLength = 4;
    region.width = kWidth;
    region.height = kHeight;
    region.depth = 1;

    auto copyResult = device.CopyBufferToTexture(src, texture, region);
    ASSERT_TRUE(copyResult.IsOk()) << copyResult.GetError().Message();

    const auto& storage = device.GetTextureStorage(texture);
    ASSERT_GE(storage.size(), expected.size());
    EXPECT_EQ(std::vector<std::byte>(storage.begin(), storage.begin() + expected.size()), expected);
}

TEST(MockCopyBufferToTexture, BoundsCheckIncludesPaddedBufferRowLength) {
    MockDevice device;

    duct::rhi::BufferDesc srcDesc{};
    srcDesc.size = 16;
    srcDesc.usage = duct::rhi::BufferUsage::TransferSrc;
    srcDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    auto srcResult = device.CreateBuffer(srcDesc);
    ASSERT_TRUE(srcResult.IsOk()) << srcResult.GetError().Message();
    auto src = std::move(srcResult).Unwrap();

    duct::rhi::TextureDesc dstDesc{};
    dstDesc.width = 2;
    dstDesc.height = 2;
    dstDesc.depth = 1;
    dstDesc.mipLevels = 1;
    dstDesc.arrayLayers = 1;
    dstDesc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    dstDesc.dimension = duct::rhi::TextureDimension::Texture2D;
    dstDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    auto textureResult = device.CreateTexture(dstDesc);
    ASSERT_TRUE(textureResult.IsOk()) << textureResult.GetError().Message();
    auto texture = std::move(textureResult).Unwrap();

    duct::rhi::BufferTextureCopyRegion region{};
    region.bufferRowLength = 4;
    region.width = 2;
    region.height = 2;
    region.depth = 1;

    auto copyResult = device.CopyBufferToTexture(src, texture, region);
    EXPECT_TRUE(copyResult.IsErr());
}

TEST(MockCopyBufferToTexture, RejectsMissingTransferSrcUsage) {
    MockDevice device;

    duct::rhi::BufferDesc srcDesc{};
    srcDesc.size = 16;
    srcDesc.usage = duct::rhi::BufferUsage::Uniform;
    srcDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    auto srcResult = device.CreateBuffer(srcDesc);
    ASSERT_TRUE(srcResult.IsOk()) << srcResult.GetError().Message();
    auto src = std::move(srcResult).Unwrap();

    duct::rhi::TextureDesc dstDesc{};
    dstDesc.width = 2;
    dstDesc.height = 2;
    dstDesc.depth = 1;
    dstDesc.mipLevels = 1;
    dstDesc.arrayLayers = 1;
    dstDesc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    dstDesc.dimension = duct::rhi::TextureDimension::Texture2D;
    dstDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    auto textureResult = device.CreateTexture(dstDesc);
    ASSERT_TRUE(textureResult.IsOk()) << textureResult.GetError().Message();
    auto texture = std::move(textureResult).Unwrap();

    duct::rhi::BufferTextureCopyRegion region{};
    region.width = 2;
    region.height = 2;
    region.depth = 1;

    auto copyResult = device.CopyBufferToTexture(src, texture, region);
    EXPECT_TRUE(copyResult.IsErr());
}

TEST(MockCopyBufferToTexture, RejectsMissingTransferDstUsage) {
    MockDevice device;

    duct::rhi::BufferDesc srcDesc{};
    srcDesc.size = 16;
    srcDesc.usage = duct::rhi::BufferUsage::TransferSrc;
    srcDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    auto srcResult = device.CreateBuffer(srcDesc);
    ASSERT_TRUE(srcResult.IsOk()) << srcResult.GetError().Message();
    auto src = std::move(srcResult).Unwrap();

    duct::rhi::TextureDesc dstDesc{};
    dstDesc.width = 2;
    dstDesc.height = 2;
    dstDesc.depth = 1;
    dstDesc.mipLevels = 1;
    dstDesc.arrayLayers = 1;
    dstDesc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    dstDesc.dimension = duct::rhi::TextureDimension::Texture2D;
    dstDesc.usage = duct::rhi::TextureUsage::Sampled;
    auto textureResult = device.CreateTexture(dstDesc);
    ASSERT_TRUE(textureResult.IsOk()) << textureResult.GetError().Message();
    auto texture = std::move(textureResult).Unwrap();

    duct::rhi::BufferTextureCopyRegion region{};
    region.width = 2;
    region.height = 2;
    region.depth = 1;

    auto copyResult = device.CopyBufferToTexture(src, texture, region);
    EXPECT_TRUE(copyResult.IsErr());
}

TEST(MockBlockingCopyBatch, EmptyBatchDoesNotSubmit) {
    MockDevice device;

    auto result = device.ExecuteBlockingCopyBatch({});

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().copyOperationCount, 0u);
    EXPECT_EQ(device.GetCopyBatchSubmissionCount(), 0u);
}

TEST(MockBlockingCopyBatch, MultipleCopiesUseOneSubmission) {
    MockDevice device;
    const std::array<std::byte, 8> source{
        std::byte{0x01}, std::byte{0x02}, std::byte{0x03}, std::byte{0x04},
        std::byte{0x11}, std::byte{0x12}, std::byte{0x13}, std::byte{0x14},
    };

    duct::rhi::BufferDesc srcDesc{};
    srcDesc.size = source.size();
    srcDesc.usage = duct::rhi::BufferUsage::TransferSrc;
    srcDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    auto srcResult = device.CreateBuffer(srcDesc);
    ASSERT_TRUE(srcResult.IsOk()) << srcResult.GetError().Message();
    const auto src = std::move(srcResult).Unwrap();
    ASSERT_TRUE(device.WriteBuffer(src, 0, source).IsOk());

    duct::rhi::BufferDesc dstDesc{};
    dstDesc.size = source.size();
    dstDesc.usage = duct::rhi::BufferUsage::TransferDst;
    dstDesc.memoryUsage = duct::rhi::MemoryUsage::GpuToCpu;
    auto dstResult = device.CreateBuffer(dstDesc);
    ASSERT_TRUE(dstResult.IsOk()) << dstResult.GetError().Message();
    const auto dst = std::move(dstResult).Unwrap();

    const std::array<duct::rhi::BlockingCopyCommand, 2> commands{
        duct::rhi::BlockingBufferCopy{
            .src = src,
            .dst = dst,
            .srcOffset = 0,
            .dstOffset = 0,
            .size = 4,
        },
        duct::rhi::BlockingBufferCopy{
            .src = src,
            .dst = dst,
            .srcOffset = 4,
            .dstOffset = 4,
            .size = 4,
        },
    };
    auto copyResult = device.ExecuteBlockingCopyBatch(commands);
    ASSERT_TRUE(copyResult.IsOk()) << copyResult.GetError().Message();

    std::array<std::byte, 8> actual{};
    ASSERT_TRUE(device.ReadBuffer(dst, 0, actual).IsOk());
    EXPECT_EQ(actual, source);
    EXPECT_EQ(copyResult.Unwrap().copyOperationCount, 2u);
    EXPECT_EQ(device.GetCopyBatchSubmissionCount(), 1u);
}

TEST(MockBlockingCopyBatch, ValidationFailureRollsBackEarlierCopies) {
    MockDevice device;
    const std::array<std::byte, 4> source{std::byte{0x21}, std::byte{0x22}, std::byte{0x23},
                                          std::byte{0x24}};

    duct::rhi::BufferDesc srcDesc{};
    srcDesc.size = source.size();
    srcDesc.usage = duct::rhi::BufferUsage::TransferSrc;
    srcDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    auto srcResult = device.CreateBuffer(srcDesc);
    ASSERT_TRUE(srcResult.IsOk()) << srcResult.GetError().Message();
    const auto src = std::move(srcResult).Unwrap();
    ASSERT_TRUE(device.WriteBuffer(src, 0, source).IsOk());

    duct::rhi::BufferDesc dstDesc{};
    dstDesc.size = source.size();
    dstDesc.usage = duct::rhi::BufferUsage::TransferDst;
    dstDesc.memoryUsage = duct::rhi::MemoryUsage::GpuToCpu;
    auto dstResult = device.CreateBuffer(dstDesc);
    ASSERT_TRUE(dstResult.IsOk()) << dstResult.GetError().Message();
    const auto dst = std::move(dstResult).Unwrap();

    const std::array<duct::rhi::BlockingCopyCommand, 2> commands{
        duct::rhi::BlockingBufferCopy{.src = src, .dst = dst, .size = 4},
        duct::rhi::BlockingBufferCopy{
            .src = src,
            .dst = dst,
            .srcOffset = 3,
            .dstOffset = 0,
            .size = 4,
        },
    };
    auto copyResult = device.ExecuteBlockingCopyBatch(commands);
    EXPECT_TRUE(copyResult.IsErr());

    std::array<std::byte, 4> actual{};
    ASSERT_TRUE(device.ReadBuffer(dst, 0, actual).IsOk());
    EXPECT_EQ(actual, (std::array<std::byte, 4>{}));
    EXPECT_EQ(device.GetCopyBatchSubmissionCount(), 1u);
}

// Helper: create a 2x2 RGBA8 texture (TransferSrc|TransferDst) with deterministic uploaded bytes.
struct ReadbackFixture {
    duct::rhi::TextureHandle texture{};
    duct::rhi::BufferHandle readback{};
    std::vector<std::byte> source{};
    std::size_t imageBytes = 0;
};

[[nodiscard]] auto MakeReadbackFixture(MockDevice& device) -> ReadbackFixture {
    constexpr std::uint32_t kWidth = 2;
    constexpr std::uint32_t kHeight = 2;
    constexpr std::size_t kBytesPerPixel = 4; // R8G8B8A8_UNorm
    const std::size_t imageBytes = static_cast<std::size_t>(kWidth) * kHeight * kBytesPerPixel;

    ReadbackFixture fixture;
    fixture.imageBytes = imageBytes;
    fixture.source.resize(imageBytes);
    for (std::size_t i = 0; i < imageBytes; ++i) {
        fixture.source[i] = std::byte{static_cast<unsigned char>(i * 11u + 1u)};
    }

    duct::rhi::BufferDesc uploadDesc{};
    uploadDesc.size = imageBytes;
    uploadDesc.usage = duct::rhi::BufferUsage::TransferSrc;
    uploadDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    auto uploadResult = device.CreateBuffer(uploadDesc);
    EXPECT_TRUE(uploadResult.IsOk()) << uploadResult.GetError().Message();
    auto upload = std::move(uploadResult).Unwrap();
    auto writeResult = device.WriteBuffer(upload, 0, std::span<const std::byte>(fixture.source));
    EXPECT_TRUE(writeResult.IsOk()) << writeResult.GetError().Message();

    duct::rhi::TextureDesc texDesc{};
    texDesc.width = kWidth;
    texDesc.height = kHeight;
    texDesc.depth = 1;
    texDesc.mipLevels = 1;
    texDesc.arrayLayers = 1;
    texDesc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    texDesc.dimension = duct::rhi::TextureDimension::Texture2D;
    texDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferSrc |
                    duct::rhi::TextureUsage::TransferDst;
    auto texResult = device.CreateTexture(texDesc);
    EXPECT_TRUE(texResult.IsOk()) << texResult.GetError().Message();
    fixture.texture = std::move(texResult).Unwrap();

    duct::rhi::BufferTextureCopyRegion uploadRegion{};
    uploadRegion.width = kWidth;
    uploadRegion.height = kHeight;
    uploadRegion.depth = 1;
    auto uploadCopy = device.CopyBufferToTexture(upload, fixture.texture, uploadRegion);
    EXPECT_TRUE(uploadCopy.IsOk()) << uploadCopy.GetError().Message();

    duct::rhi::BufferDesc readbackDesc{};
    readbackDesc.size = imageBytes;
    readbackDesc.usage = duct::rhi::BufferUsage::TransferDst;
    readbackDesc.memoryUsage = duct::rhi::MemoryUsage::GpuToCpu;
    auto readbackResult = device.CreateBuffer(readbackDesc);
    EXPECT_TRUE(readbackResult.IsOk()) << readbackResult.GetError().Message();
    fixture.readback = std::move(readbackResult).Unwrap();

    return fixture;
}

[[nodiscard]] auto TightlyPackedRegion(std::uint32_t width, std::uint32_t height)
    -> duct::rhi::BufferTextureCopyRegion {
    duct::rhi::BufferTextureCopyRegion region{};
    region.bufferOffset = 0;
    region.bufferRowLength = 0;
    region.bufferImageHeight = 0;
    region.width = width;
    region.height = height;
    region.depth = 1;
    return region;
}

TEST(MockTextureReadback, CopyTextureToBufferThenReadBufferRoundTrips) {
    MockDevice device;
    auto fixture = MakeReadbackFixture(device);

    const auto region = TightlyPackedRegion(2, 2);
    auto copyResult = device.CopyTextureToBuffer(fixture.texture, fixture.readback, region);
    ASSERT_TRUE(copyResult.IsOk()) << copyResult.GetError().Message();

    std::vector<std::byte> out(fixture.imageBytes, std::byte{0});
    auto readResult = device.ReadBuffer(fixture.readback, 0, std::span<std::byte>(out));
    ASSERT_TRUE(readResult.IsOk()) << readResult.GetError().Message();

    EXPECT_EQ(out, fixture.source);
}

TEST(MockTextureReadback, CopyTextureToBufferRejectsSubregionPastUploadedRows) {
    MockDevice device;

    constexpr std::uint32_t kTextureWidth = 4;
    constexpr std::uint32_t kTextureHeight = 4;
    constexpr std::uint32_t kUploadedWidth = 2;
    constexpr std::uint32_t kUploadedHeight = 2;
    constexpr std::size_t kBytesPerPixel = 4;
    constexpr std::size_t kUploadBytes =
        static_cast<std::size_t>(kUploadedWidth) * kUploadedHeight * kBytesPerPixel;

    duct::rhi::BufferDesc uploadDesc{};
    uploadDesc.size = kUploadBytes;
    uploadDesc.usage = duct::rhi::BufferUsage::TransferSrc;
    uploadDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    auto uploadResult = device.CreateBuffer(uploadDesc);
    ASSERT_TRUE(uploadResult.IsOk()) << uploadResult.GetError().Message();
    auto upload = std::move(uploadResult).Unwrap();

    std::vector<std::byte> uploaded(kUploadBytes, std::byte{0x5A});
    auto writeResult = device.WriteBuffer(upload, 0, std::span<const std::byte>(uploaded));
    ASSERT_TRUE(writeResult.IsOk()) << writeResult.GetError().Message();

    duct::rhi::TextureDesc texDesc{};
    texDesc.width = kTextureWidth;
    texDesc.height = kTextureHeight;
    texDesc.depth = 1;
    texDesc.mipLevels = 1;
    texDesc.arrayLayers = 1;
    texDesc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    texDesc.dimension = duct::rhi::TextureDimension::Texture2D;
    texDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferSrc |
                    duct::rhi::TextureUsage::TransferDst;
    auto textureResult = device.CreateTexture(texDesc);
    ASSERT_TRUE(textureResult.IsOk()) << textureResult.GetError().Message();
    auto texture = std::move(textureResult).Unwrap();

    duct::rhi::BufferTextureCopyRegion uploadRegion{};
    uploadRegion.width = kUploadedWidth;
    uploadRegion.height = kUploadedHeight;
    uploadRegion.depth = 1;
    auto uploadCopy = device.CopyBufferToTexture(upload, texture, uploadRegion);
    ASSERT_TRUE(uploadCopy.IsOk()) << uploadCopy.GetError().Message();
    ASSERT_EQ(device.GetTextureStorage(texture).size(), 24u);

    duct::rhi::BufferDesc readbackDesc{};
    readbackDesc.size = kUploadBytes;
    readbackDesc.usage = duct::rhi::BufferUsage::TransferDst;
    readbackDesc.memoryUsage = duct::rhi::MemoryUsage::GpuToCpu;
    auto readbackResult = device.CreateBuffer(readbackDesc);
    ASSERT_TRUE(readbackResult.IsOk()) << readbackResult.GetError().Message();
    auto readback = std::move(readbackResult).Unwrap();

    auto readbackRegion = TightlyPackedRegion(kUploadedWidth, kUploadedHeight);
    readbackRegion.offsetX = 2;
    auto result = device.CopyTextureToBuffer(texture, readback, readbackRegion);
    EXPECT_TRUE(result.IsErr());
}

TEST(MockTextureReadback, ReadBufferRejectsInvalidHandle) {
    MockDevice device;
    std::vector<std::byte> out(16, std::byte{0});
    auto result = device.ReadBuffer(duct::rhi::BufferHandle{}, 0, std::span<std::byte>(out));
    EXPECT_TRUE(result.IsErr());
}

TEST(MockTextureReadback, ReadBufferRejectsNonGpuToCpuBuffer) {
    MockDevice device;
    duct::rhi::BufferDesc desc{};
    desc.size = 16;
    desc.usage = duct::rhi::BufferUsage::TransferDst;
    desc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu; // wrong memory usage for readback
    auto bufferResult = device.CreateBuffer(desc);
    ASSERT_TRUE(bufferResult.IsOk()) << bufferResult.GetError().Message();
    auto buffer = std::move(bufferResult).Unwrap();

    std::vector<std::byte> out(16, std::byte{0});
    auto result = device.ReadBuffer(buffer, 0, std::span<std::byte>(out));
    EXPECT_TRUE(result.IsErr());
}

TEST(MockTextureReadback, ReadBufferRejectsEmptySpan) {
    MockDevice device;
    duct::rhi::BufferDesc desc{};
    desc.size = 16;
    desc.usage = duct::rhi::BufferUsage::TransferDst;
    desc.memoryUsage = duct::rhi::MemoryUsage::GpuToCpu;
    auto bufferResult = device.CreateBuffer(desc);
    ASSERT_TRUE(bufferResult.IsOk()) << bufferResult.GetError().Message();
    auto buffer = std::move(bufferResult).Unwrap();

    auto result = device.ReadBuffer(buffer, 0, std::span<std::byte>());
    EXPECT_TRUE(result.IsErr());
}

TEST(MockTextureReadback, ReadBufferRejectsOutOfRange) {
    MockDevice device;
    duct::rhi::BufferDesc desc{};
    desc.size = 16;
    desc.usage = duct::rhi::BufferUsage::TransferDst;
    desc.memoryUsage = duct::rhi::MemoryUsage::GpuToCpu;
    auto bufferResult = device.CreateBuffer(desc);
    ASSERT_TRUE(bufferResult.IsOk()) << bufferResult.GetError().Message();
    auto buffer = std::move(bufferResult).Unwrap();

    std::vector<std::byte> out(16, std::byte{0});
    auto result = device.ReadBuffer(buffer, 8, std::span<std::byte>(out));
    EXPECT_TRUE(result.IsErr());
}

TEST(MockTextureReadback, CopyTextureToBufferRejectsMissingTransferSrc) {
    MockDevice device;

    duct::rhi::TextureDesc texDesc{};
    texDesc.width = 2;
    texDesc.height = 2;
    texDesc.depth = 1;
    texDesc.mipLevels = 1;
    texDesc.arrayLayers = 1;
    texDesc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    texDesc.dimension = duct::rhi::TextureDimension::Texture2D;
    texDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    auto texResult = device.CreateTexture(texDesc);
    ASSERT_TRUE(texResult.IsOk()) << texResult.GetError().Message();
    auto texture = std::move(texResult).Unwrap();

    duct::rhi::BufferDesc bufDesc{};
    bufDesc.size = 16;
    bufDesc.usage = duct::rhi::BufferUsage::TransferDst;
    bufDesc.memoryUsage = duct::rhi::MemoryUsage::GpuToCpu;
    auto bufResult = device.CreateBuffer(bufDesc);
    ASSERT_TRUE(bufResult.IsOk()) << bufResult.GetError().Message();
    auto buffer = std::move(bufResult).Unwrap();

    const auto region = TightlyPackedRegion(2, 2);
    auto result = device.CopyTextureToBuffer(texture, buffer, region);
    EXPECT_TRUE(result.IsErr());
}

TEST(MockTextureReadback, CopyTextureToBufferRejectsMissingTransferDst) {
    MockDevice device;
    auto fixture = MakeReadbackFixture(device);

    duct::rhi::BufferDesc bufDesc{};
    bufDesc.size = fixture.imageBytes;
    bufDesc.usage = duct::rhi::BufferUsage::Uniform; // no TransferDst
    bufDesc.memoryUsage = duct::rhi::MemoryUsage::GpuToCpu;
    auto bufResult = device.CreateBuffer(bufDesc);
    ASSERT_TRUE(bufResult.IsOk()) << bufResult.GetError().Message();
    auto buffer = std::move(bufResult).Unwrap();

    const auto region = TightlyPackedRegion(2, 2);
    auto result = device.CopyTextureToBuffer(fixture.texture, buffer, region);
    EXPECT_TRUE(result.IsErr());
}

TEST(MockTextureReadback, CopyTextureToBufferRejectsEmptyRegion) {
    MockDevice device;
    auto fixture = MakeReadbackFixture(device);

    duct::rhi::BufferTextureCopyRegion region{};
    region.width = 0; // invalid: empty region
    region.height = 2;
    region.depth = 1;
    auto result = device.CopyTextureToBuffer(fixture.texture, fixture.readback, region);
    EXPECT_TRUE(result.IsErr());
}

TEST(MockTextureReadback, CopyTextureToBufferRejectsPaddedBufferRowLength) {
    MockDevice device;
    auto fixture = MakeReadbackFixture(device);

    auto region = TightlyPackedRegion(2, 2);
    region.bufferRowLength = 4;
    auto result = device.CopyTextureToBuffer(fixture.texture, fixture.readback, region);
    EXPECT_TRUE(result.IsErr());
}

TEST(MockTextureReadback, CopyTextureToBufferRejectsPaddedBufferImageHeight) {
    MockDevice device;
    auto fixture = MakeReadbackFixture(device);

    auto region = TightlyPackedRegion(2, 2);
    region.bufferImageHeight = 4;
    auto result = device.CopyTextureToBuffer(fixture.texture, fixture.readback, region);
    EXPECT_TRUE(result.IsErr());
}

TEST(MockTextureReadback, CopyTextureToBufferRejectsInvalidTextureHandle) {
    MockDevice device;
    auto fixture = MakeReadbackFixture(device);

    const auto region = TightlyPackedRegion(2, 2);
    auto result = device.CopyTextureToBuffer(duct::rhi::TextureHandle{}, fixture.readback, region);
    EXPECT_TRUE(result.IsErr());
}

} // namespace
