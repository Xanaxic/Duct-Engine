// Integration test: D3D12 public resource lifecycle through the RHI factory path.

#include "engine/core/error/error_code.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <gtest/gtest.h>

#ifdef CreateWindow
#undef CreateWindow
#endif

#include <cstddef>
#include <cstdio>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace {

template <typename ResultT> void PrintResultError(const char* operation, const ResultT& result) {
    std::printf("[ERROR] %s failed: %.*s\n", operation,
                static_cast<int>(result.GetMessage().size()), result.GetMessage().data());
}

template <typename ResultT>
void ExpectExplicitD3D12Unsupported(const char* operation, const ResultT& result) {
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find(operation), std::string_view::npos);
    EXPECT_NE(result.GetMessage().find("RF-11 D3D12 resource/command parity"),
              std::string_view::npos);
}

struct LiveD3D12Device {
    duct::platform::Platform platform;
    duct::platform::Window window;
    std::unique_ptr<duct::rhi::RHIDevice> device;
};

[[nodiscard]] auto CreateLiveD3D12Device() -> duct::Result<LiveD3D12Device> {
    auto platformResult = duct::platform::Platform::Create(
        duct::platform::PlatformInitDesc{.appName = "Duct D3D12 Phase 3 Test"});
    if (platformResult.IsErr()) {
        return duct::Result<LiveD3D12Device>::Err(platformResult.GetError(),
                                                  std::string(platformResult.GetMessage()));
    }
    auto platform = std::move(platformResult).Unwrap();

    auto windowResult = platform.CreateWindow(duct::platform::WindowDesc{
        .title = "Duct D3D12 Phase 3 Test",
        .width = 64,
        .height = 64,
        .vsync = duct::platform::VsyncMode::Off,
        .resizable = false,
        .highDpi = false,
    });
    if (windowResult.IsErr()) {
        return duct::Result<LiveD3D12Device>::Err(windowResult.GetError(),
                                                  std::string(windowResult.GetMessage()));
    }
    auto window = std::move(windowResult).Unwrap();

    duct::rhi::RHIConfig config{};
    config.preferredBackend = duct::rhi::Backend::D3D12;
    config.enableValidation = false;
    config.enableDebugLabels = false;
    config.maxFramesInFlight = 1;

    auto deviceResult = duct::rhi::CreateRHIDevice(config, window);
    if (deviceResult.IsErr()) {
        return duct::Result<LiveD3D12Device>::Err(deviceResult.GetError(),
                                                  std::string(deviceResult.GetMessage()));
    }

    return duct::Result<LiveD3D12Device>::Ok(LiveD3D12Device{
        .platform = std::move(platform),
        .window = std::move(window),
        .device = std::move(deviceResult).Unwrap(),
    });
}

[[nodiscard]] auto
MakeBufferDesc(duct::rhi::MemoryUsage memoryUsage = duct::rhi::MemoryUsage::GpuOnly)
    -> duct::rhi::BufferDesc {
    return duct::rhi::BufferDesc{
        .size = 4096,
        .usage = duct::rhi::BufferUsage::Vertex | duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = memoryUsage,
        .debugName = "phase3 vertex buffer",
    };
}

[[nodiscard]] auto MakeTexture2DDesc() -> duct::rhi::TextureDesc {
    return duct::rhi::TextureDesc{
        .width = 16,
        .height = 16,
        .depth = 1,
        .mipLevels = 1,
        .arrayLayers = 1,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .dimension = duct::rhi::TextureDimension::Texture2D,
        .usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst,
        .samples = 1,
        .debugName = "phase3 texture2d",
    };
}

[[nodiscard]] auto MakeTextureCubeDesc() -> duct::rhi::TextureDesc {
    duct::rhi::TextureDesc desc = MakeTexture2DDesc();
    desc.arrayLayers = 6;
    desc.dimension = duct::rhi::TextureDimension::TextureCube;
    desc.debugName = "phase3 texture cube";
    return desc;
}

[[nodiscard]] auto MakeBackingDesc(duct::rhi::RhiPlacedResourceKind kinds)
    -> duct::rhi::RhiBackingBlockDesc {
    return duct::rhi::RhiBackingBlockDesc{
        .size = 65536,
        .alignment = 65536,
        .requiredResourceSize = 4096,
        .requiredResourceAlignment = 256,
        .memoryTypeBits = 0x1,
        .domain = duct::rhi::GpuMemoryDomain::DeviceLocal,
        .allowedResourceKinds = kinds,
        .mappingCoherency = duct::rhi::GpuMappingCoherency::NonMappable,
        .budgetClass = duct::rhi::GpuMemoryBudgetClass::Default,
        .debugName = "phase3 backing block",
    };
}

} // namespace

TEST(D3D12ResourceDrawIntegration,
     DeviceCreatesAndDestroysBufferTextureSamplerAndBackingResources) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetMessage();
    }
    auto& device = *setup.Unwrap().device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    auto buffer = device.CreateBuffer(MakeBufferDesc());
    ASSERT_TRUE(buffer.IsOk()) << buffer.GetMessage();
    auto bufferInfo = device.GetBufferInfo(buffer.Unwrap());
    ASSERT_TRUE(bufferInfo.IsOk()) << bufferInfo.GetMessage();
    EXPECT_EQ(bufferInfo.Unwrap().size, 4096u);

    auto texture2d = device.CreateTexture(MakeTexture2DDesc());
    ASSERT_TRUE(texture2d.IsOk()) << texture2d.GetMessage();
    auto textureInfo = device.GetTextureInfo(texture2d.Unwrap());
    ASSERT_TRUE(textureInfo.IsOk()) << textureInfo.GetMessage();
    EXPECT_EQ(textureInfo.Unwrap().dimension, duct::rhi::TextureDimension::Texture2D);

    auto textureCube = device.CreateTexture(MakeTextureCubeDesc());
    ASSERT_TRUE(textureCube.IsOk()) << textureCube.GetMessage();
    auto cubeInfo = device.GetTextureInfo(textureCube.Unwrap());
    ASSERT_TRUE(cubeInfo.IsOk()) << cubeInfo.GetMessage();
    EXPECT_EQ(cubeInfo.Unwrap().arrayLayers, 6u);
    EXPECT_EQ(cubeInfo.Unwrap().dimension, duct::rhi::TextureDimension::TextureCube);

    duct::rhi::SamplerDesc samplerDesc{};
    samplerDesc.maxLod = 8.0f;
    samplerDesc.debugName = "phase3 sampler";
    auto sampler = device.CreateSampler(samplerDesc);
    ASSERT_TRUE(sampler.IsOk()) << sampler.GetMessage();

    auto backing =
        device.AllocateBackingBlock(MakeBackingDesc(duct::rhi::RhiPlacedResourceKind::Buffer));
    ASSERT_TRUE(backing.IsOk()) << backing.GetMessage();

    duct::rhi::RhiPlacedBufferDesc placedBuffer{
        .backingBlock = backing.Unwrap(),
        .offset = 0,
        .requiredAllocationSize = 4096,
        .requiredAllocationAlignment = 256,
        .memoryTypeBits = 0x1,
        .buffer = MakeBufferDesc(),
        .initialState = duct::rhi::ResourceState::CopyDst,
        .initialization = duct::rhi::RhiPlacedResourceInitialization::FullOverwrite,
        .physicalAliasingEnabled = true,
    };
    auto placed = device.CreatePlacedBuffer(placedBuffer);
    ASSERT_TRUE(placed.IsOk()) << placed.GetMessage();

    device.DestroyBuffer(placed.Unwrap());
    device.ReleaseBackingBlock(backing.Unwrap());
    device.DestroySampler(sampler.Unwrap());
    device.DestroyTexture(textureCube.Unwrap());
    device.DestroyTexture(texture2d.Unwrap());
    device.DestroyBuffer(buffer.Unwrap());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration, InvalidResourceDescriptionsFailExplicitly) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetMessage();
    }
    auto& device = *setup.Unwrap().device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    duct::rhi::BufferDesc invalidBuffer = MakeBufferDesc();
    invalidBuffer.size = 0;
    EXPECT_TRUE(device.CreateBuffer(invalidBuffer).IsErr());

    duct::rhi::TextureDesc invalidTexture = MakeTexture2DDesc();
    invalidTexture.dimension = duct::rhi::TextureDimension::Texture3D;
    invalidTexture.depth = 4;
    EXPECT_TRUE(device.CreateTexture(invalidTexture).IsErr());

    duct::rhi::TextureDesc invalidUsage = MakeTexture2DDesc();
    invalidUsage.usage = duct::rhi::TextureUsage::Storage;
    auto storage = device.CreateTexture(invalidUsage);
    ASSERT_TRUE(storage.IsErr());
    EXPECT_NE(storage.GetMessage().find("Storage"), std::string_view::npos);

    duct::rhi::TextureDesc invalidSamples = MakeTexture2DDesc();
    invalidSamples.samples = 2;
    auto multisample = device.CreateTexture(invalidSamples);
    ASSERT_TRUE(multisample.IsErr());
    EXPECT_NE(multisample.GetMessage().find("samples must be 1"), std::string_view::npos);
}

TEST(D3D12ResourceDrawIntegration, DeviceShutdownReleasesUndestroyedResourceRecords) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetMessage();
    }
    auto& device = *setup.Unwrap().device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    auto buffer = device.CreateBuffer(MakeBufferDesc());
    ASSERT_TRUE(buffer.IsOk()) << buffer.GetMessage();

    auto texture = device.CreateTexture(MakeTexture2DDesc());
    ASSERT_TRUE(texture.IsOk()) << texture.GetMessage();

    auto backing =
        device.AllocateBackingBlock(MakeBackingDesc(duct::rhi::RhiPlacedResourceKind::Buffer));
    ASSERT_TRUE(backing.IsOk()) << backing.GetMessage();

    duct::rhi::RhiPlacedBufferDesc placedBuffer{
        .backingBlock = backing.Unwrap(),
        .offset = 0,
        .requiredAllocationSize = 4096,
        .requiredAllocationAlignment = 256,
        .memoryTypeBits = 0x1,
        .buffer = MakeBufferDesc(),
        .initialState = duct::rhi::ResourceState::CopyDst,
        .initialization = duct::rhi::RhiPlacedResourceInitialization::FullOverwrite,
        .physicalAliasingEnabled = true,
    };
    auto placed = device.CreatePlacedBuffer(placedBuffer);
    ASSERT_TRUE(placed.IsOk()) << placed.GetMessage();

    EXPECT_TRUE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration, PlacedResourceValidationRejectsIncompatibleBackingBlock) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetMessage();
    }
    auto& device = *setup.Unwrap().device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    auto textureOnlyBacking =
        device.AllocateBackingBlock(MakeBackingDesc(duct::rhi::RhiPlacedResourceKind::Texture));
    ASSERT_TRUE(textureOnlyBacking.IsOk()) << textureOnlyBacking.GetMessage();

    duct::rhi::RhiPlacedBufferDesc placedBuffer{
        .backingBlock = textureOnlyBacking.Unwrap(),
        .offset = 0,
        .requiredAllocationSize = 4096,
        .requiredAllocationAlignment = 256,
        .memoryTypeBits = 0x1,
        .buffer = MakeBufferDesc(),
        .initialState = duct::rhi::ResourceState::Common,
        .initialization = duct::rhi::RhiPlacedResourceInitialization::FullOverwrite,
        .physicalAliasingEnabled = true,
    };
    auto placed = device.CreatePlacedBuffer(placedBuffer);
    ASSERT_TRUE(placed.IsErr());
    EXPECT_NE(placed.GetMessage().find("does not allow"), std::string_view::npos);

    device.ReleaseBackingBlock(textureOnlyBacking.Unwrap());
}

TEST(D3D12ResourceDrawIntegration, CopyPathsRemainExplicitlyUnsupported) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetMessage();
    }
    auto& device = *setup.Unwrap().device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    duct::rhi::BufferTextureCopyRegion region{};
    region.width = 4;
    region.height = 4;
    region.depth = 1;

    auto copyToTexture =
        device.CopyBufferToTexture(duct::rhi::BufferHandle{}, duct::rhi::TextureHandle{}, region);
    ExpectExplicitD3D12Unsupported("CopyBufferToTexture", copyToTexture);

    std::byte readbackBytes[16] = {};
    auto readResult =
        device.ReadBuffer(duct::rhi::BufferHandle{}, 0, std::span<std::byte>(readbackBytes));
    ExpectExplicitD3D12Unsupported("ReadBuffer", readResult);

    auto copyToBuffer =
        device.CopyTextureToBuffer(duct::rhi::TextureHandle{}, duct::rhi::BufferHandle{}, region);
    ExpectExplicitD3D12Unsupported("CopyTextureToBuffer", copyToBuffer);
}
