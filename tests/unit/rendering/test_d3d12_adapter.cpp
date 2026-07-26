#include "engine/rendering/d3d12/d3d12_adapter.h"
#include "engine/rendering/d3d12/d3d12_validation_diagnostics.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <gtest/gtest.h>

#include <string>
#include <utility>

namespace {

[[nodiscard]] auto MakeD3D12AdapterTestConfig() -> duct::rhi::RHIConfig {
    duct::rhi::RHIConfig config;
    config.validationPolicy = duct::rhi::RHIValidationPolicy::Disabled;
    config.preferredBackend = duct::rhi::Backend::D3D12;
    return config;
}

TEST(D3D12Adapter, ResolvesSelectedAdapterWithMatchingInfo) {
    auto adaptersResult = duct::rhi::d3d12::EnumerateAdapterInfos(MakeD3D12AdapterTestConfig());
    ASSERT_TRUE(adaptersResult.IsOk()) << adaptersResult.GetError().Message();

    auto selectedResult = duct::rhi::SelectDefaultAdapter(adaptersResult.Unwrap());
    ASSERT_TRUE(selectedResult.IsOk()) << selectedResult.GetError().Message();
    const duct::rhi::AdapterInfo selected = selectedResult.Unwrap();

    auto resolvedResult = duct::rhi::d3d12::FindAdapterWithInfo(selected);
    ASSERT_TRUE(resolvedResult.IsOk()) << resolvedResult.GetError().Message();
    const duct::rhi::d3d12::ResolvedD3D12Adapter resolved = std::move(resolvedResult).Unwrap();

    ASSERT_NE(resolved.adapter.Get(), nullptr);
    EXPECT_EQ(resolved.info.backend, duct::rhi::Backend::D3D12);
    EXPECT_EQ(resolved.info.adapterLuid, selected.adapterLuid);
    EXPECT_EQ(resolved.info.hasAdapterLuid, selected.hasAdapterLuid);
    EXPECT_EQ(resolved.info.supportsRequiredFeatures, selected.supportsRequiredFeatures);
}

TEST(D3D12Adapter, PresentationQueryUsesResolvedSelectedAdapterCapability) {
    auto adaptersResult = duct::rhi::d3d12::EnumerateAdapterInfos(MakeD3D12AdapterTestConfig());
    ASSERT_TRUE(adaptersResult.IsOk()) << adaptersResult.GetError().Message();

    auto selectedResult = duct::rhi::SelectDefaultAdapter(adaptersResult.Unwrap());
    ASSERT_TRUE(selectedResult.IsOk()) << selectedResult.GetError().Message();
    const duct::rhi::AdapterInfo selected = selectedResult.Unwrap();

    auto presentResult = duct::rhi::d3d12::AdapterSupportsPresentation(selected);
    ASSERT_TRUE(presentResult.IsOk()) << presentResult.GetError().Message();
    EXPECT_EQ(presentResult.Unwrap(), selected.supportsRequiredFeatures);
}

TEST(D3D12Adapter, RejectsValidationPolicyChangesAfterFirstDeviceProbe) {
    const duct::rhi::RHIConfig initialConfig = MakeD3D12AdapterTestConfig();
    auto adaptersResult = duct::rhi::d3d12::EnumerateAdapterInfos(initialConfig);
    ASSERT_TRUE(adaptersResult.IsOk()) << adaptersResult.GetError().Message();

    auto repeated = duct::rhi::d3d12::ConfigureD3D12PreDeviceDiagnostics(initialConfig);
    ASSERT_TRUE(repeated.IsOk()) << repeated.GetError().Message();

    duct::rhi::RHIConfig conflictingConfig = initialConfig;
    conflictingConfig.validationPolicy = duct::rhi::RHIValidationPolicy::Required;
    auto conflicting = duct::rhi::d3d12::ConfigureD3D12PreDeviceDiagnostics(conflictingConfig);
    ASSERT_TRUE(conflicting.IsErr());
    EXPECT_EQ(conflicting.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_NE(conflicting.GetError().Message().find("cannot change"), std::string::npos);
}

} // namespace
