#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/startup_presentation/startup_window.h"
#include "engine/platform/startup_presentation/startup_window_animation.h"
#include "engine/platform/startup_presentation/startup_window_layout.h"

#if defined(DUCT_PLATFORM_WINDOWS)

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <cstdint>
#include <memory>

namespace duct::startup_presentation::detail::win32 {

enum class StartupRedrawScope : std::uint8_t {
    Full,
    Overlay,
};

// Move-only staging object. A density-tier image is decoded into this object before HWND geometry
// changes; abandoning the object releases only staged resources and leaves the live compositor
// untouched.
class StartupWindowCompositorReconfiguration final {
  public:
    StartupWindowCompositorReconfiguration(StartupWindowCompositorReconfiguration&&) noexcept;
    auto operator=(StartupWindowCompositorReconfiguration&&) noexcept
        -> StartupWindowCompositorReconfiguration&;
    ~StartupWindowCompositorReconfiguration();

    StartupWindowCompositorReconfiguration(const StartupWindowCompositorReconfiguration&) = delete;
    auto operator=(const StartupWindowCompositorReconfiguration&)
        -> StartupWindowCompositorReconfiguration& = delete;

  private:
    struct Impl;

    explicit StartupWindowCompositorReconfiguration(std::unique_ptr<Impl> impl) noexcept;

    friend class StartupWindowCompositor;
    std::unique_ptr<Impl> impl_;
};

// Native-thread-only compositor. The public presentation contract never exposes WIC, DirectWrite,
// Direct2D, or HWND drawing objects.
class StartupWindowCompositor final {
  public:
    [[nodiscard]] static auto Create(HWND window, const StartupSplashSpec& spec,
                                     StartupPhysicalLayout layout)
        -> Result<std::unique_ptr<StartupWindowCompositor>>;

    ~StartupWindowCompositor();

    StartupWindowCompositor(const StartupWindowCompositor&) = delete;
    auto operator=(const StartupWindowCompositor&) -> StartupWindowCompositor& = delete;
    StartupWindowCompositor(StartupWindowCompositor&&) = delete;
    auto operator=(StartupWindowCompositor&&) -> StartupWindowCompositor& = delete;

    [[nodiscard]] auto Draw(const StartupSplashSnapshot& snapshot,
                            const StartupAnimationFrame& animation, StartupRedrawScope scope)
        -> Result<void>;
    [[nodiscard]] auto PrepareReconfiguration(StartupPhysicalLayout nextLayout)
        -> Result<StartupWindowCompositorReconfiguration>;
    [[nodiscard]] auto
    CommitReconfiguration(StartupWindowCompositorReconfiguration&& reconfiguration,
                          const StartupSplashSnapshot& snapshot,
                          const StartupAnimationFrame& animation) -> Result<void>;

    // Target-private deterministic seam for the bounded D2D device-loss retry tests.
    void InjectEndDrawRecreateFailuresForTest(std::uint32_t count) noexcept;

  private:
    struct Impl;

    explicit StartupWindowCompositor(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace duct::startup_presentation::detail::win32

#endif
