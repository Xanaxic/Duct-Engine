#include "engine/platform/sdl3/display_snapshot_sdl3_internal.h"
#include "engine/platform/sdl3/multi_window_capabilities_sdl3_internal.h"

#include <array>
#include <limits>
#include <utility>

#include <gtest/gtest.h>

namespace {

using duct::platform::detail::BuildSdlDisplaySnapshots;
using duct::platform::detail::ResolveSdlMultiWindowCapabilities;
using duct::platform::detail::SdlDisplaySnapshotInput;

TEST(SdlDisplaySnapshot, BuildsOwnedLogicalTopologyWithFractionalDpiAndNegativeCoordinates) {
    constexpr std::array<SdlDisplaySnapshotInput, 3> kInputs{{
        {
            .id = 11U,
            .boundsX = -1920,
            .boundsY = 0,
            .boundsWidth = 1920,
            .boundsHeight = 1080,
            .usableX = -1920,
            .usableY = 0,
            .usableWidth = 1920,
            .usableHeight = 1040,
            .dpiScale = 1.0F,
        },
        {
            .id = 22U,
            .boundsX = 0,
            .boundsY = 0,
            .boundsWidth = 2560,
            .boundsHeight = 1440,
            .usableX = 0,
            .usableY = 40,
            .usableWidth = 2560,
            .usableHeight = 1400,
            .dpiScale = 1.5F,
        },
        {
            .id = 33U,
            .boundsX = 2560,
            .boundsY = -320,
            .boundsWidth = 3840,
            .boundsHeight = 2160,
            .usableX = 2560,
            .usableY = -320,
            .usableWidth = 3840,
            .usableHeight = 2080,
            .dpiScale = 2.0F,
        },
    }};

    auto result = BuildSdlDisplaySnapshots(kInputs, 22U);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto displays = std::move(result).Unwrap();
    ASSERT_EQ(displays.size(), kInputs.size());

    EXPECT_EQ(displays[0].id.value, 11U);
    EXPECT_EQ(displays[0].bounds.x, -1920);
    EXPECT_EQ(displays[0].bounds.width, 1920U);
    EXPECT_EQ(displays[0].dpiScale, 1.0F);
    EXPECT_FALSE(displays[0].primary);

    EXPECT_EQ(displays[1].usableBounds.y, 40);
    EXPECT_EQ(displays[1].usableBounds.height, 1400U);
    EXPECT_EQ(displays[1].dpiScale, 1.5F);
    EXPECT_TRUE(displays[1].primary);

    EXPECT_EQ(displays[2].bounds.y, -320);
    EXPECT_EQ(displays[2].dpiScale, 2.0F);
    EXPECT_FALSE(displays[2].primary);
}

TEST(SdlDisplaySnapshot, RejectsInvalidOrAmbiguousTopology) {
    constexpr std::array<SdlDisplaySnapshotInput, 1> kValid{{{
        .id = 1U,
        .boundsWidth = 1920,
        .boundsHeight = 1080,
        .usableWidth = 1920,
        .usableHeight = 1040,
        .dpiScale = 1.0F,
    }}};
    const std::array<SdlDisplaySnapshotInput, 0> empty{};
    EXPECT_TRUE(BuildSdlDisplaySnapshots(empty, 1U).IsErr());
    EXPECT_TRUE(BuildSdlDisplaySnapshots(kValid, 0U).IsErr());
    EXPECT_TRUE(BuildSdlDisplaySnapshots(kValid, 2U).IsErr());

    auto invalidId = kValid;
    invalidId[0].id = 0U;
    EXPECT_TRUE(BuildSdlDisplaySnapshots(invalidId, 1U).IsErr());

    auto invalidBounds = kValid;
    invalidBounds[0].boundsWidth = 0;
    EXPECT_TRUE(BuildSdlDisplaySnapshots(invalidBounds, 1U).IsErr());

    auto invalidUsableBounds = kValid;
    invalidUsableBounds[0].usableHeight = -1;
    EXPECT_TRUE(BuildSdlDisplaySnapshots(invalidUsableBounds, 1U).IsErr());

    auto invalidScale = kValid;
    invalidScale[0].dpiScale = std::numeric_limits<float>::infinity();
    EXPECT_TRUE(BuildSdlDisplaySnapshots(invalidScale, 1U).IsErr());

    std::array<SdlDisplaySnapshotInput, 2> duplicate{kValid[0], kValid[0]};
    EXPECT_TRUE(BuildSdlDisplaySnapshots(duplicate, 1U).IsErr());
}

TEST(SdlMultiWindowCapabilities, WindowsAdvertisesOnlyClosedPlatformOperations) {
    const auto capabilities = ResolveSdlMultiWindowCapabilities("windows");
    EXPECT_TRUE(capabilities.topLevelWindows);
    EXPECT_TRUE(capabilities.absoluteWindowPosition);
    EXPECT_TRUE(capabilities.globalMousePosition);
    EXPECT_TRUE(capabilities.hoveredWindowIdentity);
    EXPECT_TRUE(capabilities.crossWindowPointerCapture);
    EXPECT_TRUE(capabilities.pointerInputPassthrough);
    EXPECT_TRUE(capabilities.perWindowDpi);
    EXPECT_TRUE(capabilities.utilityWindows);
    EXPECT_TRUE(capabilities.parentWindows);
    EXPECT_TRUE(capabilities.borderlessWindows);
}

TEST(SdlMultiWindowCapabilities, LinuxDriversFailClosedWhereCompositorContractsDiffer) {
    const auto x11 = ResolveSdlMultiWindowCapabilities("x11");
    EXPECT_TRUE(x11.topLevelWindows);
    EXPECT_TRUE(x11.absoluteWindowPosition);
    EXPECT_FALSE(x11.globalMousePosition);
    EXPECT_FALSE(x11.hoveredWindowIdentity);
    EXPECT_FALSE(x11.crossWindowPointerCapture);
    EXPECT_FALSE(x11.pointerInputPassthrough);
    EXPECT_TRUE(x11.perWindowDpi);
    EXPECT_TRUE(x11.utilityWindows);
    EXPECT_TRUE(x11.parentWindows);
    EXPECT_TRUE(x11.borderlessWindows);

    const auto wayland = ResolveSdlMultiWindowCapabilities("wayland");
    EXPECT_TRUE(wayland.topLevelWindows);
    EXPECT_FALSE(wayland.absoluteWindowPosition);
    EXPECT_FALSE(wayland.globalMousePosition);
    EXPECT_FALSE(wayland.hoveredWindowIdentity);
    EXPECT_FALSE(wayland.crossWindowPointerCapture);
    EXPECT_FALSE(wayland.pointerInputPassthrough);
    EXPECT_TRUE(wayland.perWindowDpi);
    EXPECT_FALSE(wayland.utilityWindows);
    EXPECT_TRUE(wayland.parentWindows);
    EXPECT_TRUE(wayland.borderlessWindows);
}

TEST(SdlMultiWindowCapabilities, UnknownDriverAdvertisesNothing) {
    const auto capabilities = ResolveSdlMultiWindowCapabilities("dummy");
    EXPECT_EQ(capabilities, duct::platform::MultiWindowCapabilities{});
}

} // namespace
