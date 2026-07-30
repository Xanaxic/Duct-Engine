#include "editor_ui_preview_typography.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <imgui.h>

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

[[nodiscard]] auto ResolveNativePreviewFont(const ui_runtime::UiDrawContext& ui, float logicalSize,
                                            std::string_view style, std::string_view role)
    -> Result<ImFont*> {
    if (ui.fontResolver == nullptr || !std::isfinite(ui.dpiScale) || ui.dpiScale <= 0.0F) {
        return Result<ImFont*>::Err(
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

    const auto expectedKey = ui_theme::UiFontHandleKey(binding.Unwrap().handle);
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    if (atlas == nullptr) {
        return Result<ImFont*>::Err(ErrorCode::InvalidState,
                                    "Editor UI preview font atlas is unavailable",
                                    ErrorSubsystem::Editor);
    }
    for (ImFont* font : atlas->Fonts) {
        if (font != nullptr && expectedKey == font->GetDebugName()) {
            return Result<ImFont*>::Ok(font);
        }
    }
    return Result<ImFont*>::Err(
        ErrorCode::InvalidState,
        "Editor UI preview font binding is stale in the active native atlas",
        ErrorSubsystem::Editor);
}

} // namespace

auto EditorUiPreviewTypography::FontForLogicalSize(float logicalSize) const noexcept -> ImFont* {
    if (std::fabs(logicalSize - kChromeTitleSize) <= kSizeEpsilon) {
        return chromeTitle;
    }
    if (std::fabs(logicalSize - kPanelTitleSize) <= kSizeEpsilon) {
        return panelTitle;
    }
    if (std::fabs(logicalSize - kBodySize) <= kSizeEpsilon) {
        return body;
    }
    if (std::fabs(logicalSize - kAnnotationSize) <= kSizeEpsilon) {
        return annotation;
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
        ImFont** target = nullptr;
        float logicalSize = 0.0F;
        std::string_view style{};
        std::string_view role{};
    };
    const std::array requests{
        FontRequest{&typography.chromeTitle, kChromeTitleSize, "Regular", "chrome title"},
        FontRequest{&typography.panelTitle, kPanelTitleSize, "Regular", "panel title"},
        FontRequest{&typography.deckSectionTitle, kPanelTitleSize, "SemiBold",
                    "deck section title"},
        FontRequest{&typography.body, kBodySize, "Regular", "body"},
        FontRequest{&typography.annotation, kAnnotationSize, "Regular", "annotation"},
    };
    for (const FontRequest& request : requests) {
        auto font =
            ResolveNativePreviewFont(*ui, request.logicalSize, request.style, request.role);
        if (font.IsErr()) {
            return Result<EditorUiPreviewTypography>::Err(std::move(font).TakeError());
        }
        *request.target = font.Unwrap();
    }
    return Result<EditorUiPreviewTypography>::Ok(typography);
}

} // namespace duct::editor
