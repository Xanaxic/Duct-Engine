#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <gtest/gtest.h>
#include <string_view>

namespace {

[[nodiscard]] auto MakeD3D12TestConfig() -> duct::rhi::RHIConfig {
    duct::rhi::RHIConfig config;
    config.validationPolicy = duct::rhi::RHIValidationPolicy::Disabled;
    config.preferredBackend = duct::rhi::Backend::D3D12;
    return config;
}

template <typename ResultT> void ExpectD3D12Unavailable(const ResultT& result) {
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::BackendFailure);

    const std::string_view message = result.GetError().Message();
    EXPECT_NE(message.find("D3D12"), std::string_view::npos);
#if defined(DUCT_RHI_D3D12_DISABLED)
    EXPECT_NE(message.find("disabled"), std::string_view::npos);
#elif defined(DUCT_RHI_D3D12_ADAPTER_QUERY_ENABLED)
#if defined(DUCT_RHI_D3D12_PRESENT_READY)
    EXPECT_NE(message.find("Window"), std::string_view::npos);
#else
    EXPECT_NE(message.find("present-ready"), std::string_view::npos);
#endif
#else
    EXPECT_NE(message.find("not implemented"), std::string_view::npos);
#endif
}

template <typename ResultT> void ExpectD3D12InvalidWindow(const ResultT& result) {
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);

    const std::string_view message = result.GetError().Message();
    EXPECT_TRUE(message.find("Window") != std::string_view::npos ||
                message.find("window") != std::string_view::npos ||
                message.find("HWND") != std::string_view::npos);
}

auto GetD3D12AdapterForCreationTest() -> duct::rhi::AdapterInfo {
#if defined(DUCT_RHI_D3D12_ADAPTER_QUERY_ENABLED)
    auto adaptersResult = duct::rhi::EnumerateAdapters(MakeD3D12TestConfig());
    if (adaptersResult.IsErr()) {
        ADD_FAILURE() << adaptersResult.GetError().Message();
        return {};
    }

    auto selectedResult = duct::rhi::SelectDefaultAdapter(adaptersResult.Unwrap());
    if (selectedResult.IsErr()) {
        ADD_FAILURE() << selectedResult.GetError().Message();
        return {};
    }
    return selectedResult.Unwrap();
#else
    duct::rhi::AdapterInfo fallback;
    fallback.backend = duct::rhi::Backend::D3D12;
    fallback.supportsRequiredFeatures = true;
    return fallback;
#endif
}

TEST(RhiDispatch, D3D12EnumerationMatchesCurrentBuildGate) {
#if defined(DUCT_RHI_D3D12_ADAPTER_QUERY_ENABLED)
    auto adaptersResult = duct::rhi::EnumerateAdapters(MakeD3D12TestConfig());
    if (adaptersResult.IsErr()) {
        FAIL() << adaptersResult.GetError().Message();
    }
    ASSERT_FALSE(adaptersResult.Unwrap().empty());
    for (const duct::rhi::AdapterInfo& adapter : adaptersResult.Unwrap()) {
        EXPECT_EQ(adapter.backend, duct::rhi::Backend::D3D12);
        EXPECT_TRUE(adapter.hasAdapterLuid);
        EXPECT_NE(adapter.name, "");
    }
#else
    ExpectD3D12Unavailable(duct::rhi::EnumerateAdapters(MakeD3D12TestConfig()));
#endif
}

TEST(RhiDispatch, D3D12PresentationQueryMatchesCurrentBuildGate) {
    const duct::platform::Window window;

#if defined(DUCT_RHI_D3D12_PRESENT_READY)
    ExpectD3D12InvalidWindow(
        duct::rhi::AdapterSupportsPresentation(GetD3D12AdapterForCreationTest(), window));
#elif defined(DUCT_RHI_D3D12_ADAPTER_QUERY_ENABLED)
    const duct::rhi::AdapterInfo adapter = GetD3D12AdapterForCreationTest();
    auto presentResult = duct::rhi::AdapterSupportsPresentation(adapter, window);
    if (presentResult.IsErr()) {
        FAIL() << presentResult.GetError().Message();
    }
    EXPECT_TRUE(presentResult.Unwrap());
#else
    ExpectD3D12Unavailable(
        duct::rhi::AdapterSupportsPresentation(GetD3D12AdapterForCreationTest(), window));
#endif
}

TEST(RhiDispatch, D3D12CanonicalCreateMatchesCurrentBuildGate) {
    const duct::rhi::RHIConfig config = MakeD3D12TestConfig();
    const duct::platform::Window window;

#if defined(DUCT_RHI_D3D12_PRESENT_READY)
    ExpectD3D12InvalidWindow(
        duct::rhi::CreateRHIDevice(config, GetD3D12AdapterForCreationTest(), window));
#else
    ExpectD3D12Unavailable(
        duct::rhi::CreateRHIDevice(config, GetD3D12AdapterForCreationTest(), window));
#endif
}

TEST(RhiDispatch, D3D12ConvenienceCreateMatchesCurrentBuildGate) {
    const duct::rhi::RHIConfig config = MakeD3D12TestConfig();
    const duct::platform::Window window;

#if defined(DUCT_RHI_D3D12_PRESENT_READY)
    ExpectD3D12InvalidWindow(duct::rhi::CreateRHIDevice(config, window));
#else
    ExpectD3D12Unavailable(duct::rhi::CreateRHIDevice(config, window));
#endif
}

} // namespace
