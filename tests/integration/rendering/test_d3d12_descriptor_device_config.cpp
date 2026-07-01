#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/d3d12/d3d12_adapter.h"
#include "engine/rendering/d3d12/d3d12_device.h"
#include "engine/rendering/rhi/rhi_adapter.h"
#include "engine/rendering/rhi/rhi_config.h"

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
    auto adaptersResult = duct::rhi::d3d12::EnumerateAdapterInfos();
    if (adaptersResult.IsErr()) {
        return Result<D3D12DeviceTestSetup>::Err(adaptersResult.GetError(),
                                                 std::string(adaptersResult.GetMessage()));
    }
    auto adapterResult = duct::rhi::SelectDefaultAdapter(adaptersResult.Unwrap());
    if (adapterResult.IsErr()) {
        return Result<D3D12DeviceTestSetup>::Err(adapterResult.GetError(),
                                                 std::string(adapterResult.GetMessage()));
    }

    auto platformResult = duct::platform::Platform::Create(duct::platform::PlatformInitDesc{
        .appName = "Duct Test - D3D12 Descriptor Config",
    });
    if (platformResult.IsErr()) {
        return Result<D3D12DeviceTestSetup>::Err(platformResult.GetError(),
                                                 std::string(platformResult.GetMessage()));
    }
    duct::platform::Platform platform = std::move(platformResult).Unwrap();

    auto windowResult = platform.CreateWindow(duct::platform::WindowDesc{
        .title = "D3D12 Descriptor Config Test",
        .width = 64,
        .height = 64,
        .resizable = false,
        .highDpi = false,
    });
    if (windowResult.IsErr()) {
        return Result<D3D12DeviceTestSetup>::Err(windowResult.GetError(),
                                                 std::string(windowResult.GetMessage()));
    }

    return Result<D3D12DeviceTestSetup>::Ok(D3D12DeviceTestSetup{
        .platform = std::move(platform),
        .window = std::move(windowResult).Unwrap(),
        .adapter = adapterResult.Unwrap(),
    });
}

[[nodiscard]] auto MakeD3D12Config(RHIDescriptorHeapBudget descriptorHeapBudget) -> RHIConfig {
    RHIConfig config;
    config.enableValidation = false;
    config.enableDebugLabels = false;
    config.preferredBackend = duct::rhi::Backend::D3D12;
    config.descriptorHeapBudget = descriptorHeapBudget;
    return config;
}

TEST(D3D12DescriptorDeviceConfig, CustomDescriptorHeapBudgetIsReportedByRhiDiagnostics) {
    auto setupResult = CreateD3D12DeviceTestSetup();
    if (setupResult.IsErr()) {
        GTEST_SKIP() << setupResult.GetMessage();
    }
    D3D12DeviceTestSetup setup = std::move(setupResult).Unwrap();

    auto deviceResult = D3D12Device::Create(
        MakeD3D12Config(RHIDescriptorHeapBudget{.viewDescriptors = 3, .samplerDescriptors = 2}),
        setup.adapter, setup.window);
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetMessage();
    }
    auto device = std::move(deviceResult).Unwrap();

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
        GTEST_SKIP() << setupResult.GetMessage();
    }
    D3D12DeviceTestSetup setup = std::move(setupResult).Unwrap();

    auto controlDevice = D3D12Device::Create(
        MakeD3D12Config(RHIDescriptorHeapBudget{.viewDescriptors = 1, .samplerDescriptors = 1}),
        setup.adapter, setup.window);
    if (controlDevice.IsErr()) {
        GTEST_SKIP() << controlDevice.GetMessage();
    }
    auto control = std::move(controlDevice).Unwrap();
    control.reset();

    auto zeroView = D3D12Device::Create(
        MakeD3D12Config(RHIDescriptorHeapBudget{.viewDescriptors = 0, .samplerDescriptors = 1}),
        setup.adapter, setup.window);
    ASSERT_TRUE(zeroView.IsErr());
    EXPECT_EQ(zeroView.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(zeroView.GetMessage().find("viewDescriptors must be > 0"), std::string_view::npos);
}

} // namespace
