#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/startup_presentation/startup_window.h"

#if defined(DUCT_PLATFORM_WINDOWS)

#include <memory>

struct IWICBitmap;

namespace duct::startup_presentation::detail::win32 {

// Immutable, cache-on-load WIC image. Decode validates the selected runtime tier without reading
// any unselected density assets.
class StartupBackgroundImage final {
  public:
    [[nodiscard]] static auto Decode(const StartupImageVariant& selectedVariant)
        -> Result<std::unique_ptr<StartupBackgroundImage>>;

    ~StartupBackgroundImage();

    StartupBackgroundImage(const StartupBackgroundImage&) = delete;
    auto operator=(const StartupBackgroundImage&) -> StartupBackgroundImage& = delete;
    StartupBackgroundImage(StartupBackgroundImage&&) = delete;
    auto operator=(StartupBackgroundImage&&) -> StartupBackgroundImage& = delete;

    [[nodiscard]] auto Bitmap() const noexcept -> IWICBitmap*;

  private:
    struct Impl;

    explicit StartupBackgroundImage(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace duct::startup_presentation::detail::win32

#endif
