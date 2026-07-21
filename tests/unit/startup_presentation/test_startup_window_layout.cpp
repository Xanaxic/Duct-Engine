#include "engine/platform/startup_presentation/startup_window_layout.h"

#include "startup_window_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>

namespace {

using duct::ErrorCode;
using duct::startup_presentation::PixelSize;
using duct::startup_presentation::StartupImageVariant;
using duct::startup_presentation::detail::ResolveStartupClientHitRegion;
using duct::startup_presentation::detail::ResolveStartupMovedLayout;
using duct::startup_presentation::detail::ResolveStartupPhysicalLayout;
using duct::startup_presentation::detail::StartupClientHitRegion;
using duct::startup_presentation::detail::StartupMonitorWorkArea;
using duct::startup_presentation::detail::StartupMovedLayoutAction;
using duct::startup_presentation::detail::StartupPhysicalRect;
using duct::startup_presentation::detail::TransformStartupDipRect;
using duct::startup_presentation::test::FixturePath;
using duct::startup_presentation::test::MakeValidSpec;

struct SizingFixture final {
    StartupMonitorWorkArea workArea;
    std::uint32_t dpi;
    std::uint32_t expectedQ;
    PixelSize expectedClient;
    std::uint16_t expectedTier;
};

TEST(StartupWindowLayout, ResolvesRequiredSizingFixturesWithoutAspectDrift) {
    constexpr std::array fixtures = {
        SizingFixture{{0, 0, 1366, 768}, 96, 50, {800, 450}, 100},
        SizingFixture{{0, 0, 1920, 1080}, 96, 50, {800, 450}, 100},
        SizingFixture{{0, 0, 3840, 2160}, 96, 50, {800, 450}, 100},
        SizingFixture{{0, 0, 1920, 1080}, 144, 75, {1200, 675}, 200},
        SizingFixture{{0, 0, 1920, 1080}, 192, 84, {1344, 756}, 200},
        SizingFixture{{0, 0, 3840, 2160}, 288, 150, {2400, 1350}, 400},
        SizingFixture{{0, 0, 1280, 720}, 192, 56, {896, 504}, 200},
    };

    const auto spec = MakeValidSpec();
    for (const SizingFixture& fixture : fixtures) {
        auto resolved = ResolveStartupPhysicalLayout(spec, fixture.workArea, fixture.dpi);
        ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
        const auto& layout = resolved.Unwrap();
        EXPECT_EQ(layout.designScaleGridQ, fixture.expectedQ);
        EXPECT_EQ(layout.clientSize, fixture.expectedClient);
        EXPECT_EQ(layout.backgroundScalePercent, fixture.expectedTier);
        EXPECT_EQ(layout.clientSize.width * 9U, layout.clientSize.height * 16U);

        const std::int64_t workWidth =
            static_cast<std::int64_t>(fixture.workArea.right) - fixture.workArea.left;
        const std::int64_t workHeight =
            static_cast<std::int64_t>(fixture.workArea.bottom) - fixture.workArea.top;
        EXPECT_LE(static_cast<std::uint64_t>(layout.clientSize.width) * 10U,
                  static_cast<std::uint64_t>(workWidth) * 7U);
        EXPECT_LE(static_cast<std::uint64_t>(layout.clientSize.height) * 10U,
                  static_cast<std::uint64_t>(workHeight) * 7U);
    }
}

TEST(StartupWindowLayout, CentersInSignedMultiMonitorCoordinates) {
    const auto spec = MakeValidSpec();
    auto resolved =
        ResolveStartupPhysicalLayout(spec, StartupMonitorWorkArea{-1920, -1080, 0, 0}, 144);
    ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    EXPECT_EQ(resolved.Unwrap().windowLeft, -1560);
    EXPECT_EQ(resolved.Unwrap().windowTop, -878);
    EXPECT_EQ(resolved.Unwrap().clientSize, (PixelSize{1200, 675}));
}

TEST(StartupWindowLayout, SelectsNearestCatalogTierThatNeverUpscales) {
    auto spec = MakeValidSpec();
    spec.assets.backgrounds.insert(
        spec.assets.backgrounds.begin() + 1,
        StartupImageVariant{.scalePercent = 150,
                            .physicalPath = FixturePath("background_150.png"),
                            .expectedPixels = PixelSize{1200, 675}});

    auto resolved =
        ResolveStartupPhysicalLayout(spec, StartupMonitorWorkArea{0, 0, 1920, 1080}, 144);
    ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    EXPECT_EQ(resolved.Unwrap().backgroundScalePercent, 150);
    EXPECT_EQ(resolved.Unwrap().clientSize, (PixelSize{1200, 675}));
}

TEST(StartupWindowLayout, TransformsEveryFixedSlotThroughTheResolvedScale) {
    const auto spec = MakeValidSpec();
    auto resolved =
        ResolveStartupPhysicalLayout(spec, StartupMonitorWorkArea{0, 0, 1920, 1080}, 144);
    ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();

    struct SlotFixture final {
        const duct::startup_presentation::DipRect* design;
        StartupPhysicalRect expected;
    };
    const std::array slots = {
        SlotFixture{&spec.layout.brand, {27.0F, 30.0F, 300.0F, 24.0F}},
        SlotFixture{&spec.layout.action, {30.0F, 513.0F, 360.0F, 18.0F}},
        SlotFixture{&spec.layout.subject, {30.0F, 537.0F, 555.0F, 39.0F}},
        SlotFixture{&spec.layout.status, {30.0F, 582.0F, 690.0F, 24.0F}},
        SlotFixture{&spec.layout.version, {915.0F, 633.0F, 252.0F, 18.0F}},
        SlotFixture{&spec.layout.progress, {27.0F, 621.0F, 1020.0F, 9.0F}},
    };
    for (const SlotFixture& slot : slots) {
        const auto physical = TransformStartupDipRect(*slot.design, resolved.Unwrap());
        EXPECT_FLOAT_EQ(physical.x, slot.expected.x);
        EXPECT_FLOAT_EQ(physical.y, slot.expected.y);
        EXPECT_FLOAT_EQ(physical.width, slot.expected.width);
        EXPECT_FLOAT_EQ(physical.height, slot.expected.height);
    }
}

TEST(StartupWindowLayout, MapsOnlyBackgroundOutsideOverlaySlotsToNativeDrag) {
    const auto spec = MakeValidSpec();
    auto resolved =
        ResolveStartupPhysicalLayout(spec, StartupMonitorWorkArea{0, 0, 1920, 1080}, 144);
    ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    const auto& layout = resolved.Unwrap();

    EXPECT_EQ(ResolveStartupClientHitRegion(spec.layout, layout, 600, 300),
              StartupClientHitRegion::BackgroundDrag);
    EXPECT_EQ(ResolveStartupClientHitRegion(spec.layout, layout, 28, 31),
              StartupClientHitRegion::Overlay);
    EXPECT_EQ(ResolveStartupClientHitRegion(spec.layout, layout, 30, 622),
              StartupClientHitRegion::Overlay);
    EXPECT_EQ(ResolveStartupClientHitRegion(spec.layout, layout, -1, 0),
              StartupClientHitRegion::OutsideClient);
    EXPECT_EQ(ResolveStartupClientHitRegion(spec.layout, layout,
                                            static_cast<std::int32_t>(layout.clientSize.width), 0),
              StartupClientHitRegion::OutsideClient);
}

TEST(StartupWindowLayout, PreservesMovedOriginOnlyWhileTargetSizingPolicyIsUnchanged) {
    const auto spec = MakeValidSpec();
    auto current = ResolveStartupPhysicalLayout(spec, StartupMonitorWorkArea{0, 0, 1920, 1080}, 96);
    auto samePolicy =
        ResolveStartupPhysicalLayout(spec, StartupMonitorWorkArea{-1920, 0, 0, 1080}, 96);
    auto changedPolicy =
        ResolveStartupPhysicalLayout(spec, StartupMonitorWorkArea{0, 0, 1920, 1080}, 144);
    ASSERT_TRUE(current.IsOk()) << current.GetError().Message();
    ASSERT_TRUE(samePolicy.IsOk()) << samePolicy.GetError().Message();
    ASSERT_TRUE(changedPolicy.IsOk()) << changedPolicy.GetError().Message();

    auto adopted = ResolveStartupMovedLayout(current.Unwrap(), samePolicy.Unwrap(), -1'500, 210,
                                             current.Unwrap().clientSize);
    ASSERT_TRUE(adopted.IsOk()) << adopted.GetError().Message();
    EXPECT_EQ(adopted.Unwrap().action, StartupMovedLayoutAction::AdoptNativeOrigin);
    EXPECT_EQ(adopted.Unwrap().layout.windowLeft, -1'500);
    EXPECT_EQ(adopted.Unwrap().layout.windowTop, 210);
    EXPECT_EQ(adopted.Unwrap().layout.clientSize, current.Unwrap().clientSize);

    auto reconfigure = ResolveStartupMovedLayout(current.Unwrap(), changedPolicy.Unwrap(), 20, 30,
                                                 current.Unwrap().clientSize);
    ASSERT_TRUE(reconfigure.IsOk()) << reconfigure.GetError().Message();
    EXPECT_EQ(reconfigure.Unwrap().action, StartupMovedLayoutAction::Reconfigure);
    EXPECT_EQ(reconfigure.Unwrap().layout, changedPolicy.Unwrap());

    auto unexpectedResize =
        ResolveStartupMovedLayout(current.Unwrap(), samePolicy.Unwrap(), 20, 30,
                                  PixelSize{.width = current.Unwrap().clientSize.width + 1U,
                                            .height = current.Unwrap().clientSize.height});
    ASSERT_TRUE(unexpectedResize.IsErr());
    EXPECT_EQ(unexpectedResize.GetError().Code(), ErrorCode::InvalidState);
}

TEST(StartupWindowLayout, RejectsInvalidOrUnusableMonitorFacts) {
    const auto spec = MakeValidSpec();

    auto zeroDpi = ResolveStartupPhysicalLayout(spec, StartupMonitorWorkArea{0, 0, 1920, 1080}, 0);
    ASSERT_TRUE(zeroDpi.IsErr());
    EXPECT_EQ(zeroDpi.GetError().Code(), ErrorCode::InvalidData);

    auto inverted = ResolveStartupPhysicalLayout(spec, StartupMonitorWorkArea{10, 0, 10, 1080}, 96);
    ASSERT_TRUE(inverted.IsErr());
    EXPECT_EQ(inverted.GetError().Code(), ErrorCode::InvalidData);

    auto tooSmall = ResolveStartupPhysicalLayout(spec, StartupMonitorWorkArea{0, 0, 63, 63}, 96);
    ASSERT_TRUE(tooSmall.IsErr());
    EXPECT_EQ(tooSmall.GetError().Code(), ErrorCode::PlatformFailure);
}

} // namespace
