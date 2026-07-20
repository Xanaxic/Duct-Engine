#include "engine/platform/sdl3/window_surface_policy_sdl3_internal.h"

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

namespace {

class SdlWindowSurfacePolicyTest : public ::testing::Test {
  protected:
    void SetUp() override {
        properties_ = SDL_CreateProperties();
        ASSERT_NE(properties_, 0U) << SDL_GetError();
    }

    void TearDown() override {
        if (properties_ != 0) {
            SDL_DestroyProperties(properties_);
        }
    }

    SDL_PropertiesID properties_ = 0;
};

} // namespace

TEST_F(SdlWindowSurfacePolicyTest, NativeHandleOnlyLeavesVulkanPropertyAbsent) {
    ASSERT_FALSE(SDL_HasProperty(properties_, SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN));
    auto result = duct::platform::detail::ApplySdlWindowSurfaceIntent(
        properties_, duct::platform::WindowSurfaceIntent::NativeHandleOnly);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(SDL_HasProperty(properties_, SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN));
}

TEST_F(SdlWindowSurfacePolicyTest, VulkanSurfaceDeclaresVulkanProperty) {
    auto result = duct::platform::detail::ApplySdlWindowSurfaceIntent(
        properties_, duct::platform::WindowSurfaceIntent::VulkanSurface);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    ASSERT_TRUE(SDL_HasProperty(properties_, SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN));
    EXPECT_TRUE(SDL_GetBooleanProperty(properties_, SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN, false));
}

TEST_F(SdlWindowSurfacePolicyTest, UnknownIntentFailsClosedWithoutDeclaringVulkan) {
    auto result = duct::platform::detail::ApplySdlWindowSurfaceIntent(
        properties_, static_cast<duct::platform::WindowSurfaceIntent>(255));

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_FALSE(SDL_HasProperty(properties_, SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN));
}

TEST(SdlWindowSurfacePolicy, InvalidPropertySetFailsExplicitly) {
    auto result = duct::platform::detail::ApplySdlWindowSurfaceIntent(
        0, duct::platform::WindowSurfaceIntent::NativeHandleOnly);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}
