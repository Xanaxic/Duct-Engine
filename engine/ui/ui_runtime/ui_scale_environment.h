#pragma once

#include "engine/core/error/result.h"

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

[[nodiscard]] auto MakeUiScaleEnvironment(float framebufferScale, float userScale)
    -> Result<UiScaleEnvironment>;

[[nodiscard]] auto ValidateUiScaleEnvironment(const UiScaleEnvironment& environment)
    -> Result<void>;

} // namespace duct::ui_runtime
