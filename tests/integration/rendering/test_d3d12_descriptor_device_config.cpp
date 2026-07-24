#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/d3d12/d3d12_adapter.h"
#include "engine/rendering/d3d12/d3d12_device.h"
#include "engine/rendering/rhi/rhi_adapter.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"

#include <gtest/gtest.h>

#ifdef CreateWindow
#undef CreateWindow
#endif

#include <string>
#include <string_view>
#include <utility>

namespace {

using duct::ErrorCode;
using duct::Result;
using duct::rhi::RHIConfig;
using duct::rhi::RHIDescriptorHeapBudget;
using duct::rhi::d3d12::D3D12Device;

struct D3D12DeviceTestSetup {
    duct::platform::Platform platform;
    duct::platform::Window window;
    duct::rhi::AdapterInfo adapter;
};

[[nodiscard]] auto CreateD3D12DeviceTestSetup() -> Result<D3D12DeviceTestSetup> {
    RHIConfig config;
    config.validationPolicy = duct::tests::rendering::kRequiredGpuValidationPolicy;
    config.preferredBackend = duct::rhi::Backend::D3D12;
    auto adaptersResult = duct::rhi::d3d12::EnumerateAdapterInfos(config);
    if (adaptersResult.IsErr()) {
        return Result<D3D12DeviceTestSetup>::Err(std::move(adaptersResult).TakeError());
    }
    auto adapterResult = duct::rhi::SelectDefaultAdapter(adaptersResult.Unwrap());
    if (adapterResult.IsErr()) {
        return Result<D3D12DeviceTestSetup>::Err(std::move(adapterResult).TakeError());
    }

    auto platformResult = duct::platform::Platform::Create(duct::platform::PlatformInitDesc{
        .appName = "Duct Test - D3D12 Descriptor Config",
    });
    if (platformResult.IsErr()) {
        return Result<D3D12DeviceTestSetup>::Err(std::move(platformResult).TakeError());
    }
    duct::platform::Platform platform = std::move(platformResult).Unwrap();

    auto windowResult = platform.CreateWindow(duct::platform::WindowDesc{
        .title = "D3D12 Descriptor Config Test",
        .width = 64,
        .height = 64,
        .resizable = false,
        .highDpi = false,
        .surfaceIntent = duct::platform::WindowSurfaceIntent::NativeHandleOnly,
    });
    if (windowResult.IsErr()) {
        return Result<D3D12DeviceTestSetup>::Err(std::move(windowResult).TakeError());
    }

    return Result<D3D12DeviceTestSetup>::Ok(D3D12DeviceTestSetup{
        .platform = std::move(platform),
        .window = std::move(windowResult).Unwrap(),
        .adapter = adapterResult.Unwrap(),
    });
}

[[nodiscard]] auto MakeD3D12Config(RHIDescriptorHeapBudget descriptorHeapBudget) -> RHIConfig {
    RHIConfig config;
    config.validationPolicy = duct::tests::rendering::kRequiredGpuValidationPolicy;
    config.enableDebugLabels = true;
    config.preferredBackend = duct::rhi::Backend::D3D12;
    config.descriptorHeapBudget = descriptorHeapBudget;
    return config;
}

TEST(D3D12DescriptorDeviceConfig, CustomDescriptorHeapBudgetIsReportedByRhiDiagnostics) {
    auto setupResult = CreateD3D12DeviceTestSetup();
    if (setupResult.IsErr()) {
        GTEST_SKIP() << setupResult.GetError().Message();
    }
    D3D12DeviceTestSetup setup = std::move(setupResult).Unwrap();

    duct::tests::rendering::RequiredValidationDiagnosticsGuard validationDiagnostics;
    auto deviceResult = D3D12Device::Create(
        MakeD3D12Config(RHIDescriptorHeapBudget{.viewDescriptors = 3, .samplerDescriptors = 2}),
        setup.adapter, setup.window);
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetError().Message();
    }
    auto created = std::move(deviceResult).Unwrap();
    auto device = std::move(created.device);
    validationDiagnostics.Arm(*device, duct::rhi::Backend::D3D12);

    const auto diagnostics = device->CaptureDescriptorHeapDiagnostics();
    ASSERT_TRUE(diagnostics.supported);
    EXPECT_EQ(diagnostics.viewDescriptors.capacity, 3u);
    EXPECT_EQ(diagnostics.viewDescriptors.liveCount, 0u);
    EXPECT_EQ(diagnostics.viewDescriptors.highWaterMark, 0u);
    EXPECT_EQ(diagnostics.viewDescriptors.freeCount, 3u);
    EXPECT_EQ(diagnostics.samplerDescriptors.capacity, 2u);
    EXPECT_EQ(diagnostics.samplerDescriptors.freeCount, 2u);
}

TEST(D3D12DescriptorDeviceConfig, ZeroDescriptorHeapBudgetFailsDeviceCreation) {
    auto setupResult = CreateD3D12DeviceTestSetup();
    if (setupResult.IsErr()) {
        GTEST_SKIP() << setupResult.GetError().Message();
    }
    D3D12DeviceTestSetup setup = std::move(setupResult).Unwrap();

    duct::tests::rendering::RequiredValidationDiagnosticsGuard validationDiagnostics;
    auto controlDevice = D3D12Device::Create(
        MakeD3D12Config(RHIDescriptorHeapBudget{.viewDescriptors = 1, .samplerDescriptors = 1}),
        setup.adapter, setup.window);
    if (controlDevice.IsErr()) {
        GTEST_SKIP() << controlDevice.GetError().Message();
    }
    auto controlCreated = std::move(controlDevice).Unwrap();
    validationDiagnostics.Arm(*controlCreated.device, duct::rhi::Backend::D3D12);
    controlCreated.device.reset();

    auto zeroView = D3D12Device::Create(
        MakeD3D12Config(RHIDescriptorHeapBudget{.viewDescriptors = 0, .samplerDescriptors = 1}),
        setup.adapter, setup.window);
    ASSERT_TRUE(zeroView.IsErr());
    EXPECT_EQ(zeroView.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(zeroView.GetError().Message().find("viewDescriptors must be > 0"),
              std::string_view::npos);
}

} // namespace
