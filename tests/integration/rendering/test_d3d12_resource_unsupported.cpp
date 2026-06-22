// Integration test: D3D12 clear-present device reports unsupported resource paths explicitly.
// This locks the current backend slice to honest errors until the resource/command path lands.

#include "engine/core/log/log.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <gtest/gtest.h>

#include <cctype>
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace {

template <typename ResultT> void PrintResultError(const char* operation, const ResultT& result) {
    std::printf("[ERROR] %s failed: %.*s\n", operation,
                static_cast<int>(result.GetMessage().size()), result.GetMessage().data());
}

[[nodiscard]] auto ContainsUnsupported(std::string_view message) -> bool {
    std::string lower;
    lower.reserve(message.size());
    for (const char ch : message) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return lower.find("unsupported") != std::string::npos ||
           lower.find("not implemented") != std::string::npos;
}

struct LogScope {
    ~LogScope() {
        if (active) {
            (void)duct::log::Shutdown();
        }
    }

    bool active = false;
};

} // namespace

TEST(D3D12ResourceUnsupportedIntegration, TextureAndCopyReturnUnsupportedErrors) {
    LogScope logScope;
    auto logResult = duct::log::Init();
    ASSERT_TRUE(logResult.IsOk()) << logResult.GetMessage();
    logScope.active = true;

    duct::platform::PlatformInitDesc platformDesc;
    platformDesc.appName = "Duct Test - D3D12 Unsupported Resources";

    auto platformResult = duct::platform::Platform::Create(platformDesc);
    if (platformResult.IsErr()) {
        PrintResultError("Platform::Create", platformResult);
        GTEST_SKIP() << "Platform initialization failed.";
    }
    auto platform = std::move(platformResult).Unwrap();

    duct::platform::WindowDesc windowDesc;
    windowDesc.title = "D3D12 Unsupported Resource Test";
    windowDesc.width = 320;
    windowDesc.height = 240;
    windowDesc.resizable = false;

    auto windowResult = platform.CreateWindow(windowDesc);
    if (windowResult.IsErr()) {
        PrintResultError("Platform::CreateWindow", windowResult);
        GTEST_SKIP() << "Window creation failed.";
    }
    auto window = std::move(windowResult).Unwrap();

    duct::rhi::RHIConfig config;
    config.enableValidation = false;
    config.enableDebugLabels = true;
    config.maxFramesInFlight = 2;
    config.preferredBackend = duct::rhi::Backend::D3D12;

    auto deviceResult = duct::rhi::CreateRHIDevice(config, window);
    if (deviceResult.IsErr()) {
        PrintResultError("CreateRHIDevice(D3D12)", deviceResult);
        GTEST_SKIP() << "D3D12 device creation failed.";
    }
    auto device = std::move(deviceResult).Unwrap();
    ASSERT_EQ(device->GetBackend(), duct::rhi::Backend::D3D12);

    duct::rhi::TextureDesc cubeDesc{};
    cubeDesc.width = 4;
    cubeDesc.height = 4;
    cubeDesc.depth = 1;
    cubeDesc.mipLevels = 1;
    cubeDesc.arrayLayers = 6;
    cubeDesc.format = duct::rhi::Format::R16G16B16A16_SFloat;
    cubeDesc.dimension = duct::rhi::TextureDimension::TextureCube;
    cubeDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    cubeDesc.samples = 1;
    cubeDesc.debugName = "d3d12_unsupported_cube";

    auto textureResult = device->CreateTexture(cubeDesc);
    ASSERT_TRUE(textureResult.IsErr());
    EXPECT_TRUE(ContainsUnsupported(textureResult.GetMessage())) << textureResult.GetMessage();

    duct::rhi::BufferTextureCopyRegion region{};
    region.width = 4;
    region.height = 4;
    region.depth = 1;

    auto copyResult =
        device->CopyBufferToTexture(duct::rhi::BufferHandle{}, duct::rhi::TextureHandle{}, region);
    ASSERT_TRUE(copyResult.IsErr());
    EXPECT_TRUE(ContainsUnsupported(copyResult.GetMessage())) << copyResult.GetMessage();

    std::byte readbackBytes[16] = {};
    auto readResult =
        device->ReadBuffer(duct::rhi::BufferHandle{}, 0, std::span<std::byte>(readbackBytes));
    ASSERT_TRUE(readResult.IsErr());
    EXPECT_TRUE(ContainsUnsupported(readResult.GetMessage())) << readResult.GetMessage();

    auto copyToBufferResult =
        device->CopyTextureToBuffer(duct::rhi::TextureHandle{}, duct::rhi::BufferHandle{}, region);
    ASSERT_TRUE(copyToBufferResult.IsErr());
    EXPECT_TRUE(ContainsUnsupported(copyToBufferResult.GetMessage()))
        << copyToBufferResult.GetMessage();

    device->WaitIdle();
}
