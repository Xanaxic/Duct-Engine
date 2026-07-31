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

struct ResolvedPreviewFont {
    ui_theme::UiFontBinding binding{};
    ImFont* native = nullptr;
};

[[nodiscard]] auto ResolvePreviewFont(const ui_runtime::UiDrawContext& ui, float logicalSize,
                                      std::string_view style, std::string_view role)
    -> Result<ResolvedPreviewFont> {
    if (ui.fontResolver == nullptr || !std::isfinite(ui.dpiScale) || ui.dpiScale <= 0.0F) {
        return Result<ResolvedPreviewFont>::Err(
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

    const ui_theme::UiFontBinding resolvedBinding = binding.Unwrap();
    const auto expectedKey = ui_theme::UiFontHandleKey(resolvedBinding.handle);
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    if (atlas == nullptr) {
        return Result<ResolvedPreviewFont>::Err(ErrorCode::InvalidState,
                                                "Editor UI preview font atlas is unavailable",
                                                ErrorSubsystem::Editor);
    }
    for (ImFont* font : atlas->Fonts) {
        if (font != nullptr && expectedKey == font->GetDebugName()) {
            return Result<ResolvedPreviewFont>::Ok(
                ResolvedPreviewFont{.binding = resolvedBinding, .native = font});
        }
    }
    return Result<ResolvedPreviewFont>::Err(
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
        ImFont** target = nullptr;
        float logicalSize = 0.0F;
        std::string_view style{};
        std::string_view role{};
    };
    const std::array requests{
        FontRequest{&typography.chromeTitleBinding, &typography.chromeTitle, kChromeTitleSize,
                    "Regular", "chrome title"},
        FontRequest{&typography.panelTitleBinding, &typography.panelTitle, kPanelTitleSize,
                    "Regular", "panel title"},
        FontRequest{&typography.deckSectionTitleBinding, &typography.deckSectionTitle,
                    kPanelTitleSize, "SemiBold", "deck section title"},
        FontRequest{&typography.bodyBinding, &typography.body, kBodySize, "Regular", "body"},
        FontRequest{&typography.annotationBinding, &typography.annotation, kAnnotationSize,
                    "Regular", "annotation"},
    };
    for (const FontRequest& request : requests) {
        auto font = ResolvePreviewFont(*ui, request.logicalSize, request.style, request.role);
        if (font.IsErr()) {
            return Result<EditorUiPreviewTypography>::Err(std::move(font).TakeError());
        }
        const ResolvedPreviewFont resolved = font.Unwrap();
        *request.bindingTarget = resolved.binding;
        *request.target = resolved.native;
    }
    return Result<EditorUiPreviewTypography>::Ok(typography);
}

} // namespace duct::editor
