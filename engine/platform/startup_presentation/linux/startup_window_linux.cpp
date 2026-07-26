#include "engine/platform/startup_presentation/startup_window.h"

#include "engine/core/error/error_code.h"

#if defined(DUCT_PLATFORM_LINUX)

#include <memory>
#include <utility>

namespace duct::startup_presentation {
namespace {

[[nodiscard]] auto MakeLinuxUnavailableDiagnostic() -> Error {
    return Error(ErrorCode::InvalidState, "Startup presentation is unavailable on Linux",
                 ErrorSubsystem::Platform);
}

} // namespace

struct StartupWindow::State final {};

StartupWindow::StartupWindow(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {}

StartupWindow::StartupWindow(StartupWindow&&) noexcept = default;

auto StartupWindow::operator=(StartupWindow&&) noexcept -> StartupWindow& = default;

StartupWindow::~StartupWindow() = default;

auto StartupWindow::QueryCapability() -> StartupWindowCapability {
    return StartupWindowUnavailable{.diagnostic = MakeLinuxUnavailableDiagnostic()};
}

auto StartupWindow::Create(StartupSplashSpec, StartupSplashSnapshot,
                           std::shared_ptr<IStartupWindowEventSink>) -> Result<StartupWindow> {
    return Result<StartupWindow>::Err(MakeLinuxUnavailableDiagnostic());
}

auto StartupWindow::Update(StartupSplashSnapshot) -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidState, "StartupWindow is moved-from",
                             ErrorSubsystem::Platform);
}

auto StartupWindow::Close() -> Result<void> {
    return Result<void>::Ok();
}

} // namespace duct::startup_presentation

#endif
