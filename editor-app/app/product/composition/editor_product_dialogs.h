#pragma once

#include "editor-app/app/product/editor_product_style_sheet.h"
#include "engine/core/error/result.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"

namespace duct::dgui {
class Frame;
} // namespace duct::dgui

namespace duct::editor {

struct AssetPathForm;
class DomainSession;

namespace product_surface_detail {

struct AssetPathFormResult {
    bool submitted = false;
    bool cancelled = false;
};

[[nodiscard]] auto DrawAssetPathForm(dgui::Frame& frame, AssetPathForm& form,
                                     const ProductTypography& typography,
                                     const ProductPalette& palette, ui_runtime::LayoutScale scale)
    -> Result<AssetPathFormResult>;

struct ResetConfirmationResult {
    bool confirmed = false;
    bool cancelled = false;
};

[[nodiscard]] auto DrawResetConfirmation(dgui::Frame& frame, const ProductTypography& typography,
                                         const ProductPalette& palette,
                                         ui_runtime::LayoutScale layoutScale,
                                         bool interactionEnabled)
    -> Result<ResetConfirmationResult>;

[[nodiscard]] auto DrawPlaySessionFailure(dgui::Frame& frame, const DomainSession& domain,
                                          ui_runtime::LayoutScale scale) -> Result<bool>;

} // namespace product_surface_detail

} // namespace duct::editor
