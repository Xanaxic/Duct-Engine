#include "engine/application/rendering_backend_selection.h"

#include <gtest/gtest.h>

TEST(RenderingBackendSelection, VulkanConfigSelectsVulkanWindowAndRhi) {
    auto result =
        duct::app::detail::ResolveRenderingBackendSelection(duct::config::RenderingBackend::Vulkan);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().windowSurfaceIntent,
              duct::platform::WindowSurfaceIntent::VulkanSurface);
    EXPECT_EQ(result.Unwrap().rhiBackend, duct::rhi::Backend::Vulkan);
}

TEST(RenderingBackendSelection, D3D12ConfigSelectsNativeWindowAndD3D12Rhi) {
    auto result =
        duct::app::detail::ResolveRenderingBackendSelection(duct::config::RenderingBackend::D3D12);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().windowSurfaceIntent,
              duct::platform::WindowSurfaceIntent::NativeHandleOnly);
    EXPECT_EQ(result.Unwrap().rhiBackend, duct::rhi::Backend::D3D12);
}

TEST(RenderingBackendSelection, UnknownConfigValueFailsClosed) {
    auto result = duct::app::detail::ResolveRenderingBackendSelection(
        static_cast<duct::config::RenderingBackend>(255));

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}
