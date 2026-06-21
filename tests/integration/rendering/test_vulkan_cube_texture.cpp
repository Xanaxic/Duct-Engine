// Integration test: Vulkan creates a cube texture and uploads all faces through GPUResourceBridge.
// Environment absence skips; selected-adapter/device/resource/upload failures are engine failures.

#include "engine/core/log/log.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

template <typename ResultT> void PrintResultError(const char* operation, const ResultT& result) {
    std::printf("[ERROR] %s failed: %.*s\n", operation,
                static_cast<int>(result.GetMessage().size()), result.GetMessage().data());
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

TEST(VulkanCubeTextureIntegration, CreatesCubeTextureAndUploadsFaces) {
    LogScope logScope;
    auto logResult = duct::log::Init();
    ASSERT_TRUE(logResult.IsOk()) << logResult.GetMessage();
    logScope.active = true;

    duct::platform::PlatformInitDesc platformDesc;
    platformDesc.appName = "Duct Test - Vulkan Cube Texture";

    auto platformResult = duct::platform::Platform::Create(platformDesc);
    if (platformResult.IsErr()) {
        PrintResultError("Platform::Create", platformResult);
        GTEST_SKIP() << "Platform initialization failed.";
    }
    auto platform = std::move(platformResult).Unwrap();

    duct::platform::WindowDesc windowDesc;
    windowDesc.title = "Vulkan Cube Texture Test";
    windowDesc.width = 320;
    windowDesc.height = 240;
    windowDesc.resizable = false;

    auto windowResult = platform.CreateWindow(windowDesc);
    if (windowResult.IsErr()) {
        PrintResultError("Platform::CreateWindow", windowResult);
        GTEST_SKIP() << "Window creation failed.";
    }
    auto window = std::move(windowResult).Unwrap();

    auto adaptersResult = duct::rhi::EnumerateAdapters(duct::rhi::Backend::Vulkan);
    if (adaptersResult.IsErr()) {
        PrintResultError("EnumerateAdapters(Vulkan)", adaptersResult);
        GTEST_SKIP() << "Vulkan adapter enumeration failed.";
    }

    std::vector<duct::rhi::AdapterInfo> presentCapableAdapters;
    for (const duct::rhi::AdapterInfo& adapter : adaptersResult.Unwrap()) {
        if (!adapter.supportsRequiredFeatures) {
            continue;
        }

        auto presentResult = duct::rhi::AdapterSupportsPresentation(adapter, window);
        ASSERT_TRUE(presentResult.IsOk()) << presentResult.GetMessage();
        if (presentResult.Unwrap()) {
            presentCapableAdapters.push_back(adapter);
        }
    }

    if (presentCapableAdapters.empty()) {
        GTEST_SKIP() << "No present-capable Vulkan adapter found.";
    }

    auto selectedAdapterResult = duct::rhi::SelectDefaultAdapter(presentCapableAdapters);
    ASSERT_TRUE(selectedAdapterResult.IsOk()) << selectedAdapterResult.GetMessage();

    duct::rhi::RHIConfig config;
    config.enableValidation = true;
    config.enableDebugLabels = true;
    config.maxFramesInFlight = 2;
    config.preferredBackend = duct::rhi::Backend::Vulkan;

    auto deviceResult = duct::rhi::CreateRHIDevice(config, selectedAdapterResult.Unwrap(), window);
    ASSERT_TRUE(deviceResult.IsOk()) << deviceResult.GetMessage();
    auto device = std::move(deviceResult).Unwrap();
    ASSERT_EQ(device->GetBackend(), duct::rhi::Backend::Vulkan);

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
    cubeDesc.debugName = "integration_env_cube";

    auto textureResult = device->CreateTexture(cubeDesc);
    ASSERT_TRUE(textureResult.IsOk()) << textureResult.GetMessage();
    const duct::rhi::TextureHandle cubeTexture = textureResult.Unwrap();

    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(*device);
    ASSERT_TRUE(bridgeResult.IsOk()) << bridgeResult.GetMessage();
    auto bridge = std::move(bridgeResult).Unwrap();

    std::vector<std::byte> facePixels(4u * 4u * 8u, std::byte{0});
    bool uploadOk = true;
    std::string uploadError;
    for (std::uint32_t face = 0; face < 6u; ++face) {
        const std::byte fill{static_cast<unsigned char>(0x20u + face)};
        std::fill(facePixels.begin(), facePixels.end(), fill);

        duct::gpu::TextureUploadRequest upload{};
        upload.dst = cubeTexture;
        upload.mipLevel = 0;
        upload.arrayLayer = face;
        upload.width = 4;
        upload.height = 4;
        upload.rowPitch = 0;
        upload.format = duct::rhi::Format::R16G16B16A16_SFloat;
        upload.data = std::span<const std::byte>(facePixels);

        auto uploadResult = bridge->UploadTexture2D(upload);
        if (uploadResult.IsErr()) {
            uploadOk = false;
            uploadError.assign(uploadResult.GetMessage().begin(), uploadResult.GetMessage().end());
            break;
        }
    }

    device->WaitIdle();
    device->DestroyTexture(cubeTexture);

    ASSERT_TRUE(uploadOk) << uploadError;
}
