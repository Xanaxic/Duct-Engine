#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <gtest/gtest.h>
#include <string_view>

namespace {

template <typename ResultT>
void ExpectD3D12Unavailable(const ResultT& result) {
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);

    const std::string_view message = result.GetMessage();
    EXPECT_NE(message.find("D3D12"), std::string_view::npos);
#if defined(DUCT_RHI_D3D12_DISABLED)
    EXPECT_NE(message.find("disabled"), std::string_view::npos);
#else
    EXPECT_NE(message.find("not implemented"), std::string_view::npos);
#endif
}

auto MakeD3D12Adapter() -> duct::rhi::AdapterInfo {
    duct::rhi::AdapterInfo adapter;
    adapter.backend = duct::rhi::Backend::D3D12;
    adapter.supportsRequiredFeatures = true;
    return adapter;
}

TEST(RhiDispatch, D3D12EnumerationFailsExplicitlyUntilBackendIsAvailable) {
    ExpectD3D12Unavailable(duct::rhi::EnumerateAdapters(duct::rhi::Backend::D3D12));
}

TEST(RhiDispatch, D3D12PresentationQueryFailsExplicitlyUntilBackendIsAvailable) {
    const duct::platform::Window window;

    ExpectD3D12Unavailable(duct::rhi::AdapterSupportsPresentation(MakeD3D12Adapter(), window));
}

TEST(RhiDispatch, D3D12CanonicalCreateFailsExplicitlyUntilBackendIsAvailable) {
    const duct::rhi::RHIConfig config{.preferredBackend = duct::rhi::Backend::D3D12};
    const duct::platform::Window window;

    ExpectD3D12Unavailable(duct::rhi::CreateRHIDevice(config, MakeD3D12Adapter(), window));
}

TEST(RhiDispatch, D3D12ConvenienceCreateFailsExplicitlyUntilBackendIsAvailable) {
    const duct::rhi::RHIConfig config{.preferredBackend = duct::rhi::Backend::D3D12};
    const duct::platform::Window window;

    ExpectD3D12Unavailable(duct::rhi::CreateRHIDevice(config, window));
}

} // namespace
