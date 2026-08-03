#include "editor_ui_preview_typography.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <array>
#include <cmath>
#include <string>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

constexpr float kChromeTitleSize = 13.0F;
constexpr float kPanelTitleSize = 12.0F;
constexpr float kBodySize = 11.0F;
constexpr float kAnnotationSize = 10.0F;
constexpr float kSizeEpsilon = 0.01F;

[[nodiscard]] auto ResolvePreviewFont(const ui_runtime::UiDrawContext& ui, float logicalSize,
                                      std::string_view style, std::string_view role)
    -> Result<ui_theme::UiFontBinding> {
    if (ui.fontResolver == nullptr || !std::isfinite(ui.dpiScale) || ui.dpiScale <= 0.0F) {
        return Result<ui_theme::UiFontBinding>::Err(
            ErrorCode::InvalidData,
            "Editor UI preview typography requires a font resolver and positive DPI scale",
            ErrorSubsystem::Editor);
    }

    ui_theme::UiFontSpec request{
        .family = "Inter",
        .style = std::string(style),
        .sizePx = logicalSize * ui.dpiScale,
    };
    auto binding = ui.fontResolver->ResolveFont(request);
    if (binding.IsErr()) {
        return duct::PropagateError(std::move(binding).TakeError(),
                                    "Editor UI preview " + std::string(role) + " font");
    }
    return binding;
}

} // namespace

auto EditorUiPreviewTypography::BindingForLogicalSize(float logicalSize) const noexcept
    -> const ui_theme::UiFontBinding* {
    if (std::fabs(logicalSize - kChromeTitleSize) <= kSizeEpsilon) {
        return &chromeTitleBinding;
    }
    if (std::fabs(logicalSize - kPanelTitleSize) <= kSizeEpsilon) {
        return &panelTitleBinding;
    }
    if (std::fabs(logicalSize - kBodySize) <= kSizeEpsilon) {
        return &bodyBinding;
    }
    if (std::fabs(logicalSize - kAnnotationSize) <= kSizeEpsilon) {
        return &annotationBinding;
    }
    return nullptr;
}

auto ResolveEditorUiPreviewTypography(const dgui::DguiContext& context)
    -> Result<EditorUiPreviewTypography> {
    const auto* ui = context.Ui();
    if (ui == nullptr) {
        return Result<EditorUiPreviewTypography>::Err(
            ErrorCode::InvalidState, "Editor UI preview typography requires an active draw context",
            ErrorSubsystem::Editor);
    }

    EditorUiPreviewTypography typography{};
    struct FontRequest {
        ui_theme::UiFontBinding* bindingTarget = nullptr;
        float logicalSize = 0.0F;
        std::string_view style{};
        std::string_view role{};
    };
    const std::array requests{
        FontRequest{&typography.chromeTitleBinding, kChromeTitleSize, "Regular", "chrome title"},
        FontRequest{&typography.panelTitleBinding, kPanelTitleSize, "Regular", "panel title"},
        FontRequest{&typography.deckSectionTitleBinding, kPanelTitleSize, "SemiBold",
                    "deck section title"},
        FontRequest{&typography.bodyBinding, kBodySize, "Regular", "body"},
        FontRequest{&typography.annotationBinding, kAnnotationSize, "Regular", "annotation"},
    };
    for (const FontRequest& request : requests) {
        auto font = ResolvePreviewFont(*ui, request.logicalSize, request.style, request.role);
        if (font.IsErr()) {
            return Result<EditorUiPreviewTypography>::Err(std::move(font).TakeError());
        }
        *request.bindingTarget = font.Unwrap();
    }
    return Result<EditorUiPreviewTypography>::Ok(typography);
}

} // namespace duct::editor
