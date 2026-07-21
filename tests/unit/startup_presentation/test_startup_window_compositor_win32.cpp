#include "engine/platform/startup_presentation/startup_window_internal.h"

#include "startup_window_fixture_win32.h"
#include "startup_window_test_support.h"

#include <gtest/gtest.h>

#include <d2d1.h>

#include <chrono>
#include <cstdint>
#include <string>
#include <utility>

namespace {

using duct::ErrorCode;
using duct::NativeErrorDomain;
using duct::startup_presentation::StartupWindow;
using duct::startup_presentation::StartupWindowUpdateOutcome;
using duct::startup_presentation::detail::StartupWindowTestAccess;
using duct::startup_presentation::test::FixturePath;
using duct::startup_presentation::test::MakeSnapshot;
using duct::startup_presentation::test::MakeValidSpec;
using duct::startup_presentation::test::StartupWindowWin32Fixture;

[[nodiscard]] auto NextSnapshot(std::uint64_t sequence) {
    auto snapshot = MakeSnapshot(sequence);
    snapshot.progressNumerator = sequence;
    snapshot.progressDenominator = 100;
    return snapshot;
}

[[nodiscard]] auto CreateAt96Dpi(duct::startup_presentation::StartupSplashSpec spec,
                                 duct::startup_presentation::StartupSplashSnapshot snapshot) {
    return StartupWindowTestAccess::CreateWithInitialDpi(std::move(spec), std::move(snapshot), 96);
}

TEST_F(StartupWindowWin32Fixture, CreateHandshakeDecodesPngAndDrawsUnicodeSnapshot) {
    auto snapshot = MakeSnapshot();
    snapshot.subject = "锻造工作区 / Forge Workspace / 🚀";
    snapshot.status = "正在初始化 DirectWrite — 100%";

    auto created = CreateAt96Dpi(MakeValidSpec(), std::move(snapshot));
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto window = std::move(created).Unwrap();
    EXPECT_TRUE(window.Close().IsOk());
}

TEST_F(StartupWindowWin32Fixture, AcceptsJpegContainerWithoutChangingVisualContract) {
    auto spec = MakeValidSpec();
    spec.assets.backgrounds[0].physicalPath = FixturePath("background_1x.jpg");

    auto created = CreateAt96Dpi(std::move(spec), MakeSnapshot());
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto window = std::move(created).Unwrap();
    EXPECT_TRUE(window.Close().IsOk());
}

TEST_F(StartupWindowWin32Fixture, RejectsUnsupportedContainerAndDecodedDimensionMismatch) {
    auto unsupportedSpec = MakeValidSpec();
    unsupportedSpec.assets.backgrounds[0].physicalPath = FixturePath("background_1x.bmp");
    auto unsupported = CreateAt96Dpi(std::move(unsupportedSpec), MakeSnapshot());
    ASSERT_TRUE(unsupported.IsErr());
    EXPECT_EQ(unsupported.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(unsupported.GetError().Message().find("PNG or JPEG"), std::string::npos);

    auto mismatchedSpec = MakeValidSpec();
    mismatchedSpec.assets.backgrounds[0].physicalPath = FixturePath("background_wrong_size.png");
    auto mismatched = CreateAt96Dpi(std::move(mismatchedSpec), MakeSnapshot());
    ASSERT_TRUE(mismatched.IsErr());
    EXPECT_EQ(mismatched.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(mismatched.GetError().Message().find("dimensions"), std::string::npos);
}

TEST_F(StartupWindowWin32Fixture, RejectsMissingImageAndInvalidPrivateFontWithoutLeakingLifetime) {
    auto missingImageSpec = MakeValidSpec();
    missingImageSpec.assets.backgrounds[0].physicalPath = FixturePath("missing.png");
    auto missingImage = CreateAt96Dpi(std::move(missingImageSpec), MakeSnapshot());
    ASSERT_TRUE(missingImage.IsErr());
    ASSERT_TRUE(missingImage.GetError().NativeCode().has_value());
    EXPECT_EQ(missingImage.GetError().NativeCode()->domain, NativeErrorDomain::HResult);

    auto invalidFontSpec = MakeValidSpec();
    invalidFontSpec.style.subjectFont = FixturePath("corrupt.bin");
    auto invalidFont = CreateAt96Dpi(std::move(invalidFontSpec), MakeSnapshot());
    ASSERT_TRUE(invalidFont.IsErr());

    auto subsequent = CreateAt96Dpi(MakeValidSpec(), MakeSnapshot());
    ASSERT_TRUE(subsequent.IsOk()) << subsequent.GetError().Message();
    auto window = std::move(subsequent).Unwrap();
    EXPECT_TRUE(window.Close().IsOk());
}

TEST_F(StartupWindowWin32Fixture, UnicodeUpdateIsDrawnBeforeFollowingResponsivenessProbe) {
    auto created = CreateAt96Dpi(MakeValidSpec(), MakeSnapshot());
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto window = std::move(created).Unwrap();

    auto snapshot = NextSnapshot(1);
    snapshot.subject = "项目：熔炉 / Проект / مشروع / 🚀";
    snapshot.status = "正在加载纹理 — étape 1";
    auto update = window.Update(std::move(snapshot));
    ASSERT_TRUE(update.IsOk()) << update.GetError().Message();
    EXPECT_EQ(update.Unwrap(), StartupWindowUpdateOutcome::Applied);
    EXPECT_TRUE(StartupWindowTestAccess::ProbeResponsive(window, std::chrono::seconds{1}).IsOk());
    EXPECT_TRUE(window.Close().IsOk());
}

TEST_F(StartupWindowWin32Fixture, RecreatesTargetOnceAndTerminatesOnSecondFailure) {
    auto recoverable = CreateAt96Dpi(MakeValidSpec(), MakeSnapshot());
    ASSERT_TRUE(recoverable.IsOk()) << recoverable.GetError().Message();
    auto recoveredWindow = std::move(recoverable).Unwrap();
    ASSERT_TRUE(StartupWindowTestAccess::InjectEndDrawRecreateFailures(recoveredWindow, 1).IsOk());
    EXPECT_TRUE(
        StartupWindowTestAccess::ProbeResponsive(recoveredWindow, std::chrono::seconds{1}).IsOk());
    EXPECT_TRUE(recoveredWindow.Close().IsOk());

    auto terminal = CreateAt96Dpi(MakeValidSpec(), MakeSnapshot());
    ASSERT_TRUE(terminal.IsOk()) << terminal.GetError().Message();
    auto terminalWindow = std::move(terminal).Unwrap();
    ASSERT_TRUE(StartupWindowTestAccess::InjectEndDrawRecreateFailures(terminalWindow, 2).IsOk());
    ASSERT_TRUE(
        StartupWindowTestAccess::WaitForTerminal(terminalWindow, std::chrono::seconds{1}).IsOk());

    auto observed = terminalWindow.Update(NextSnapshot(1));
    ASSERT_TRUE(observed.IsErr());
    ASSERT_TRUE(observed.GetError().NativeCode().has_value());
    EXPECT_EQ(observed.GetError().NativeCode()->domain, NativeErrorDomain::HResult);
    EXPECT_EQ(observed.GetError().NativeCode()->value,
              static_cast<std::int64_t>(D2DERR_RECREATE_TARGET));
    EXPECT_TRUE(terminalWindow.Close().IsOk());
}

} // namespace
