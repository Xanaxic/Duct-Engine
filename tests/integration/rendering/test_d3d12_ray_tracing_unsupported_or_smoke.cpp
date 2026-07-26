#include "engine/core/error/error_code.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"

#include <gtest/gtest.h>

#ifdef CreateWindow
#undef CreateWindow
#endif

#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace {

template <typename ResultT> void PrintResultError(const char* operation, const ResultT& result) {
    std::printf("[ERROR] %s failed: %.*s\n", operation,
                static_cast<int>(result.GetError().Message().size()),
                result.GetError().Message().data());
}

struct LiveD3D12Device {
    duct::platform::Platform platform;
    duct::platform::Window window;
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validationDiagnostics;
    std::unique_ptr<duct::rhi::RHIDevice> device;
    duct::rhi::PresentationTargetHandle primaryPresentationTarget{};
};

[[nodiscard]] auto CreateLiveD3D12Device() -> duct::Result<LiveD3D12Device> {
    auto platformResult = duct::platform::Platform::Create(
        duct::platform::PlatformInitDesc{.appName = "Duct D3D12 Ray Tracing Unsupported Test"});
    if (platformResult.IsErr()) {
        return duct::Result<LiveD3D12Device>::Err(std::move(platformResult).TakeError());
    }
    auto platform = std::move(platformResult).Unwrap();

    auto windowResult = platform.CreateWindow(duct::platform::WindowDesc{
        .title = "Duct D3D12 Ray Tracing Unsupported Test",
        .width = 64,
        .height = 64,
        .vsync = duct::platform::VsyncMode::Off,
        .resizable = false,
        .highDpi = false,
        .surfaceIntent = duct::platform::WindowSurfaceIntent::NativeHandleOnly,
    });
    if (windowResult.IsErr()) {
        return duct::Result<LiveD3D12Device>::Err(std::move(windowResult).TakeError());
    }
    auto window = std::move(windowResult).Unwrap();

    duct::rhi::RHIConfig config{};
    config.preferredBackend = duct::rhi::Backend::D3D12;
    config.validationPolicy = duct::tests::rendering::kRequiredGpuValidationPolicy;
    config.enableDebugLabels = true;
    config.maxFramesInFlight = 1;

    auto deviceResult = duct::rhi::CreateRHIDevice(config, window);
    if (deviceResult.IsErr()) {
        return duct::Result<LiveD3D12Device>::Err(std::move(deviceResult).TakeError());
    }

    auto created = std::move(deviceResult).Unwrap();
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validationDiagnostics;
    validationDiagnostics.Arm(*created.device, duct::rhi::Backend::D3D12);
    return duct::Result<LiveD3D12Device>::Ok(LiveD3D12Device{
        .platform = std::move(platform),
        .window = std::move(window),
        .validationDiagnostics = std::move(validationDiagnostics),
        .device = std::move(created.device),
        .primaryPresentationTarget = created.primaryPresentationTarget,
    });
}

[[nodiscard]] auto MakeBottomLevelAccelerationStructureDesc()
    -> duct::rhi::AccelerationStructureDesc {
    return duct::rhi::AccelerationStructureDesc{
        .kind = duct::rhi::AccelerationStructureKind::BottomLevel,
        .sizeBytes = 4096,
        .buildFlags = duct::rhi::AccelerationStructureBuildFlags::PreferFastTrace,
        .memoryDomain = duct::rhi::GpuMemoryDomain::AccelerationStructure,
        .debugName = "d3d12 unsupported bottom-level acceleration structure",
    };
}

} // namespace

TEST(D3D12RayTracingUnsupportedOrSmoke,
     AccelerationStructureCreationReturnsActionableUnsupportedDiagnostic) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    LiveD3D12Device live = std::move(setup).Unwrap();
    auto& device = *live.device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    const duct::rhi::AccelerationStructureDesc desc = MakeBottomLevelAccelerationStructureDesc();
    ASSERT_TRUE(duct::rhi::Validate(desc).IsOk());

    const duct::rhi::RHIFeatureProfile& profile = device.GetFeatureProfile();
    SCOPED_TRACE(::testing::Message()
                 << "supportsAccelerationStructures="
                 << (profile.supportsAccelerationStructures ? "true" : "false"));

    auto accelerationStructure = device.CreateAccelerationStructure(desc);
    ASSERT_TRUE(accelerationStructure.IsErr());
    EXPECT_EQ(accelerationStructure.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string_view(accelerationStructure.GetError().Message())
                  .find("native acceleration-structure allocation"),
              std::string_view::npos);
    EXPECT_NE(
        std::string_view(accelerationStructure.GetError().Message()).find("DXR build ownership"),
        std::string_view::npos);
    EXPECT_EQ(std::string_view(accelerationStructure.GetError().Message()).find("Common"),
              std::string_view::npos);
}
