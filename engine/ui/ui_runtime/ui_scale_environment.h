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
struct ScaleEnvironment {
    float framebufferScale = 1.0F;
    float userScale = 1.0F;
    float fontRasterScale = 1.0F;

    friend auto operator==(const ScaleEnvironment&, const ScaleEnvironment&) noexcept
        -> bool = default;
};

class LayoutScale final {
  public:
    LayoutScale() = delete;

    [[nodiscard]] constexpr auto Value() const noexcept -> float { return value_; }

    friend auto operator==(const LayoutScale&, const LayoutScale&) noexcept -> bool = default;

  private:
    explicit constexpr LayoutScale(float value) noexcept : value_(value) {}

    float value_;

    friend auto ResolveLayoutScale(const ScaleEnvironment&) -> Result<LayoutScale>;
    friend auto ResolveLayoutScale(UserScale) -> Result<LayoutScale>;
};

[[nodiscard]] auto MakeScaleEnvironment(float framebufferScale, float userScale)
    -> Result<ScaleEnvironment>;

[[nodiscard]] auto ValidateScaleEnvironment(const ScaleEnvironment& environment)
    -> Result<void>;

[[nodiscard]] auto ResolveLayoutScale(const ScaleEnvironment& environment)
    -> Result<LayoutScale>;

[[nodiscard]] auto ResolveLayoutScale(UserScale scale) -> Result<LayoutScale>;

} // namespace duct::ui_runtime
