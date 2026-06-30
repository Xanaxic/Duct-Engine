// Integration test: D3D12 clear color rendering.
// Requires a Win32 SDL window and a D3D12-capable adapter or WARP.

#include "engine/core/log/log.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_swapchain.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <string>

namespace {

template <typename ResultT> void PrintResultError(const char* operation, const ResultT& result) {
    std::printf("[ERROR] %s failed: %.*s\n", operation,
                static_cast<int>(result.GetMessage().size()), result.GetMessage().data());
}

struct ClearFrameOutcome {
    testing::AssertionResult result;
    bool allowEnvironmentSkip = false;
};

[[nodiscard]] ClearFrameOutcome ClearFrame(duct::rhi::RHIDevice& device,
                                           const duct::rhi::ClearColor& color, const char* label) {
    auto beginResult = device.BeginFrame();
    if (beginResult.IsErr()) {
        PrintResultError("BeginFrame", beginResult);
        return {
            testing::AssertionFailure()
                << "BeginFrame failed; window may be minimized or unavailable",
            true,
        };
    }

    auto frameContext = device.GetFrameResourceContext();
    if (frameContext.IsErr()) {
        return {testing::AssertionFailure() << frameContext.GetMessage()};
    }
    if (frameContext.Unwrap().framesInFlight == 0u) {
        return {testing::AssertionFailure() << "D3D12 frame context reported zero frame slots"};
    }

    auto presentResult = device.ClearAndPresent(color);
    if (presentResult.IsErr()) {
        PrintResultError("ClearAndPresent", presentResult);
        return {testing::AssertionFailure() << presentResult.GetMessage()};
    }
    std::printf("[PASS] %s cleared.\n", label);
    return {testing::AssertionSuccess()};
}

} // namespace

TEST(D3D12ClearIntegration, ClearsMultipleFramesAndHandlesResize) {
    auto logResult = duct::log::Init();
    ASSERT_TRUE(logResult.IsOk()) << logResult.GetMessage();

    duct::platform::PlatformInitDesc platformDesc;
    platformDesc.appName = "Duct Test - D3D12 Clear";

    auto platformResult = duct::platform::Platform::Create(platformDesc);
    if (platformResult.IsErr()) {
        PrintResultError("Platform::Create", platformResult);
        (void)duct::log::Shutdown();
        GTEST_SKIP() << "Platform initialization failed.";
    }
    auto platform = std::move(platformResult).Unwrap();

    duct::platform::WindowDesc windowDesc;
    windowDesc.title = "D3D12 Clear Test";
    windowDesc.width = 800;
    windowDesc.height = 600;
    windowDesc.resizable = true;

    auto windowResult = platform.CreateWindow(windowDesc);
    if (windowResult.IsErr()) {
        PrintResultError("Platform::CreateWindow", windowResult);
        (void)duct::log::Shutdown();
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
        (void)duct::log::Shutdown();
        FAIL() << "D3D12 device creation failed.";
    }
    auto device = std::move(deviceResult).Unwrap();
    ASSERT_EQ(device->GetBackend(), duct::rhi::Backend::D3D12);
    const duct::rhi::RHIFeatureProfile& featureProfile = device->GetFeatureProfile();
    EXPECT_EQ(featureProfile.backend, duct::rhi::Backend::D3D12);
    EXPECT_EQ(featureProfile.maxPushConstantBytes, 128u);
    EXPECT_EQ(featureProfile.maxBindGroups, 8u);
    EXPECT_FALSE(featureProfile.supportsSeparateTextureSampler);
    EXPECT_TRUE(featureProfile.supportsCombinedImageSampler);

    auto swapchainResult = device->GetSwapchain();
    ASSERT_TRUE(swapchainResult.IsOk()) << swapchainResult.GetMessage();
    const duct::rhi::RHISwapchain& swapchain = swapchainResult.Unwrap().get();
    EXPECT_GE(swapchain.GetImageCount(), 2u);
    EXPECT_EQ(swapchain.GetFormat(), duct::rhi::Format::R8G8B8A8_UNorm);

    auto frameResult = ClearFrame(*device, {0.0f, 0.0f, 0.3f, 1.0f}, "Frame 1");
    if (!frameResult.result && frameResult.allowEnvironmentSkip) {
        (void)duct::log::Shutdown();
        GTEST_SKIP() << frameResult.result.message();
    }
    ASSERT_TRUE(frameResult.result) << frameResult.result.message();

    auto secondFrameResult = ClearFrame(*device, {0.3f, 0.0f, 0.0f, 1.0f}, "Frame 2");
    ASSERT_TRUE(secondFrameResult.result) << secondFrameResult.result.message();

    device->OnFramebufferResize(1024, 768);
    auto resizeFrameResult = ClearFrame(*device, {0.0f, 0.3f, 0.0f, 1.0f}, "Resize frame");
    ASSERT_TRUE(resizeFrameResult.result) << resizeFrameResult.result.message();

    device->WaitIdle();
    device.reset();
    (void)duct::log::Shutdown();
}
