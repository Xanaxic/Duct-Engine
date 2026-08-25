#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/ui_runtime/ui_user_scale.h"

namespace duct::ui_runtime {

// One immutable scale projection for a complete UI generation.
//
// - framebufferScale maps logical window units to framebuffer pixels.
// - userScale is the product/accessibility multiplier selected by the user.
// - fontRasterScale is the composite density used when baking fonts and selecting
//   raster asset variants. It is always framebufferScale * userScale.
//
// Layout and hit geometry use userScale. Raster resources use
// fontRasterScale. Keeping these values together prevents a surface from
// inventing a second DPI policy or applying the platform scale twice.
struct UiScaleEnvironment {
    float framebufferScale = 1.0F;
    float userScale = 1.0F;
    float fontRasterScale = 1.0F;

    friend auto operator==(const UiScaleEnvironment&, const UiScaleEnvironment&) noexcept
        -> bool = default;
};

class UiLayoutScale final {
  public:
    UiLayoutScale() = delete;

    [[nodiscard]] constexpr auto Value() const noexcept -> float { return value_; }
    [[nodiscard]] constexpr operator float() const noexcept { return value_; }

    friend auto operator==(const UiLayoutScale&, const UiLayoutScale&) noexcept -> bool = default;

  private:
    explicit constexpr UiLayoutScale(float value) noexcept : value_(value) {}

    float value_;

    friend auto ResolveUiLayoutScale(const UiScaleEnvironment&) -> Result<UiLayoutScale>;
    friend auto ResolveUiLayoutScale(UiUserScale) -> Result<UiLayoutScale>;
};

[[nodiscard]] auto MakeUiScaleEnvironment(float framebufferScale, float userScale)
    -> Result<UiScaleEnvironment>;

[[nodiscard]] auto ValidateUiScaleEnvironment(const UiScaleEnvironment& environment)
    -> Result<void>;

[[nodiscard]] auto ResolveUiLayoutScale(const UiScaleEnvironment& environment)
    -> Result<UiLayoutScale>;

[[nodiscard]] auto ResolveUiLayoutScale(UiUserScale scale) -> Result<UiLayoutScale>;

} // namespace duct::ui_runtime
