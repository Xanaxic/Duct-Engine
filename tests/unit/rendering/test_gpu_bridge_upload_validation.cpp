#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"

#include "tests/shared/rendering/mock_rhi_device.h"

#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <limits>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using duct::tests::rendering::MockDevice;

[[nodiscard]] auto CreateUploadTarget(MockDevice& device, duct::rhi::Format format)
    -> duct::rhi::TextureHandle {
    duct::rhi::TextureDesc desc{};
    desc.width = 2;
    desc.height = 2;
    desc.depth = 1;
    desc.mipLevels = 1;
    desc.arrayLayers = 1;
    desc.format = format;
    desc.dimension = duct::rhi::TextureDimension::Texture2D;
    desc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    auto result = device.CreateTexture(desc);
    EXPECT_TRUE(result.IsOk()) << result.GetMessage();
    return std::move(result).Unwrap();
}

TEST(GpuBridgeUpload, Rgba16fTightlyPackedAccepted) {
    MockDevice device;
    auto bridge = duct::gpu::GPUResourceBridge::Create(device).Unwrap();
    auto texture = CreateUploadTarget(device, duct::rhi::Format::R16G16B16A16_SFloat);

    std::vector<std::byte> pixels(2 * 2 * 8, std::byte{0});
    duct::gpu::TextureUploadRequest request{};
    request.dst = texture;
    request.width = 2;
    request.height = 2;
    request.rowPitch = 0;
    request.format = duct::rhi::Format::R16G16B16A16_SFloat;
    request.data = std::span<const std::byte>(pixels);

    auto result = bridge->UploadTexture2D(request);
    EXPECT_TRUE(result.IsOk()) << result.GetMessage();
}

TEST(GpuBridgeUpload, UndefinedFormatRejected) {
    MockDevice device;
    auto bridge = duct::gpu::GPUResourceBridge::Create(device).Unwrap();
    auto texture = CreateUploadTarget(device, duct::rhi::Format::R8G8B8A8_UNorm);

    std::vector<std::byte> pixels(2 * 2 * 4, std::byte{0});
    duct::gpu::TextureUploadRequest request{};
    request.dst = texture;
    request.width = 2;
    request.height = 2;
    request.format = duct::rhi::Format::Undefined;
    request.data = std::span<const std::byte>(pixels);

    auto result = bridge->UploadTexture2D(request);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetMessage().find("Undefined") != std::string_view::npos);
}

TEST(GpuBridgeUpload, RowPitchSmallerThanWidthTimesBppRejected) {
    MockDevice device;
    auto bridge = duct::gpu::GPUResourceBridge::Create(device).Unwrap();
    auto texture = CreateUploadTarget(device, duct::rhi::Format::R16G16B16A16_SFloat);

    std::vector<std::byte> pixels(2 * 2 * 8, std::byte{0});
    duct::gpu::TextureUploadRequest request{};
    request.dst = texture;
    request.width = 2;
    request.height = 2;
    request.rowPitch = 8;
    request.format = duct::rhi::Format::R16G16B16A16_SFloat;
    request.data = std::span<const std::byte>(pixels);

    auto result = bridge->UploadTexture2D(request);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetMessage().find("rowPitch") != std::string_view::npos);
}

TEST(GpuBridgeUpload, PaddedRowPitchRejectedThisBatch) {
    MockDevice device;
    auto bridge = duct::gpu::GPUResourceBridge::Create(device).Unwrap();
    auto texture = CreateUploadTarget(device, duct::rhi::Format::R16G16B16A16_SFloat);

    std::vector<std::byte> pixels(2 * 24, std::byte{0});
    duct::gpu::TextureUploadRequest request{};
    request.dst = texture;
    request.width = 2;
    request.height = 2;
    request.rowPitch = 24;
    request.format = duct::rhi::Format::R16G16B16A16_SFloat;
    request.data = std::span<const std::byte>(pixels);

    auto result = bridge->UploadTexture2D(request);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetMessage().find("padded rowPitch") != std::string_view::npos);
}

TEST(GpuBridgeUpload, RowPitchOverflowRejected) {
    MockDevice device;
    auto bridge = duct::gpu::GPUResourceBridge::Create(device).Unwrap();
    auto texture = CreateUploadTarget(device, duct::rhi::Format::R16G16B16A16_SFloat);

    std::vector<std::byte> pixels(8, std::byte{0});
    duct::gpu::TextureUploadRequest request{};
    request.dst = texture;
    request.width = std::numeric_limits<std::uint32_t>::max();
    request.height = 1;
    request.rowPitch = 0;
    request.format = duct::rhi::Format::R16G16B16A16_SFloat;
    request.data = std::span<const std::byte>(pixels);

    auto result = bridge->UploadTexture2D(request);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetMessage().find("overflows rowPitch") != std::string_view::npos);
}

} // namespace
