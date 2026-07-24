// Integration test: D3D12 clear color rendering.
// Requires a Win32 SDL window and a D3D12-capable adapter or WARP.

#include "engine/core/log/log.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "tests/shared/rendering/presentation_clear_frame.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <string>

namespace {

template <typename ResultT> void PrintResultError(const char* operation, const ResultT& result) {
    std::printf("[ERROR] %s failed: %.*s\n", operation,
                static_cast<int>(result.GetError().Message().size()),
                result.GetError().Message().data());
}

struct ClearFrameOutcome {
    testing::AssertionResult result;
    bool allowEnvironmentSkip = false;
};

[[nodiscard]] ClearFrameOutcome ClearFrame(duct::rhi::RHIDevice& device,
                                           duct::rhi::PresentationTargetHandle target,
                                           const duct::rhi::ClearColor& color, const char* label) {
    bool frameStarted = false;
    auto presentResult =
        duct::tests::rendering::SubmitPresentationClearFrame(device, target, color, &frameStarted);
    if (presentResult.IsErr()) {
        PrintResultError("SubmitPresentationClearFrame", presentResult);
        if (!frameStarted) {
            return {
                testing::AssertionFailure()
                    << "BeginFrame failed; window may be minimized or unavailable",
                true,
            };
        }
        return {
            testing::AssertionFailure() << presentResult.GetError().Message(),
        };
    }
    std::printf("[PASS] %s cleared.\n", label);
    return {testing::AssertionSuccess()};
}

} // namespace

TEST(D3D12ClearIntegration, ClearsMultipleFramesAndHandlesResize) {
    auto logResult = duct::log::Init();
    ASSERT_TRUE(logResult.IsOk()) << logResult.GetError().Message();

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
    windowDesc.surfaceIntent = duct::platform::WindowSurfaceIntent::NativeHandleOnly;

    auto windowResult = platform.CreateWindow(windowDesc);
    if (windowResult.IsErr()) {
        PrintResultError("Platform::CreateWindow", windowResult);
        (void)duct::log::Shutdown();
        GTEST_SKIP() << "Window creation failed.";
    }
    auto window = std::move(windowResult).Unwrap();

    duct::tests::rendering::RequiredValidationDiagnosticsGuard validationDiagnostics;
    duct::rhi::RHIConfig config;
    config.validationPolicy = duct::tests::rendering::kRequiredGpuValidationPolicy;
    config.enableDebugLabels = true;
    config.maxFramesInFlight = 2;
    config.preferredBackend = duct::rhi::Backend::D3D12;

    auto deviceResult = duct::rhi::CreateRHIDevice(config, window);
    if (deviceResult.IsErr()) {
        PrintResultError("CreateRHIDevice(D3D12)", deviceResult);
        (void)duct::log::Shutdown();
        FAIL() << "D3D12 device creation failed.";
    }
    auto created = std::move(deviceResult).Unwrap();
    auto device = std::move(created.device);
    const auto primaryTarget = created.primaryPresentationTarget;
    validationDiagnostics.Arm(*device, duct::rhi::Backend::D3D12);
    ASSERT_EQ(device->GetBackend(), duct::rhi::Backend::D3D12);
    const duct::rhi::RHIFeatureProfile& featureProfile = device->GetFeatureProfile();
    EXPECT_EQ(featureProfile.backend, duct::rhi::Backend::D3D12);
    EXPECT_EQ(featureProfile.maxPushConstantBytes, 128u);
    EXPECT_EQ(featureProfile.maxBindGroups, 8u);
    EXPECT_FALSE(featureProfile.supportsSeparateTextureSampler);
    EXPECT_TRUE(featureProfile.supportsCombinedImageSampler);

    auto targetInfo = device->GetPresentationTargetInfo(primaryTarget);
    ASSERT_TRUE(targetInfo.IsOk()) << targetInfo.GetError().Message();
    EXPECT_EQ(targetInfo.Unwrap().colorFormat, duct::rhi::Format::R8G8B8A8_SRGB)
        << "D3D12 presentation info must expose the actual sRGB render-target view format";

    auto frameResult = ClearFrame(*device, primaryTarget, {0.0f, 0.0f, 0.3f, 1.0f}, "Frame 1");
    if (!frameResult.result && frameResult.allowEnvironmentSkip) {
        (void)duct::log::Shutdown();
        GTEST_SKIP() << frameResult.result.message();
    }
    ASSERT_TRUE(frameResult.result) << frameResult.result.message();

    auto secondFrameResult =
        ClearFrame(*device, primaryTarget, {0.3f, 0.0f, 0.0f, 1.0f}, "Frame 2");
    ASSERT_TRUE(secondFrameResult.result) << secondFrameResult.result.message();

    auto resize = device->NotifyPresentationTargetExtentChanged(primaryTarget, 1024, 768);
    ASSERT_TRUE(resize.IsOk()) << resize.GetError().Message();
    auto resizeFrameResult =
        ClearFrame(*device, primaryTarget, {0.0f, 0.3f, 0.0f, 1.0f}, "Resize frame");
    ASSERT_TRUE(resizeFrameResult.result) << resizeFrameResult.result.message();

    device->WaitIdle();
    device.reset();
    (void)duct::log::Shutdown();
}
