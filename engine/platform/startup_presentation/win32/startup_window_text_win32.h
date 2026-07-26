#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/startup_presentation/startup_window.h"

#if defined(DUCT_PLATFORM_WINDOWS)

#include <memory>
#include <string>

struct ID2D1Brush;
struct ID2D1RenderTarget;

namespace duct::startup_presentation::detail::win32 {

struct PreparedStartupText final {
    std::wstring brand;
    std::wstring action;
    std::wstring subject;
    std::wstring status;
    std::wstring version;
};

// Owns the isolated DirectWrite factory, process-private font collections, and text formats.
class StartupTextRenderer final {
  public:
    [[nodiscard]] static auto Create(const StartupSplashStyle& style)
        -> Result<std::unique_ptr<StartupTextRenderer>>;

    ~StartupTextRenderer();

    StartupTextRenderer(const StartupTextRenderer&) = delete;
    auto operator=(const StartupTextRenderer&) -> StartupTextRenderer& = delete;
    StartupTextRenderer(StartupTextRenderer&&) = delete;
    auto operator=(StartupTextRenderer&&) -> StartupTextRenderer& = delete;

    [[nodiscard]] auto Prepare(const StartupSplashSnapshot& snapshot,
                               std::uint8_t statusEllipsisCount) const
        -> Result<PreparedStartupText>;
    void Draw(ID2D1RenderTarget& renderTarget, const PreparedStartupText& text,
              const StartupSplashLayout& layout, ID2D1Brush& primaryBrush,
              ID2D1Brush& secondaryBrush) const noexcept;

  private:
    struct Impl;

    explicit StartupTextRenderer(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace duct::startup_presentation::detail::win32

#endif
