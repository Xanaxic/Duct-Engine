// Integration test: Vulkan creates a cube texture and uploads every face/mip through
// GpuRuntime. Environment absence skips; selected-adapter/device/resource/upload failures
// are engine failures.

#include "engine/core/log/log.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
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
                static_cast<int>(result.GetError().Message().size()),
                result.GetError().Message().data());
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

TEST(VulkanCubeTextureIntegration, CreatesCubeTextureAndUploadsFacesAndMips) {
    LogScope logScope;
    auto logResult = duct::log::Init();
    ASSERT_TRUE(logResult.IsOk()) << logResult.GetError().Message();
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

    duct::rhi::RHIConfig config;
    config.validationPolicy = duct::rhi::RHIValidationPolicy::Optional;
    config.enableDebugLabels = true;
    config.maxFramesInFlight = 2;
    config.preferredBackend = duct::rhi::Backend::Vulkan;

    auto adaptersResult = duct::rhi::EnumerateAdapters(config);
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
        ASSERT_TRUE(presentResult.IsOk()) << presentResult.GetError().Message();
        if (presentResult.Unwrap()) {
            presentCapableAdapters.push_back(adapter);
        }
    }

    if (presentCapableAdapters.empty()) {
        GTEST_SKIP() << "No present-capable Vulkan adapter found.";
    }

    auto selectedAdapterResult = duct::rhi::SelectDefaultAdapter(presentCapableAdapters);
    ASSERT_TRUE(selectedAdapterResult.IsOk()) << selectedAdapterResult.GetError().Message();

    auto deviceResult = duct::rhi::CreateRHIDevice(config, selectedAdapterResult.Unwrap(), window);
    ASSERT_TRUE(deviceResult.IsOk()) << deviceResult.GetError().Message();
    auto created = std::move(deviceResult).Unwrap();
    auto device = std::move(created.device);
    ASSERT_EQ(device->GetBackend(), duct::rhi::Backend::Vulkan);

    duct::rhi::TextureDesc cubeDesc{};
    cubeDesc.width = 4;
    cubeDesc.height = 4;
    cubeDesc.depth = 1;
    cubeDesc.mipLevels = 3;
    cubeDesc.arrayLayers = 6;
    cubeDesc.format = duct::rhi::Format::R16G16B16A16_SFloat;
    cubeDesc.dimension = duct::rhi::TextureDimension::TextureCube;
    cubeDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    cubeDesc.samples = 1;
    cubeDesc.debugName = "integration_env_cube";

    auto textureResult = device->CreateTexture(cubeDesc);
    ASSERT_TRUE(textureResult.IsOk()) << textureResult.GetError().Message();
    const duct::rhi::TextureHandle cubeTexture = textureResult.Unwrap();

    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
        duct::gpu_runtime::GpuRuntimeCreateDesc{.device = device.get()});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();

    bool uploadOk = true;
    std::string uploadError;
    for (std::uint32_t face = 0; face < 6u; ++face) {
        for (std::uint32_t mip = 0; mip < cubeDesc.mipLevels; ++mip) {
            const std::uint32_t extent = (std::max)(1u, cubeDesc.width >> mip);
            std::vector<std::byte> mipPixels(static_cast<std::size_t>(extent) * extent * 8u,
                                             std::byte{0});
            const std::byte fill{static_cast<unsigned char>(0x20u + face * 4u + mip)};
            std::fill(mipPixels.begin(), mipPixels.end(), fill);

            duct::gpu_runtime::GpuTextureUploadRequest upload{};
            upload.dst = cubeTexture;
            upload.mipLevel = mip;
            upload.arrayLayer = face;
            upload.width = extent;
            upload.height = extent;
            upload.rowPitch = 0;
            upload.format = duct::rhi::Format::R16G16B16A16_SFloat;
            upload.data = std::span<const std::byte>(mipPixels);

            auto uploadResult = gpuRuntime.UploadTexture2D(upload);
            if (uploadResult.IsErr()) {
                uploadOk = false;
                uploadError.assign(uploadResult.GetError().Message().begin(),
                                   uploadResult.GetError().Message().end());
                break;
            }
            auto consumeResult = gpuRuntime.ConsumeUpload(uploadResult.Unwrap());
            if (consumeResult.IsErr()) {
                uploadOk = false;
                uploadError.assign(consumeResult.GetError().Message().begin(),
                                   consumeResult.GetError().Message().end());
                break;
            }
        }
        if (!uploadOk) {
            break;
        }
    }

    device->WaitIdle();
    device->DestroyTexture(cubeTexture);

    ASSERT_TRUE(uploadOk) << uploadError;
}
