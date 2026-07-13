#include "engine/rendering/d3d12/d3d12_adapter.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <gtest/gtest.h>

#include <utility>

namespace {

TEST(D3D12Adapter, ResolvesSelectedAdapterWithMatchingInfo) {
    auto adaptersResult = duct::rhi::d3d12::EnumerateAdapterInfos();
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
    auto adaptersResult = duct::rhi::d3d12::EnumerateAdapterInfos();
    ASSERT_TRUE(adaptersResult.IsOk()) << adaptersResult.GetError().Message();

    auto selectedResult = duct::rhi::SelectDefaultAdapter(adaptersResult.Unwrap());
    ASSERT_TRUE(selectedResult.IsOk()) << selectedResult.GetError().Message();
    const duct::rhi::AdapterInfo selected = selectedResult.Unwrap();

    auto presentResult = duct::rhi::d3d12::AdapterSupportsPresentation(selected);
    ASSERT_TRUE(presentResult.IsOk()) << presentResult.GetError().Message();
    EXPECT_EQ(presentResult.Unwrap(), selected.supportsRequiredFeatures);
}

} // namespace
