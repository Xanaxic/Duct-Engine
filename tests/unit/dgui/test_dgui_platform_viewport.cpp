#include "engine/ui/dgui/dgui_platform_viewport.h"

#include "engine/core/error/error_code.h"

#include <gtest/gtest.h>

#include <limits>

namespace {

TEST(DguiPlatformViewport, ValidatesNativeFreePrimaryAndAuxiliaryFacts) {
    const duct::dgui::DguiPlatformViewportInfo primary{
        .id = duct::dgui::DguiPlatformViewportId{1},
        .windowId = duct::platform::WindowId{0, 1},
        .kind = duct::dgui::DguiPlatformViewportKind::Primary,
        .logicalWidth = 2560,
        .logicalHeight = 1440,
        .dpiScale = 1.5F,
        .active = true,
        .focused = true,
    };
    EXPECT_TRUE(duct::dgui::ValidateDguiPlatformViewportInfo(primary).IsOk());

    auto auxiliary = primary;
    auxiliary.id = duct::dgui::DguiPlatformViewportId{2};
    auxiliary.windowId = duct::platform::WindowId{1, 1};
    auxiliary.kind = duct::dgui::DguiPlatformViewportKind::Auxiliary;
    auxiliary.focused = false;
    EXPECT_TRUE(duct::dgui::ValidateDguiPlatformViewportInfo(auxiliary).IsOk());
}

TEST(DguiPlatformViewport, RejectsInvalidIdentityExtentAndDpi) {
    duct::dgui::DguiPlatformViewportInfo info{
        .id = duct::dgui::DguiPlatformViewportId{1},
        .windowId = duct::platform::WindowId{0, 1},
        .kind = duct::dgui::DguiPlatformViewportKind::Primary,
        .logicalWidth = 1920,
        .logicalHeight = 1080,
        .dpiScale = 1.0F,
        .active = true,
        .focused = false,
    };

    info.id = {};
    auto invalidId = duct::dgui::ValidateDguiPlatformViewportInfo(info);
    ASSERT_TRUE(invalidId.IsErr());
    EXPECT_EQ(invalidId.GetError().Code(), duct::ErrorCode::InvalidData);

    info.id = duct::dgui::DguiPlatformViewportId{1};
    info.logicalWidth = 0;
    EXPECT_TRUE(duct::dgui::ValidateDguiPlatformViewportInfo(info).IsErr());

    info.logicalWidth = 1920;
    info.dpiScale = std::numeric_limits<float>::infinity();
    EXPECT_TRUE(duct::dgui::ValidateDguiPlatformViewportInfo(info).IsErr());
}

} // namespace
