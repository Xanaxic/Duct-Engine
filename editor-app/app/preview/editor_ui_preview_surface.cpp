#include "editor_ui_preview_surface.h"

#include "editor_ui_preview_layout.h"
#include "editor_ui_preview_scale.h"
#include "editor_ui_preview_session.h"
#include "editor_ui_preview_typography.h"
#include "editor_ui_preview_workspace.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/platform/window.h"
#include "engine/platform/window_chrome.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_surfaces/editor_global_toolbar_surface.h"
#include "engine/ui/editor_widgets/duct_compact_divider.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

struct PreviewChromePalette {
    math::float4 shadowLinear{};
    dgui::DguiColor background = 0;
    dgui::DguiColor globalToolbar = 0;
    dgui::DguiColor toolbar = 0;
    dgui::DguiColor raisedHover = 0;
    dgui::DguiColor inset = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor borderStrong = 0;
    dgui::DguiColor shadow = 0;
    dgui::DguiColor text = 0;
    dgui::DguiColor secondary = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor accentHovered = 0;
    dgui::DguiColor surfaceSelected = 0;
    dgui::DguiColor control = 0;
    dgui::DguiColor controlHover = 0;
    dgui::DguiColor dangerHover = 0;
    dgui::DguiColor success = 0;
    dgui::DguiColor error = 0;
};

struct PreviewChromeGeometry {
    EditorUiPreviewRect brand;
    EditorUiPreviewRect menus;
    EditorUiPreviewRect document;
    EditorUiPreviewRect project;
    EditorUiPreviewRect minimize;
    EditorUiPreviewRect maximize;
    EditorUiPreviewRect close;
};

constexpr float kEditorShellPrimaryDividerX = 167.0F;
constexpr float kEditorShellPrimaryContentX = 177.0F;

[[nodiscard]] auto ToMin(const EditorUiPreviewRect& rect) noexcept -> dgui::DguiVec2 {
    return {.x = rect.x, .y = rect.y};
}

[[nodiscard]] auto ToMax(const EditorUiPreviewRect& rect) noexcept -> dgui::DguiVec2 {
    return {.x = rect.x + rect.width, .y = rect.y + rect.height};
}

[[nodiscard]] auto ToDguiRect(const EditorUiPreviewRect& rect) noexcept -> dgui::DguiRect {
    return {.min = ToMin(rect), .max = ToMax(rect)};
}

[[nodiscard]] auto WithAlpha(dgui::DguiColor color, std::uint8_t alpha) noexcept
    -> dgui::DguiColor {
    return (color & 0x00FFFFFFU) | (static_cast<dgui::DguiColor>(alpha) << 24U);
}

[[nodiscard]] auto ToChromeRect(const EditorUiPreviewRect& rect) noexcept
    -> platform::WindowChromeRect {
    return {
        .x = static_cast<std::int32_t>(rect.x),
        .y = static_cast<std::int32_t>(rect.y),
        .width = static_cast<std::int32_t>(rect.width),
        .height = static_cast<std::int32_t>(rect.height),
    };
}

void AddRegion(platform::WindowHitTestProvider& provider, platform::WindowHitTestRegion region,
               const EditorUiPreviewRect& rect) {
    if (rect.width <= 0.0F || rect.height <= 0.0F) {
        return;
    }
    provider.regions.push_back({.region = region, .rect = ToChromeRect(rect)});
}

[[nodiscard]] auto BuildChromeGeometry(float width, float uiScale) noexcept
    -> PreviewChromeGeometry {
    const float buttonWidth = 46.0F * uiScale;
    const float height = 44.0F * uiScale;
    const float closeX = width - buttonWidth;
    const float maximizeX = closeX - buttonWidth;
    const float minimizeX = maximizeX - buttonWidth;
    const float projectWidth = 160.0F * uiScale;
    const float projectX = minimizeX - projectWidth - 8.0F * uiScale;
    const float documentWidth = 360.0F * uiScale;
    const float documentX = (width - documentWidth) * 0.5F;
    return {
        .brand = {0.0F, 0.0F, kEditorShellPrimaryDividerX * uiScale, height},
        .menus = {kEditorShellPrimaryDividerX * uiScale, 0.0F, 324.0F * uiScale, height},
        .document = {documentX, 0.0F, documentWidth, height},
        .project = {projectX, 6.0F * uiScale, projectWidth, 32.0F * uiScale},
        .minimize = {minimizeX, 0.0F, buttonWidth, height},
        .maximize = {maximizeX, 0.0F, buttonWidth, height},
        .close = {closeX, 0.0F, buttonWidth, height},
    };
}

[[nodiscard]] auto SubmitChromeHitTest(platform::Window& window, EditorChromeController& chrome,
                                       float logicalWidth, const PreviewChromeGeometry& geometry)
    -> Result<void> {
    if (chrome.ChromeMode() != platform::WindowChromeMode::CustomEditorChrome) {
        return Result<void>::Ok();
    }

    const float resize = 6.0F * (geometry.brand.height / 44.0F);
    platform::WindowHitTestProvider provider;
    provider.fallbackTitleBarHeight = static_cast<std::int32_t>(geometry.brand.height);
    provider.fallbackResizeBorder = static_cast<std::int32_t>(resize);
    provider.maximizeButtonPaintPolicy = platform::WindowMaximizeButtonPaintPolicy::ClientDrawn;
    provider.regions.reserve(12);
    AddRegion(provider, platform::WindowHitTestRegion::ResizeTopLeft, {0.0F, 0.0F, resize, resize});
    AddRegion(provider, platform::WindowHitTestRegion::ResizeTopRight,
              {logicalWidth - resize, 0.0F, resize, resize});
    AddRegion(provider, platform::WindowHitTestRegion::ResizeTop,
              {resize, 0.0F, logicalWidth - (resize * 2.0F), resize});
    AddRegion(provider, platform::WindowHitTestRegion::Client, geometry.brand);
    AddRegion(provider, platform::WindowHitTestRegion::Client, geometry.menus);
    AddRegion(provider, platform::WindowHitTestRegion::Client, geometry.project);
    AddRegion(provider, platform::WindowHitTestRegion::Client, geometry.minimize);
    AddRegion(provider, platform::WindowHitTestRegion::MaximizeButton, geometry.maximize);
    AddRegion(provider, platform::WindowHitTestRegion::Client, geometry.close);
    AddRegion(provider, platform::WindowHitTestRegion::Caption,
              {0.0F, resize, logicalWidth, geometry.brand.height - resize});
    return chrome.SubmitHitTestProvider(window, std::move(provider));
}

[[nodiscard]] auto FillChromeRegion(dgui::DguiCanvas& canvas, const EditorUiPreviewRect& rect,
                                    dgui::DguiColor fill) -> Result<void> {
    return canvas.AddRectFilled(ToMin(rect), ToMax(rect), fill);
}

// Text sizes must come from this set only: the ImGui backend uses the legacy static
// font atlas (imgui_font_atlas.cpp does not advertise
// ImGuiBackendFlags_RendererHasTextures) and uploads it once at init, so an unbaked
// size rasterises glyphs that never reach the GPU. Each value has a matching entry in
// imgui_font_assets.cpp.
constexpr float kFontChromeTitle = 13.0F;
constexpr float kFontChromeLabel = 12.0F;
constexpr float kFontChromeAnnotation = 11.0F;

[[nodiscard]] auto SnapTextPosition(dgui::DguiVec2 position, float framebufferScale) noexcept
    -> dgui::DguiVec2 {
    if (std::isfinite(framebufferScale) && framebufferScale > 0.0F) {
        position.x = std::round(position.x * framebufferScale) / framebufferScale;
        position.y = std::round(position.y * framebufferScale) / framebufferScale;
    }
    return position;
}

[[nodiscard]] auto MeasureText(dgui::DguiCanvas& canvas,
                               const EditorUiPreviewTypography& typography, std::string_view text,
                               float fontSize, float uiScale) -> Result<dgui::DguiVec2> {
    const auto* font = typography.BindingForLogicalSize(fontSize);
    if (font == nullptr) {
        return Result<dgui::DguiVec2>::Err(ErrorCode::InvalidData,
                                           "Editor UI preview requested an unavailable font size",
                                           ErrorSubsystem::Editor);
    }
    return canvas.MeasureText(*font, fontSize * uiScale, text);
}

[[nodiscard]] auto DrawText(dgui::DguiCanvas& canvas, const EditorUiPreviewTypography& typography,
                            dgui::DguiVec2 position, std::string_view text, dgui::DguiColor color,
                            float fontSize, float uiScale) -> Result<void> {
    const auto* font = typography.BindingForLogicalSize(fontSize);
    if (font == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor UI preview requested an unavailable font size",
                                 ErrorSubsystem::Editor);
    }
    return canvas.AddText(*font, fontSize * uiScale,
                          SnapTextPosition(position, canvas.FramebufferScale()), color, text);
}

[[nodiscard]] auto DrawLabel(dgui::DguiCanvas& canvas, const EditorUiPreviewTypography& typography,
                             const EditorUiPreviewRect& rect, std::string_view text,
                             dgui::DguiColor color, float uiScale, float leftInset = 10.0F,
                             float fontSize = kFontChromeLabel) -> Result<void> {
    auto textSize = MeasureText(canvas, typography, text, fontSize, uiScale);
    if (textSize.IsErr()) {
        return Result<void>::Err(std::move(textSize).TakeError());
    }
    return DrawText(canvas, typography,
                    {.x = rect.x + leftInset * uiScale,
                     .y = rect.y + (rect.height - textSize.Unwrap().y) * 0.5F},
                    text, color, fontSize, uiScale);
}

[[nodiscard]] auto DrawCenteredLabel(dgui::DguiCanvas& canvas,
                                     const EditorUiPreviewTypography& typography,
                                     const EditorUiPreviewRect& rect, std::string_view text,
                                     dgui::DguiColor color, float uiScale,
                                     float fontSize = kFontChromeLabel) -> Result<void> {
    auto size = MeasureText(canvas, typography, text, fontSize, uiScale);
    if (size.IsErr()) {
        return Result<void>::Err(std::move(size).TakeError());
    }
    return DrawText(canvas, typography,
                    {.x = rect.x + (rect.width - size.Unwrap().x) * 0.5F,
                     .y = rect.y + (rect.height - size.Unwrap().y) * 0.5F},
                    text, color, fontSize, uiScale);
}

[[nodiscard]] auto ResolvePreviewChromePalette(dgui::DguiFrame& frame)
    -> Result<PreviewChromePalette> {
    const auto* ui = frame.Context().Ui();
    if (ui == nullptr || ui->theme == nullptr) {
        return Result<PreviewChromePalette>::Err(ErrorCode::InvalidData,
                                                 "Editor UI preview chrome requires theme tokens",
                                                 ErrorSubsystem::Editor);
    }

    PreviewChromePalette palette{};
    auto assign = [&](dgui::DguiColor& target, ui_theme::UiColorRole role) -> Result<void> {
        auto color = ui_theme::TryColor(*ui->theme, role);
        if (color.IsErr()) {
            return Result<void>::Err(std::move(color).TakeError());
        }
        target = dgui::PackColor(color.Unwrap());
        return Result<void>::Ok();
    };
    std::array colorResults = {
        assign(palette.background, ui_theme::UiColorRole::SurfaceChrome),
        assign(palette.globalToolbar, ui_theme::UiColorRole::SurfacePanel),
        assign(palette.toolbar, ui_theme::UiColorRole::SurfaceToolbar),
        assign(palette.raisedHover, ui_theme::UiColorRole::SurfaceRaisedHover),
        assign(palette.inset, ui_theme::UiColorRole::SurfaceInset),
        assign(palette.border, ui_theme::UiColorRole::Border),
        assign(palette.borderStrong, ui_theme::UiColorRole::BorderStrong),
        assign(palette.shadow, ui_theme::UiColorRole::NavigationShadow),
        assign(palette.text, ui_theme::UiColorRole::TextPrimary),
        assign(palette.secondary, ui_theme::UiColorRole::TextSecondary),
        assign(palette.accent, ui_theme::UiColorRole::Accent),
        assign(palette.accentHovered, ui_theme::UiColorRole::AccentHovered),
        assign(palette.surfaceSelected, ui_theme::UiColorRole::SurfaceSelected),
        assign(palette.control, ui_theme::UiColorRole::SurfaceControl),
        assign(palette.controlHover, ui_theme::UiColorRole::SurfaceControlHover),
        assign(palette.dangerHover, ui_theme::UiColorRole::DangerHovered),
        assign(palette.success, ui_theme::UiColorRole::Success),
        assign(palette.error, ui_theme::UiColorRole::Error),
    };
    for (auto& result : colorResults) {
        if (result.IsErr()) {
            return Result<PreviewChromePalette>::Err(std::move(result).TakeError());
        }
    }
    auto shadowLinear = ui_theme::TryColor(*ui->theme, ui_theme::UiColorRole::NavigationShadow);
    if (shadowLinear.IsErr()) {
        return Result<PreviewChromePalette>::Err(std::move(shadowLinear).TakeError());
    }
    palette.shadowLinear = shadowLinear.Unwrap();

    return Result<PreviewChromePalette>::Ok(palette);
}

[[nodiscard]] auto DrawAtlasIcon(dgui::DguiCanvas& canvas, const dgui::DguiContext& context,
                                 ui_theme::EditorIconRole role, const EditorUiPreviewRect& rect,
                                 dgui::DguiColor tint) -> Result<void> {
    const auto* ui = context.Ui();
    if (ui == nullptr || ui->icons == nullptr || !ui->icons->IsInitialized()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor UI preview chrome requires the icon registry",
                                 ErrorSubsystem::Editor);
    }
    auto icon = ui->icons->Icon(role);
    if (icon.IsErr()) {
        return Result<void>::Err(std::move(icon).TakeError());
    }
    const auto desc = icon.Unwrap();
    return canvas.AddImage(desc.texture, {.x = rect.x, .y = rect.y},
                           {.x = rect.x + rect.width, .y = rect.y + rect.height},
                           {.u0 = desc.uv.u0, .v0 = desc.uv.v0, .u1 = desc.uv.u1, .v1 = desc.uv.v1},
                           tint);
}

[[nodiscard]] auto ToEditorWorkspacePage(EditorUiPreviewWorkspacePage page)
    -> Result<EditorWorkspacePage> {
    switch (page) {
    case EditorUiPreviewWorkspacePage::Scene:
        return Result<EditorWorkspacePage>::Ok(EditorWorkspacePage::Scene);
    case EditorUiPreviewWorkspacePage::Materials:
        return Result<EditorWorkspacePage>::Ok(EditorWorkspacePage::Materials);
    case EditorUiPreviewWorkspacePage::Animation:
        return Result<EditorWorkspacePage>::Ok(EditorWorkspacePage::Animation);
    case EditorUiPreviewWorkspacePage::Profiler:
        return Result<EditorWorkspacePage>::Ok(EditorWorkspacePage::Profiler);
    }
    return Result<EditorWorkspacePage>::Err(ErrorCode::InvalidData,
                                            "Editor UI preview has an invalid workspace page",
                                            ErrorSubsystem::Editor);
}

[[nodiscard]] auto ToPreviewWorkspacePage(EditorWorkspacePage page)
    -> Result<EditorUiPreviewWorkspacePage> {
    switch (page) {
    case EditorWorkspacePage::Scene:
        return Result<EditorUiPreviewWorkspacePage>::Ok(EditorUiPreviewWorkspacePage::Scene);
    case EditorWorkspacePage::Materials:
        return Result<EditorUiPreviewWorkspacePage>::Ok(EditorUiPreviewWorkspacePage::Materials);
    case EditorWorkspacePage::Animation:
        return Result<EditorUiPreviewWorkspacePage>::Ok(EditorUiPreviewWorkspacePage::Animation);
    case EditorWorkspacePage::Profiler:
        return Result<EditorUiPreviewWorkspacePage>::Ok(EditorUiPreviewWorkspacePage::Profiler);
    }
    return Result<EditorUiPreviewWorkspacePage>::Err(
        ErrorCode::InvalidData, "Editor global toolbar returned an invalid workspace page",
        ErrorSubsystem::Editor);
}

[[nodiscard]] auto ToEditorUiScaleChoice(EditorUiPreviewScaleMode mode)
    -> Result<EditorUiScaleChoice> {
    switch (mode) {
    case EditorUiPreviewScaleMode::Auto:
        return Result<EditorUiScaleChoice>::Ok(EditorUiScaleChoice::Auto);
    case EditorUiPreviewScaleMode::Percent100:
        return Result<EditorUiScaleChoice>::Ok(EditorUiScaleChoice::Percent100);
    case EditorUiPreviewScaleMode::Percent125:
        return Result<EditorUiScaleChoice>::Ok(EditorUiScaleChoice::Percent125);
    case EditorUiPreviewScaleMode::Percent150:
        return Result<EditorUiScaleChoice>::Ok(EditorUiScaleChoice::Percent150);
    }
    return Result<EditorUiScaleChoice>::Err(ErrorCode::InvalidData,
                                            "Editor UI preview has an invalid UI scale mode",
                                            ErrorSubsystem::Editor);
}

[[nodiscard]] auto ToPreviewUiScaleMode(EditorUiScaleChoice choice)
    -> Result<EditorUiPreviewScaleMode> {
    switch (choice) {
    case EditorUiScaleChoice::Auto:
        return Result<EditorUiPreviewScaleMode>::Ok(EditorUiPreviewScaleMode::Auto);
    case EditorUiScaleChoice::Percent100:
        return Result<EditorUiPreviewScaleMode>::Ok(EditorUiPreviewScaleMode::Percent100);
    case EditorUiScaleChoice::Percent125:
        return Result<EditorUiPreviewScaleMode>::Ok(EditorUiPreviewScaleMode::Percent125);
    case EditorUiScaleChoice::Percent150:
        return Result<EditorUiPreviewScaleMode>::Ok(EditorUiPreviewScaleMode::Percent150);
    }
    return Result<EditorUiPreviewScaleMode>::Err(
        ErrorCode::InvalidData, "Editor global toolbar returned an invalid UI scale choice",
        ErrorSubsystem::Editor);
}

[[nodiscard]] auto DrawGlobalToolbarAdapter(dgui::DguiFrame& frame, dgui::DguiCanvas& canvas,
                                            const EditorUiPreviewRect& toolbar,
                                            const PreviewChromePalette& palette,
                                            const EditorUiPreviewTypography& typography,
                                            EditorUiPreviewSurfaceState& state,
                                            EditorUiPreviewScaleMode& scaleMode, float uiScale,
                                            bool interactionEnabled) -> Result<void> {
    if (state.selectedDebugConfiguration >
        static_cast<std::size_t>(EditorBuildConfiguration::Release)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor UI preview has an invalid debug configuration",
                                 ErrorSubsystem::Editor);
    }
    const auto* labelFont = typography.BindingForLogicalSize(kFontChromeLabel);
    const auto* annotationFont = typography.BindingForLogicalSize(kFontChromeAnnotation);
    if (labelFont == nullptr || annotationFont == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor UI preview global toolbar requires its baked fonts",
                                 ErrorSubsystem::Editor);
    }
    auto activePage = ToEditorWorkspacePage(state.activeWorkspacePage);
    if (activePage.IsErr()) {
        return Result<void>::Err(std::move(activePage).TakeError());
    }
    auto activeScaleChoice = ToEditorUiScaleChoice(scaleMode);
    if (activeScaleChoice.IsErr()) {
        return Result<void>::Err(std::move(activeScaleChoice).TakeError());
    }

    auto surface = DrawEditorGlobalToolbar(
        frame, canvas,
        {.rect = ToDguiRect(toolbar),
         .model = {.activePage = activePage.Unwrap(),
                   .buildConfiguration =
                       static_cast<EditorBuildConfiguration>(state.selectedDebugConfiguration),
                   .uiScaleChoice = activeScaleChoice.Unwrap(),
                   .debugSessionActive = state.debugSessionActive},
         .fonts = {.label = *labelFont, .annotation = *annotationFont},
         .style = {.background = palette.globalToolbar,
                   .raisedHover = palette.raisedHover,
                   .inset = palette.inset,
                   .border = palette.border,
                   .text = palette.text,
                   .secondary = palette.secondary,
                   .accent = palette.accent,
                   .surfaceSelected = palette.surfaceSelected,
                   .success = palette.success,
                   .error = palette.error},
         .uiScale = uiScale,
         .interactionEnabled = interactionEnabled});
    if (surface.IsErr()) {
        return Result<void>::Err(std::move(surface).TakeError());
    }

    for (const EditorGlobalToolbarIntent& intent : surface.Unwrap().intents) {
        if (const auto* page = std::get_if<EditorSelectWorkspacePageIntent>(&intent)) {
            auto previewPage = ToPreviewWorkspacePage(page->page);
            if (previewPage.IsErr()) {
                return Result<void>::Err(std::move(previewPage).TakeError());
            }
            state.activeWorkspacePage = previewPage.Unwrap();
        } else if (std::holds_alternative<EditorToggleDebugSessionIntent>(intent)) {
            state.debugSessionActive = !state.debugSessionActive;
        } else if (const auto* configuration =
                       std::get_if<EditorSelectBuildConfigurationIntent>(&intent)) {
            state.selectedDebugConfiguration =
                static_cast<std::size_t>(configuration->configuration);
        } else if (const auto* scale = std::get_if<EditorSelectUiScaleIntent>(&intent)) {
            auto previewScale = ToPreviewUiScaleMode(scale->choice);
            if (previewScale.IsErr()) {
                return Result<void>::Err(std::move(previewScale).TakeError());
            }
            scaleMode = previewScale.Unwrap();
        } else if (std::holds_alternative<EditorGlobalCommandIntent>(intent)) {
            // G3 is a visual-interaction preview. Product command dispatch is intentionally
            // owned by the eventual editor shell adapter, not simulated inside this surface.
        }
    }
    return Result<void>::Ok();
}

struct PreviewChromeInteractions {
    dgui::DguiHitTargetResult project{};
    dgui::DguiHitTargetResult minimize{};
    dgui::DguiHitTargetResult maximize{};
    dgui::DguiHitTargetResult close{};
};

[[nodiscard]] auto ResolveChromeInteractions(dgui::DguiCanvas& canvas,
                                             const PreviewChromeGeometry& chrome,
                                             bool interactionEnabled)
    -> Result<PreviewChromeInteractions> {
    PreviewChromeInteractions interactions{};
    struct Target {
        std::string_view id;
        const EditorUiPreviewRect* rect = nullptr;
        dgui::DguiHitTargetResult* output = nullptr;
    };
    const std::array targets{
        Target{"preview.chrome.project", &chrome.project, &interactions.project},
        Target{"preview.chrome.minimize", &chrome.minimize, &interactions.minimize},
        Target{"preview.chrome.maximize", &chrome.maximize, &interactions.maximize},
        Target{"preview.chrome.close", &chrome.close, &interactions.close},
    };
    for (const auto& target : targets) {
        auto interaction = canvas.HitTarget({.id = {.value = target.id},
                                             .rect = ToDguiRect(*target.rect),
                                             .disabled = !interactionEnabled});
        if (interaction.IsErr()) {
            return Result<PreviewChromeInteractions>::Err(std::move(interaction).TakeError());
        }
        *target.output = interaction.Unwrap();
    }
    return Result<PreviewChromeInteractions>::Ok(interactions);
}

[[nodiscard]] auto DrawChromeAssets(dgui::DguiFrame& frame, dgui::DguiCanvas& canvas,
                                    const PreviewChromeGeometry& chrome,
                                    const PreviewChromeInteractions& interactions,
                                    const PreviewChromePalette& palette, bool maximized,
                                    float uiScale) -> Result<void> {
    const auto& context = frame.Context();

    if (interactions.minimize.hovered) {
        auto hover = canvas.AddRectFilled(ToMin(chrome.minimize), ToMax(chrome.minimize),
                                          palette.controlHover);
        if (hover.IsErr()) {
            return hover;
        }
    }
    if (interactions.maximize.hovered) {
        auto hover = canvas.AddRectFilled(ToMin(chrome.maximize), ToMax(chrome.maximize),
                                          palette.controlHover);
        if (hover.IsErr()) {
            return hover;
        }
    }
    if (interactions.close.hovered) {
        auto hover =
            canvas.AddRectFilled(ToMin(chrome.close), ToMax(chrome.close), palette.dangerHover);
        if (hover.IsErr()) {
            return hover;
        }
    }

    const dgui::DguiColor minimizeTint =
        interactions.minimize.hovered ? palette.text : palette.secondary;
    const dgui::DguiColor maximizeTint =
        interactions.maximize.hovered ? palette.text : palette.secondary;
    const dgui::DguiColor closeTint = interactions.close.hovered ? palette.text : palette.secondary;

    const std::array brandIcons{
        std::pair{
            ui_theme::EditorIconRole::DuctLogo,
            EditorUiPreviewRect{7.0F * uiScale, 10.0F * uiScale, 24.0F * uiScale, 24.0F * uiScale}},
        std::pair{ui_theme::EditorIconRole::DuctEditorWordmark,
                  EditorUiPreviewRect{38.0F * uiScale, 13.0F * uiScale, 120.0F * uiScale,
                                      18.0F * uiScale}},
    };
    for (const auto& [role, rect] : brandIcons) {
        auto drawn = DrawAtlasIcon(canvas, context, role, rect, 0xFFFFFFFFU);
        if (drawn.IsErr()) {
            return drawn;
        }
    }
    const float separatorX = std::floor(chrome.brand.x + chrome.brand.width);
    auto brandDivider = editor_widgets::DrawDuctCompactDivider(
        canvas, {.orientation = editor_widgets::DuctCompactDividerOrientation::Vertical,
                 .position = separatorX,
                 .start = chrome.brand.y,
                 .end = chrome.brand.y + chrome.brand.height,
                 .baseColor = palette.background});
    if (brandDivider.IsErr()) {
        return brandDivider;
    }

    const bool projectHovered = interactions.project.hovered;
    const dgui::DguiColor projectIconTint = WithAlpha(
        projectHovered ? palette.accentHovered : palette.accent, projectHovered ? 240 : 205);
    auto projectIcon =
        DrawAtlasIcon(canvas, context, ui_theme::EditorIconRole::EditorProject,
                      {chrome.project.x + 9.0F * uiScale, chrome.project.y + 8.0F * uiScale,
                       16.0F * uiScale, 16.0F * uiScale},
                      projectIconTint);
    if (projectIcon.IsErr()) {
        return projectIcon;
    }
    auto projectChevron =
        DrawAtlasIcon(canvas, context, ui_theme::EditorIconRole::EditorChevronDown,
                      {chrome.project.x + chrome.project.width - 20.0F * uiScale,
                       chrome.project.y + 10.0F * uiScale, 12.0F * uiScale, 12.0F * uiScale},
                      projectHovered ? palette.text : palette.secondary);
    if (projectChevron.IsErr()) {
        return projectChevron;
    }

    const auto centeredIconRect = [uiScale](const EditorUiPreviewRect& button) {
        const float iconSize = 20.0F * uiScale;
        return EditorUiPreviewRect{
            .x = button.x + (button.width - iconSize) * 0.5F,
            .y = button.y + (button.height - iconSize) * 0.5F,
            .width = iconSize,
            .height = iconSize,
        };
    };
    auto minimize = DrawAtlasIcon(canvas, context, ui_theme::EditorIconRole::ChromeMinimize,
                                  centeredIconRect(chrome.minimize), minimizeTint);
    if (minimize.IsErr()) {
        return minimize;
    }
    auto maximize = DrawAtlasIcon(canvas, context,
                                  maximized ? ui_theme::EditorIconRole::ChromeUnmaximize
                                            : ui_theme::EditorIconRole::ChromeMaximize,
                                  centeredIconRect(chrome.maximize), maximizeTint);
    if (maximize.IsErr()) {
        return maximize;
    }
    return DrawAtlasIcon(canvas, context, ui_theme::EditorIconRole::ChromeClose,
                         centeredIconRect(chrome.close), closeTint);
}

} // namespace

auto DrawEditorUiPreviewSurface(app::EngineContext& engine,
                                EditorChromeController& chromeController,
                                dgui::DguiFrame& dguiFrame, EditorUiPreviewScaleMode& scaleMode,
                                float effectiveDpiScale, bool interactionEnabled,
                                EditorUiPreviewSession& session) -> Result<void> {
    if (engine.window == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "Editor UI preview requires a window",
                                 ErrorSubsystem::Editor);
    }

    auto logicalSize = engine.window->GetLogicalSize();
    if (logicalSize.IsErr()) {
        return duct::PropagateError(std::move(logicalSize).TakeError(),
                                    "Editor UI preview logical window size");
    }
    const float windowWidth = static_cast<float>(logicalSize.Unwrap().first);
    const float windowHeight = static_cast<float>(logicalSize.Unwrap().second);
    auto systemScale = engine.window->GetDisplayScale();
    if (systemScale.IsErr()) {
        return duct::PropagateError(std::move(systemScale).TakeError(),
                                    "Editor UI preview system scale");
    }
    if (!std::isfinite(effectiveDpiScale) || effectiveDpiScale <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor UI preview effective scale must be positive",
                                 ErrorSubsystem::Editor);
    }
    const float uiScale = effectiveDpiScale / systemScale.Unwrap();
    auto scaledMetrics = ScaleEditorUiPreviewMetrics(EditorUiPreviewMetrics{}, uiScale);
    if (scaledMetrics.IsErr()) {
        return Result<void>::Err(std::move(scaledMetrics).TakeError());
    }
    auto layoutResult =
        BuildEditorUiPreviewLayout(windowWidth, windowHeight, scaledMetrics.Unwrap());
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = std::move(layoutResult).Unwrap();
    auto workspaceLayoutResult =
        BuildEditorUiPreviewLayout(windowWidth / uiScale, windowHeight / uiScale);
    if (workspaceLayoutResult.IsErr()) {
        return Result<void>::Err(std::move(workspaceLayoutResult).TakeError());
    }
    const auto workspaceLayout = std::move(workspaceLayoutResult).Unwrap();
    const auto chromeGeometry = BuildChromeGeometry(windowWidth, uiScale);
    auto hitTest =
        SubmitChromeHitTest(*engine.window, chromeController, windowWidth, chromeGeometry);
    if (hitTest.IsErr()) {
        return hitTest;
    }

    auto windowResult = dgui::DguiWindowScope::Begin(
        dguiFrame, {.stableId = "duct.editor.ui_preview",
                    .title = "Editor UI Preview",
                    .placement = dgui::DguiWindowPlacement::MainViewportOverlay,
                    .overlayHeight = windowHeight,
                    .noSavedState = true,
                    .noBackground = true,
                    .noTitleBar = true,
                    .noCollapse = true,
                    .noResize = true,
                    .noMove = true,
                    .noBringToFront = true,
                    .noNavigation = true,
                    .noScrollbar = true,
                    .noScrollWithMouse = true,
                    .noWindowBorder = true});
    if (windowResult.IsErr()) {
        return Result<void>::Err(std::move(windowResult).TakeError());
    }
    auto window = std::move(windowResult).Unwrap();
    if (!window.IsVisible()) {
        return window.End();
    }

    auto canvasResult = dgui::DguiCanvas::Create(dguiFrame);
    if (canvasResult.IsErr()) {
        return Result<void>::Err(std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto chromeInteractions = ResolveChromeInteractions(canvas, chromeGeometry, interactionEnabled);
    if (chromeInteractions.IsErr()) {
        return Result<void>::Err(std::move(chromeInteractions).TakeError());
    }
    const auto interactions = chromeInteractions.Unwrap();

    auto chromePaletteResult = ResolvePreviewChromePalette(dguiFrame);
    if (chromePaletteResult.IsErr()) {
        return Result<void>::Err(std::move(chromePaletteResult).TakeError());
    }
    const auto chromePalette = chromePaletteResult.Unwrap();
    auto typographyResult = ResolveEditorUiPreviewTypography(dguiFrame.Context());
    if (typographyResult.IsErr()) {
        return Result<void>::Err(std::move(typographyResult).TakeError());
    }
    const auto typography = typographyResult.Unwrap();
    auto background =
        canvas.AddRectFilled({0.0F, 0.0F}, {windowWidth, windowHeight}, chromePalette.background);
    if (background.IsErr()) {
        return background;
    }
    auto titleBar = FillChromeRegion(canvas, layout.titleBar, chromePalette.background);
    if (titleBar.IsErr()) {
        return titleBar;
    }

    const bool projectHovered = interactions.project.hovered;
    auto projectFill = canvas.AddRectFilled(
        ToMin(chromeGeometry.project), ToMax(chromeGeometry.project),
        projectHovered ? chromePalette.controlHover : chromePalette.control, 1.5F);
    if (projectFill.IsErr()) {
        return projectFill;
    }
    auto projectBorder =
        canvas.AddRect(ToMin(chromeGeometry.project), ToMax(chromeGeometry.project),
                       WithAlpha(chromePalette.border, 170), 1.5F);
    if (projectBorder.IsErr()) {
        return projectBorder;
    }
    auto menuLabel =
        DrawLabel(canvas, typography, chromeGeometry.menus,
                  "File   Edit   Create   Scene   Build   Debug   Tools   Window   Help",
                  chromePalette.secondary, uiScale,
                  kEditorShellPrimaryContentX * uiScale - chromeGeometry.menus.x);
    if (menuLabel.IsErr()) {
        return menuLabel;
    }
    auto documentLabel = DrawCenteredLabel(canvas, typography, chromeGeometry.document,
                                           "foundry_blockout.ductscene  *", chromePalette.secondary,
                                           uiScale, kFontChromeTitle);
    if (documentLabel.IsErr()) {
        return documentLabel;
    }
    auto projectLabel = DrawLabel(canvas, typography, chromeGeometry.project, "Foundry Prototype",
                                  chromePalette.text, uiScale, 31.0F, 12.0F);
    if (projectLabel.IsErr()) {
        return projectLabel;
    }

    auto globalToolbar =
        DrawGlobalToolbarAdapter(dguiFrame, canvas, layout.globalToolbar, chromePalette, typography,
                                 session.surface, scaleMode, uiScale, interactionEnabled);
    if (globalToolbar.IsErr()) {
        return globalToolbar;
    }
    auto workspace = DrawEditorUiPreviewWorkspace(dguiFrame, workspaceLayout,
                                                  session.surface.activeWorkspacePage, uiScale,
                                                  interactionEnabled, session.workspace);
    if (workspace.IsErr()) {
        return workspace;
    }
    auto maximizedResult = engine.window->IsMaximized();
    if (maximizedResult.IsErr()) {
        return Result<void>::Err(std::move(maximizedResult).TakeError());
    }
    auto chromeAssets = DrawChromeAssets(dguiFrame, canvas, chromeGeometry, interactions,
                                         chromePalette, maximizedResult.Unwrap(), uiScale);
    if (chromeAssets.IsErr()) {
        return chromeAssets;
    }

    const bool maximized = maximizedResult.Unwrap();
    const float outlineRounding = maximized ? 0.0F : 8.0F;
    auto outerOutline = canvas.AddRect({0.5F, 0.5F}, {windowWidth - 0.5F, windowHeight - 0.5F},
                                       WithAlpha(chromePalette.border, 180), outlineRounding, 0.5F);
    if (outerOutline.IsErr()) {
        return outerOutline;
    }
    auto innerOutline =
        canvas.AddRect({1.5F, 1.5F}, {windowWidth - 1.5F, windowHeight - 1.5F},
                       WithAlpha(chromePalette.border, 48),
                       maximized ? 0.0F : std::max(0.0F, outlineRounding - 1.0F), 0.5F);
    if (innerOutline.IsErr()) {
        return innerOutline;
    }

    Result<void> chromeAction = Result<void>::Ok();
    if (interactions.minimize.pressed) {
        chromeAction = chromeController.Minimize(*engine.window);
    }
    if (chromeAction.IsOk() && interactions.maximize.pressed) {
        auto capabilities = engine.window->GetChromeCapabilities();
        if (capabilities.IsErr()) {
            chromeAction = Result<void>::Err(std::move(capabilities).TakeError());
        } else if (capabilities.Unwrap().maximizeButtonActionOwner ==
                   platform::WindowMaximizeButtonActionOwner::Client) {
            chromeAction = chromeController.MaximizeOrRestore(*engine.window);
        }
    }
    if (chromeAction.IsOk() && interactions.close.pressed) {
        chromeAction = chromeController.RequestClose(*engine.window);
    }
    auto windowEnd = window.End();
    if (windowEnd.IsErr()) {
        return windowEnd;
    }
    return chromeAction;
}

} // namespace duct::editor
