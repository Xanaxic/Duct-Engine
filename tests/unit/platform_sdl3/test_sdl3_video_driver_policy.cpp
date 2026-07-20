#include "engine/platform/sdl3/video_driver_policy_sdl3_internal.h"

#include <gtest/gtest.h>

TEST(SdlVideoDriverPolicy, AutomaticLeavesBackendSelectionToSdl) {
    auto result = duct::platform::detail::ResolveSdlVideoDriverHint(
        duct::platform::WindowSystemPreference::Automatic);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(result.Unwrap().has_value());
}

TEST(SdlVideoDriverPolicy, WaylandPreferenceRetainsX11Fallback) {
    auto result = duct::platform::detail::ResolveSdlVideoDriverHint(
        duct::platform::WindowSystemPreference::PreferWayland);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    ASSERT_TRUE(result.Unwrap().has_value());
    EXPECT_EQ(*result.Unwrap(), "wayland,x11");
}

TEST(SdlVideoDriverPolicy, UnknownPreferenceFailsVisibly) {
    auto result = duct::platform::detail::ResolveSdlVideoDriverHint(
        static_cast<duct::platform::WindowSystemPreference>(255));

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(SdlVideoDriverPolicy, AbsoluteWindowPositionIsLimitedToSupportedDesktopBackends) {
    EXPECT_TRUE(duct::platform::detail::SdlVideoDriverSupportsAbsoluteWindowPosition("windows"));
    EXPECT_TRUE(duct::platform::detail::SdlVideoDriverSupportsAbsoluteWindowPosition("x11"));
    EXPECT_FALSE(duct::platform::detail::SdlVideoDriverSupportsAbsoluteWindowPosition("wayland"));
    EXPECT_FALSE(duct::platform::detail::SdlVideoDriverSupportsAbsoluteWindowPosition("dummy"));
    EXPECT_FALSE(duct::platform::detail::SdlVideoDriverSupportsAbsoluteWindowPosition(""));
}
