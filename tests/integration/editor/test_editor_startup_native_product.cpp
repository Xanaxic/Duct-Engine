#include "editor-app/app/bootstrap/editor_app.h"
#include "editor-app/app/startup/editor_startup_visual_spec.h"

#include "engine/platform/startup_presentation/startup_window_internal.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <utility>

#ifndef DUCT_REPO_ROOT
#error "DUCT_REPO_ROOT must identify the source checkout used by this repo-run test"
#endif

namespace {

namespace startup = duct::startup_presentation;
namespace startup_detail = duct::startup_presentation::detail;

[[nodiscard]] auto MakeSnapshot(std::uint64_t sequence) -> startup::SplashSnapshot {
    return startup::SplashSnapshot{
        .sequence = sequence,
        .brand = "DUCT ENGINE",
        .action = "OPENING PROJECT",
        .subject = "Forge Workspace 🚀",
        .status = "Preparing scene…",
        .version = "DUCT EDITOR integration",
        .progressNumerator = sequence,
        .progressDenominator = 18,
        .activityWithinCurrentGate = sequence == 0,
    };
}

[[nodiscard]] auto CenteredWorkArea(const startup_detail::PhysicalLayout& current,
                                    std::int32_t width, std::int32_t height)
    -> startup_detail::MonitorWorkArea {
    const std::int32_t centerX =
        current.windowLeft + static_cast<std::int32_t>(current.clientSize.width / 2U);
    const std::int32_t centerY =
        current.windowTop + static_cast<std::int32_t>(current.clientSize.height / 2U);
    return startup_detail::MonitorWorkArea{
        .left = centerX - (width / 2),
        .top = centerY - (height / 2),
        .right = centerX + (width / 2),
        .bottom = centerY + (height / 2),
    };
}

void ExpectLayout(const startup_detail::PhysicalLayout& layout, std::uint32_t expectedGridQ,
                  std::uint32_t expectedWidth, std::uint32_t expectedHeight,
                  std::uint16_t expectedDensityPercent) {
    EXPECT_EQ(layout.designScaleGridQ, expectedGridQ);
    EXPECT_EQ(layout.clientSize.width, expectedWidth);
    EXPECT_EQ(layout.clientSize.height, expectedHeight);
    EXPECT_EQ(layout.backgroundScalePercent, expectedDensityPercent);
}

TEST(EditorStartupNativeProduct, LoadsProductAssetsRendersUnicodeAndSwitchesDpiTiers) {
    const std::filesystem::path repoRoot = std::filesystem::weakly_canonical(DUCT_REPO_ROOT);
    auto resourceRoot =
        duct::editor::ResolveProductResourceRoot(std::nullopt, repoRoot / "config" / "engine.toml");
    ASSERT_TRUE(resourceRoot.IsOk()) << resourceRoot.GetError().Message();
    EXPECT_EQ(resourceRoot.Unwrap(),
              std::filesystem::weakly_canonical(repoRoot / "resources" / "engine"));

    auto visualSpec = duct::editor::BuildStartupVisualSpec(resourceRoot.Unwrap());
    ASSERT_TRUE(visualSpec.IsOk()) << visualSpec.GetError().Message();

    auto created = startup_detail::StartupWindowTestAccess::CreateWithInitialDpi(
        std::move(visualSpec).Unwrap(), MakeSnapshot(0), 96);
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto window = std::move(created).Unwrap();

    auto initial = startup_detail::StartupWindowTestAccess::CurrentPhysicalLayout(window);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    // The product splash follows the cursor monitor, so the creation-time tier depends on the
    // desktop; normalize to a fixed 1920x1080 work area before asserting the tiers.
    const auto fixedHundredPercentWorkArea = CenteredWorkArea(initial.Unwrap(), 1920, 1080);
    auto normalized = startup_detail::StartupWindowTestAccess::RequestDpiChangeForTest(
        window, 96, fixedHundredPercentWorkArea);
    ASSERT_TRUE(normalized.IsOk()) << normalized.GetError().Message();
    auto normalizedBarrier =
        startup_detail::StartupWindowTestAccess::ProbeResponsive(window, std::chrono::seconds{5});
    ASSERT_TRUE(normalizedBarrier.IsOk()) << normalizedBarrier.GetError().Message();
    auto atHundredPercent = startup_detail::StartupWindowTestAccess::CurrentPhysicalLayout(window);
    ASSERT_TRUE(atHundredPercent.IsOk()) << atHundredPercent.GetError().Message();
    ExpectLayout(atHundredPercent.Unwrap(), 50, 800, 450, 100);

    auto updated = window.Update(MakeSnapshot(1));
    ASSERT_TRUE(updated.IsOk()) << updated.GetError().Message();
    auto updateBarrier =
        startup_detail::StartupWindowTestAccess::ProbeResponsive(window, std::chrono::seconds{5});
    ASSERT_TRUE(updateBarrier.IsOk()) << updateBarrier.GetError().Message();

    const auto fullHdWorkArea = CenteredWorkArea(initial.Unwrap(), 1920, 1080);
    auto dpi150 = startup_detail::StartupWindowTestAccess::RequestDpiChangeForTest(window, 144,
                                                                                   fullHdWorkArea);
    ASSERT_TRUE(dpi150.IsOk()) << dpi150.GetError().Message();
    auto dpi150Barrier =
        startup_detail::StartupWindowTestAccess::ProbeResponsive(window, std::chrono::seconds{5});
    ASSERT_TRUE(dpi150Barrier.IsOk()) << dpi150Barrier.GetError().Message();
    auto at150Percent = startup_detail::StartupWindowTestAccess::CurrentPhysicalLayout(window);
    ASSERT_TRUE(at150Percent.IsOk()) << at150Percent.GetError().Message();
    ExpectLayout(at150Percent.Unwrap(), 75, 1200, 675, 200);

    auto dpi200 = startup_detail::StartupWindowTestAccess::RequestDpiChangeForTest(window, 192,
                                                                                   fullHdWorkArea);
    ASSERT_TRUE(dpi200.IsOk()) << dpi200.GetError().Message();
    auto dpi200Barrier =
        startup_detail::StartupWindowTestAccess::ProbeResponsive(window, std::chrono::seconds{5});
    ASSERT_TRUE(dpi200Barrier.IsOk()) << dpi200Barrier.GetError().Message();
    auto at200Percent = startup_detail::StartupWindowTestAccess::CurrentPhysicalLayout(window);
    ASSERT_TRUE(at200Percent.IsOk()) << at200Percent.GetError().Message();
    ExpectLayout(at200Percent.Unwrap(), 84, 1344, 756, 200);

    const auto fourKWorkArea = CenteredWorkArea(at200Percent.Unwrap(), 3840, 2160);
    auto dpi300 = startup_detail::StartupWindowTestAccess::RequestDpiChangeForTest(window, 288,
                                                                                   fourKWorkArea);
    ASSERT_TRUE(dpi300.IsOk()) << dpi300.GetError().Message();
    auto dpi300Barrier =
        startup_detail::StartupWindowTestAccess::ProbeResponsive(window, std::chrono::seconds{5});
    ASSERT_TRUE(dpi300Barrier.IsOk()) << dpi300Barrier.GetError().Message();
    auto at300Percent = startup_detail::StartupWindowTestAccess::CurrentPhysicalLayout(window);
    ASSERT_TRUE(at300Percent.IsOk()) << at300Percent.GetError().Message();
    ExpectLayout(at300Percent.Unwrap(), 150, 2400, 1350, 400);

    EXPECT_TRUE(window.Close().IsOk());
}

} // namespace
