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

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using duct::ErrorCode;
using duct::Result;
using duct::rhi::Config;
using duct::rhi::DescriptorHeapBudget;
using duct::rhi::d3d12::Device;

struct D3D12DeviceTestSetup {
    duct::platform::Platform platform;
    duct::platform::Window window;
    duct::rhi::AdapterInfo adapter;
};

[[nodiscard]] auto CreateD3D12DeviceTestSetup() -> Result<D3D12DeviceTestSetup> {
    Config config;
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

    auto platformResult = duct::platform::Platform::Create(duct::platform::InitDesc{
        .appName = "Duct Test - D3D12 Descriptor Config",
    });
    if (platformResult.IsErr()) {
        return Result<D3D12DeviceTestSetup>::Err(std::move(platformResult).TakeError());
    }
    duct::platform::Platform platform = std::move(platformResult).Unwrap();

    return platform
        .CreateWindow(duct::platform::WindowDesc{
            .title = "D3D12 Descriptor Config Test",
            .width = 64,
            .height = 64,
            .resizable = false,
            .highDpi = false,
            .surfaceIntent = duct::platform::WindowSurfaceIntent::NativeHandleOnly,
        })
        .Map([&](auto window) {
            return D3D12DeviceTestSetup{
                .platform = std::move(platform),
                .window = std::move(window),
                .adapter = adapterResult.Unwrap(),
            };
        });
}

[[nodiscard]] auto MakeD3D12Config(DescriptorHeapBudget descriptorHeapBudget) -> Config {
    Config config;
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
    auto deviceResult = Device::Create(
        MakeD3D12Config(DescriptorHeapBudget{.viewDescriptors = 3, .samplerDescriptors = 2}),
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
    auto controlDevice = Device::Create(
        MakeD3D12Config(DescriptorHeapBudget{.viewDescriptors = 1, .samplerDescriptors = 1}),
        setup.adapter, setup.window);
    if (controlDevice.IsErr()) {
        GTEST_SKIP() << controlDevice.GetError().Message();
    }
    auto controlCreated = std::move(controlDevice).Unwrap();
    validationDiagnostics.Arm(*controlCreated.device, duct::rhi::Backend::D3D12);
    controlCreated.device.reset();

    auto zeroView = Device::Create(
        MakeD3D12Config(DescriptorHeapBudget{.viewDescriptors = 0, .samplerDescriptors = 1}),
        setup.adapter, setup.window);
    ASSERT_TRUE(zeroView.IsErr());
    EXPECT_EQ(zeroView.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(zeroView.GetError().Message().find("viewDescriptors must be > 0"),
              std::string_view::npos);
}

TEST(D3D12DescriptorDeviceConfig, EqualSamplerStatesShareArrayDescriptorsAcrossBindGroups) {
    using namespace duct::rhi;
    auto setupResult = CreateD3D12DeviceTestSetup();
    ASSERT_TRUE(setupResult.IsOk()) << setupResult.GetError().Message();
    auto setup = std::move(setupResult).Unwrap();
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    auto created =
        Device::Create(MakeD3D12Config({.viewDescriptors = 128, .samplerDescriptors = 2}),
                       setup.adapter, setup.window);
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto device = std::move(created).Unwrap().device;
    validation.Arm(*device, Backend::D3D12);
    const auto texture = device->CreateTexture({.width = 1,
                                                .height = 1,
                                                .format = Format::R8G8B8A8_UNorm,
                                                .usage = TextureUsage::Sampled});
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
    const std::array entries{
        BindGroupLayoutEntry{0, BindingType::CombinedImageSampler, ShaderStageMask::Fragment, 2}};
    const auto layout = device->CreateBindGroupLayout({.bindings = entries});
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    SamplerDesc state;
    state.maxLod = 1;
    state.debugName = "sampler state a";
    const auto first = device->CreateSampler(state);
    state.debugName = "same state with another owner";
    const auto equal = device->CreateSampler(state);
    state.maxLod = 2;
    const auto different = device->CreateSampler(state);
    ASSERT_TRUE(first.IsOk());
    ASSERT_TRUE(equal.IsOk());
    ASSERT_TRUE(different.IsOk());
    std::vector<BindGroupHandle> groups;
    for (std::uint32_t index = 0; index < 64; ++index) {
        SCOPED_TRACE(index);
        const auto group = device->AllocateBindGroup(layout.Unwrap());
        ASSERT_TRUE(group.IsOk()) << group.GetError().Message();
        groups.push_back(group.Unwrap());
        const std::array writes{
            BindGroupWrite{
                .bindGroup = group.Unwrap(),
                .binding = 0,
                .arrayElement = 0,
                .type = BindingType::CombinedImageSampler,
                .image = {texture.Unwrap(), index % 2 ? first.Unwrap() : equal.Unwrap()}},
            BindGroupWrite{.bindGroup = group.Unwrap(),
                           .binding = 0,
                           .arrayElement = 1,
                           .type = BindingType::CombinedImageSampler,
                           .image = {texture.Unwrap(), different.Unwrap()}}};
        const auto updated = device->UpdateBindGroup(writes);
        ASSERT_TRUE(updated.IsOk()) << updated.GetError().Message();
        EXPECT_EQ(device->CaptureDescriptorHeapDiagnostics().samplerDescriptors.liveCount, 2U);
    }
    for (auto group : groups)
        device->FreeBindGroup(group);
    EXPECT_EQ(device->CaptureDescriptorHeapDiagnostics().samplerDescriptors.freeCount, 2U);
    device->DestroySampler(different.Unwrap());
    device->DestroySampler(equal.Unwrap());
    device->DestroySampler(first.Unwrap());
    device->DestroyBindGroupLayout(layout.Unwrap());
    device->DestroyTexture(texture.Unwrap());
}

} // namespace
