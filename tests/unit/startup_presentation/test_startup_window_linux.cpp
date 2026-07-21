#include "engine/platform/startup_presentation/startup_window.h"

#include <gtest/gtest.h>

#include <string_view>
#include <variant>

namespace {

using duct::ErrorCode;
using duct::ErrorSubsystem;
using duct::startup_presentation::StartupSplashSnapshot;
using duct::startup_presentation::StartupSplashSpec;
using duct::startup_presentation::StartupWindow;
using duct::startup_presentation::StartupWindowUnavailable;

constexpr std::string_view kLinuxUnavailableMessage =
    "Startup presentation is unavailable on Linux";

void ExpectLinuxUnavailableDiagnostic(const duct::Error& diagnostic) {
    EXPECT_EQ(diagnostic.Code(), ErrorCode::InvalidState);
    EXPECT_EQ(diagnostic.Subsystem(), ErrorSubsystem::Platform);
    EXPECT_EQ(diagnostic.Message(), kLinuxUnavailableMessage);
    EXPECT_FALSE(diagnostic.NativeCode().has_value());
}

TEST(StartupWindowLinux, ReportsTypedUnavailableCapabilityWithoutNativeSideEffects) {
    auto capability = StartupWindow::QueryCapability();
    ASSERT_TRUE(std::holds_alternative<StartupWindowUnavailable>(capability));
    ExpectLinuxUnavailableDiagnostic(std::get<StartupWindowUnavailable>(capability).diagnostic);
}

TEST(StartupWindowLinux, CreateReturnsTheSameUnavailableDiagnostic) {
    auto created = StartupWindow::Create(StartupSplashSpec{}, StartupSplashSnapshot{});
    ASSERT_TRUE(created.IsErr());
    ExpectLinuxUnavailableDiagnostic(created.GetError());
}

} // namespace
