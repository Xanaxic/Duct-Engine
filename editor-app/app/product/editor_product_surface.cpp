#include "editor-app/app/product/editor_product_surface.h"

#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "editor-app/app/product/composition/editor_product_layout.h"
#include "editor-app/app/product/composition/editor_product_main_menu.h"
#include "editor-app/app/product/composition/editor_scene_product_units.h"
#include "editor-app/app/product/development/editor_asset_browser_visual_review.h"
#include "editor-app/app/product/development/editor_console_visual_review.h"
#include "editor-app/app/product/development/editor_scene_visual_review.h"
#include "editor-app/app/product/dispatch/editor_asset_browser_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_hierarchy_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_route.h"
#include "editor-app/app/product/dispatch/editor_output_log_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_scene_controls_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_scene_intent_dispatcher.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
#include "editor-app/app/product/projection/editor_hierarchy_projector.h"
#include "editor-app/app/product/projection/editor_inspector_projector.h"
#include "editor-app/app/product/projection/editor_output_log_projector.h"
#include "editor-app/app/product/projection/editor_scene_controls_projector.h"
#include "editor-app/app/product/projection/editor_scene_projector.h"
#include "editor-app/app/workbench/command/editor_command_router.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workspace/editor_scene_pane_frame_context.h"
#include "editor-app/app/workspace/editor_workspace_composition.h"
#include "editor-app/app/workspace/editor_workspace_session.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/core/log/recent_log.h"
#include "engine/platform/window.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_framework/editor_services.h"
#include "engine/ui/editor_surfaces/editor_context_toolbar_surface.h"
#include "engine/ui/editor_surfaces/editor_global_toolbar_surface.h"
#include "engine/ui/editor_surfaces/editor_status_bar_surface.h"
#include "engine/ui/editor_surfaces/editor_surface_availability.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_compact_divider.h"
#include "engine/ui/editor_widgets/duct_pane_tab_style.h"
#include "engine/ui/editor_widgets/duct_structured_modal.h"
#include "engine/ui/editor_widgets/duct_window_chrome.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace duct::editor {

namespace {

constexpr log::Category kLogCategory{"EditorProductSurface"};
constexpr float kPrimaryDividerX = 167.0F;
constexpr float kPrimaryContentX = 177.0F;

enum class ProductWindowAction : std::uint8_t {
    None,
    Minimize,
    MaximizeOrRestore,
    Close,
};

struct ProductPalette {
    dgui::DguiColor chrome = 0;
    dgui::DguiColor canvas = 0;
    dgui::DguiColor browser = 0;
    dgui::DguiColor panel = 0;
    dgui::DguiColor contextToolbar = 0;
    dgui::DguiColor toolbar = 0;
    dgui::DguiColor raised = 0;
    dgui::DguiColor raisedHover = 0;
    dgui::DguiColor control = 0;
    dgui::DguiColor controlHover = 0;
    dgui::DguiColor inset = 0;
    dgui::DguiColor thumbnail = 0;
    dgui::DguiColor popup = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor borderStrong = 0;
    dgui::DguiColor divider = 0;
    dgui::DguiColor text = 0;
    dgui::DguiColor textSecondary = 0;
    dgui::DguiColor textMuted = 0;
    dgui::DguiColor textOnAccent = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor accentHigh = 0;
    dgui::DguiColor accentBorder = 0;
    dgui::DguiColor surfaceActive = 0;
    dgui::DguiColor surfaceSelected = 0;
    dgui::DguiColor shadow = 0;
    dgui::DguiColor success = 0;
    dgui::DguiColor warning = 0;
    dgui::DguiColor error = 0;
    dgui::DguiColor dangerHover = 0;
};

struct ProductChromeGeometry {
    float primaryDividerX = 0.0F;
    float primaryContentX = 0.0F;
    dgui::DguiRect brand{};
    dgui::DguiRect menus{};
    dgui::DguiRect document{};
    dgui::DguiRect project{};
    dgui::DguiRect minimize{};
    dgui::DguiRect maximize{};
    dgui::DguiRect close{};
};

struct ProductChromeInteractions {
    dgui::DguiHitTargetResult project{};
    dgui::DguiHitTargetResult windowMenu{};
    dgui::DguiRect windowMenuRect{};
};

struct ProductUiState {
    EditorWorkspacePage activePage = EditorWorkspacePage::Scene;
    EditorBuildConfiguration buildConfiguration = EditorBuildConfiguration::Debug;
    ui_runtime::UiUserScale uiScale = ui_runtime::UiUserScale::Percent100;
    EditorSceneControlsUiState sceneControls{};
    EditorSceneViewportUiState viewport{};
    EditorHierarchyUiState hierarchy{};
    EditorInspectorUiState inspector{};
    EditorAssetBrowserProductState assetBrowser{};
    EditorOutputLogUiState outputLog{};
    std::optional<EditorConsoleVisualReview> consoleVisualReview{};
    std::optional<EditorSceneVisualReview> sceneVisualReview{};
    std::optional<EditorAssetBrowserVisualReview> assetBrowserVisualReview{};
};

struct PendingWorkspaceGeometry {
    std::optional<EditorWorkspaceGeometry> geometry{};
    std::uint64_t generation = 0;
};

struct PendingProductFrame {
    std::optional<EditorSceneProjection> scene{};
    std::optional<EditorHierarchyProjection> hierarchy{};
    std::optional<EditorInspectorProjection> inspector{};
    std::optional<EditorAssetBrowserProjection> assetBrowser{};
    std::optional<EditorOutputLogProjection> outputLog{};
    std::vector<EditorProductMainMenuIntent> mainMenuIntents{};
    EditorWorkspacePage mainMenuPage = EditorWorkspacePage::Scene;
    std::vector<EditorGlobalToolbarIntent> globalIntents{};
    std::vector<EditorContextToolbarIntent> contextIntents{};
    std::optional<EditorSceneProductUnitsResult> sceneUnits{};
    EditorScenePaneIntentCollector paneIntents{};
    std::vector<EditorWorkspaceIntent> workspaceIntents{};
    PendingWorkspaceGeometry workspaceGeometry{};
    EditorProductLayout productLayout{};
    ProductWindowAction windowAction = ProductWindowAction::None;
    bool resetConfirmed = false;
    bool resetCancelled = false;
};

template <typename T> [[nodiscard]] auto InvalidState(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto RequestedContextDeckExpansion(const EditorToolboxIntent& intent) noexcept
    -> std::optional<bool> {
    if (const auto* open = std::get_if<EditorSetToolboxContextDeckOpenIntent>(&intent)) {
        return open->open;
    }
    const auto* deck = std::get_if<EditorSceneContextDeckIntent>(&intent);
    if (deck != nullptr && std::holds_alternative<EditorCollapseSceneContextDeckIntent>(*deck)) {
        return false;
    }
    return std::nullopt;
}

[[nodiscard]] auto Srgb(std::uint8_t red, std::uint8_t green, std::uint8_t blue,
                        std::uint8_t alpha = 255) noexcept -> dgui::DguiColor {
    return dgui::PackColor(
        ui_theme::MakeLinearColorFromSrgb8(red, green, blue, static_cast<float>(alpha) / 255.0F));
}

[[nodiscard]] auto BuildProductPalette(const EditorProductResolvedStyle& style)
    -> Result<ProductPalette> {
    ProductPalette palette{};
    const auto assign = [&](dgui::DguiColor& target, ui_theme::UiColorRole role) -> Result<void> {
        DUCT_TRY_ASSIGN(target, style.Color(role));
        return Result<void>::Ok();
    };
    DUCT_TRY(assign(palette.chrome, ui_theme::UiColorRole::SurfaceChrome));
    DUCT_TRY(assign(palette.canvas, ui_theme::UiColorRole::SurfaceCanvas));
    DUCT_TRY(assign(palette.browser, ui_theme::UiColorRole::SurfacePreview));
    DUCT_TRY(assign(palette.panel, ui_theme::UiColorRole::SurfacePanel));
    DUCT_TRY(assign(palette.contextToolbar, ui_theme::UiColorRole::SurfaceMetadata));
    DUCT_TRY(assign(palette.toolbar, ui_theme::UiColorRole::SurfaceToolbar));
    DUCT_TRY(assign(palette.raised, ui_theme::UiColorRole::SurfaceRaised));
    DUCT_TRY(assign(palette.raisedHover, ui_theme::UiColorRole::SurfaceRaisedHover));
    DUCT_TRY(assign(palette.control, ui_theme::UiColorRole::SurfaceControl));
    DUCT_TRY(assign(palette.controlHover, ui_theme::UiColorRole::SurfaceControlHover));
    DUCT_TRY(assign(palette.inset, ui_theme::UiColorRole::SurfaceInset));
    DUCT_TRY(assign(palette.thumbnail, ui_theme::UiColorRole::SurfaceThumbnail));
    DUCT_TRY(assign(palette.popup, ui_theme::UiColorRole::SurfacePopup));
    DUCT_TRY(assign(palette.border, ui_theme::UiColorRole::Border));
    DUCT_TRY(assign(palette.borderStrong, ui_theme::UiColorRole::BorderStrong));
    DUCT_TRY(assign(palette.divider, ui_theme::UiColorRole::Divider));
    DUCT_TRY(assign(palette.text, ui_theme::UiColorRole::TextPrimary));
    DUCT_TRY(assign(palette.textSecondary, ui_theme::UiColorRole::TextSecondary));
    DUCT_TRY(assign(palette.textMuted, ui_theme::UiColorRole::TextDisabled));
    DUCT_TRY(assign(palette.textOnAccent, ui_theme::UiColorRole::TextOnAccent));
    DUCT_TRY(assign(palette.accent, ui_theme::UiColorRole::Accent));
    DUCT_TRY(assign(palette.accentHigh, ui_theme::UiColorRole::AccentHovered));
    DUCT_TRY(assign(palette.accentBorder, ui_theme::UiColorRole::AccentActive));
    DUCT_TRY(assign(palette.surfaceActive, ui_theme::UiColorRole::SurfaceActive));
    DUCT_TRY(assign(palette.surfaceSelected, ui_theme::UiColorRole::SurfaceSelected));
    DUCT_TRY(assign(palette.shadow, ui_theme::UiColorRole::NavigationShadow));
    DUCT_TRY(assign(palette.success, ui_theme::UiColorRole::Success));
    DUCT_TRY(assign(palette.warning, ui_theme::UiColorRole::Warning));
    DUCT_TRY(assign(palette.error, ui_theme::UiColorRole::Error));
    DUCT_TRY(assign(palette.dangerHover, ui_theme::UiColorRole::DangerHovered));
    return Result<ProductPalette>::Ok(palette);
}

[[nodiscard]] auto ToDguiRect(const EditorWorkspaceLogicalRect& rect) noexcept -> dgui::DguiRect {
    return {
        .min = {.x = rect.x, .y = rect.y},
        .max = {.x = rect.x + rect.width, .y = rect.y + rect.height},
    };
}

[[nodiscard]] auto BuildContextToolbarStyle(const ProductPalette& palette) noexcept
    -> EditorContextToolbarStyle {
    return {.background = palette.contextToolbar,
            .dividerBase = palette.toolbar,
            .raised = palette.raised,
            .raisedHover = palette.raisedHover,
            .inset = palette.inset,
            .border = palette.border,
            .text = palette.text,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted,
            .accent = palette.accent,
            .surfaceSelected = palette.surfaceSelected};
}

[[nodiscard]] auto BuildToolboxStyle(const ProductPalette& palette) noexcept -> EditorToolboxStyle {
    return {.toolRail = {.surface = palette.toolbar,
                         .selectedSurface = palette.surfaceSelected,
                         .accent = palette.accent,
                         .primaryText = palette.text,
                         .secondaryText = palette.textSecondary,
                         .mutedText = palette.textMuted,
                         .tooltipSurface = dgui::WithAlpha(palette.popup, 248),
                         .tooltipBorder = dgui::WithAlpha(palette.borderStrong, 210),
                         .tooltipShortcut = palette.accentHigh},
            .contextDeck = {.panel = palette.panel,
                            .header = palette.toolbar,
                            .headerShadow = palette.shadow,
                            .raised = palette.raised,
                            .raisedHover = palette.raisedHover,
                            .surfaceSelected = palette.surfaceSelected,
                            .control = palette.control,
                            .controlHover = palette.controlHover,
                            .inset = palette.inset,
                            .border = palette.border,
                            .borderStrong = palette.borderStrong,
                            .accent = palette.accent,
                            .accentHigh = palette.accentHigh,
                            .accentBorder = palette.accentBorder,
                            .axisText = {palette.accent, Srgb(104, 160, 108), Srgb(98, 130, 186)},
                            .text = palette.text,
                            .textSecondary = palette.textSecondary,
                            .textMuted = palette.textMuted,
                            .textOnAccent = palette.textOnAccent}};
}

[[nodiscard]] auto BuildViewportStyle(const ProductPalette& palette) noexcept
    -> EditorSceneViewportStyle {
    return {.canvas = palette.canvas,
            .borderStrong = palette.borderStrong,
            .text = palette.text,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted,
            .accent = palette.accent,
            .accentHigh = palette.accentHigh,
            .shadow = palette.shadow,
            .success = palette.success,
            .warning = palette.warning,
            .error = palette.error};
}

[[nodiscard]] auto BuildHierarchyStyle(const ProductPalette& palette) noexcept
    -> EditorSceneHierarchyStyle {
    return {.panel = palette.browser,
            .header = palette.toolbar,
            .headerShadow = palette.shadow,
            .border = palette.border,
            .raisedHover = palette.raisedHover,
            .tabSelected = palette.surfaceActive,
            .surfaceSelected = palette.surfaceSelected,
            .accent = palette.accent,
            .text = palette.text,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted};
}

[[nodiscard]] auto BuildInspectorStyle(const ProductPalette& palette) noexcept
    -> EditorInspectorStyle {
    return {
        .panel = palette.panel,
        .toolbar = palette.toolbar,
        .border = palette.border,
        .borderStrong = palette.borderStrong,
        .surfaceActive = palette.surfaceActive,
        .raised = palette.raised,
        .headerShadow = palette.shadow,
        .sectionShadow = Srgb(0, 0, 0),
        .accent = palette.accent,
        .accentHigh = palette.accentHigh,
        .text = palette.text,
        .textSecondary = palette.textSecondary,
        .textMuted = palette.textMuted,
        .axisColors = {palette.accent, Srgb(104, 160, 108), Srgb(98, 130, 186)},
        .meshGradient = {Srgb(101, 112, 113), Srgb(48, 55, 56), Srgb(25, 29, 30), Srgb(62, 70, 71)},
        .materialBase = Srgb(53, 51, 47),
        .materialMid = Srgb(91, 87, 78),
        .materialHighlight = Srgb(145, 140, 125),
        .materialOutline = Srgb(118, 115, 105)};
}

[[nodiscard]] auto BuildAssetBrowserStyle(const ProductPalette& palette) noexcept
    -> EditorAssetBrowserStyle {
    return {.canvas = palette.canvas,
            .browser = palette.browser,
            .toolbar = palette.toolbar,
            .raised = palette.raised,
            .raisedHover = palette.raisedHover,
            .control = palette.control,
            .thumbnail = palette.thumbnail,
            .popup = palette.popup,
            .border = palette.border,
            .borderStrong = palette.borderStrong,
            .divider = palette.divider,
            .text = palette.text,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted,
            .accent = palette.accent,
            .accentHigh = palette.accentHigh,
            .surfaceSelected = palette.surfaceSelected,
            .folder = Srgb(201, 164, 73),
            .meshStrip = Srgb(91, 132, 172, 200),
            .prefabStrip = Srgb(79, 163, 160, 200),
            .materialBase = Srgb(25, 25, 23),
            .materialMid = Srgb(58, 58, 54),
            .materialHighlight = Srgb(112, 112, 105),
            .textureNeutral = Srgb(66, 61, 53)};
}

[[nodiscard]] auto BuildWorkTrayStyle(const ProductPalette& palette) noexcept
    -> EditorWorkTrayStyle {
    return {.canvas = palette.canvas,
            .browser = palette.browser,
            .panel = palette.panel,
            .toolbar = palette.toolbar,
            .raised = palette.raised,
            .raisedHover = palette.raisedHover,
            .inset = palette.inset,
            .border = palette.border,
            .borderStrong = palette.borderStrong,
            .divider = palette.divider,
            .shadow = palette.shadow,
            .text = palette.text,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted,
            .accent = palette.accent,
            .accentHigh = palette.accentHigh,
            .surfaceSelected = palette.surfaceSelected,
            .warning = palette.warning,
            .error = palette.error,
            .success = palette.success};
}

[[nodiscard]] auto BuildSceneProductUnitsStyle(const ProductPalette& palette)
    -> EditorSceneProductUnitsStyle {
    return {.toolbox = BuildToolboxStyle(palette),
            .viewport = BuildViewportStyle(palette),
            .hierarchy = BuildHierarchyStyle(palette),
            .inspector = BuildInspectorStyle(palette),
            .assetBrowser = BuildAssetBrowserStyle(palette),
            .workTray = BuildWorkTrayStyle(palette)};
}

[[nodiscard]] auto BuildStatusBarStyle(const ProductPalette& palette) noexcept
    -> EditorStatusBarStyle {
    return {.chrome = palette.chrome,
            .borderStrong = palette.borderStrong,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted,
            .textSubdued = Srgb(130, 138, 140),
            .textStandard = Srgb(170, 177, 179),
            .textStrong = Srgb(190, 197, 199),
            .success = palette.success,
            .warning = palette.warning,
            .error = palette.error};
}

[[nodiscard]] auto BuildChromeGeometry(float width, float titleBarHeight, float uiScale) noexcept
    -> ProductChromeGeometry {
    const float primaryDividerX = kPrimaryDividerX * uiScale;
    const float primaryContentX = kPrimaryContentX * uiScale;
    const float buttonWidth = 46.0F * uiScale;
    const float closeX = width - buttonWidth;
    const float maximizeX = closeX - buttonWidth;
    const float minimizeX = maximizeX - buttonWidth;
    const float projectX = minimizeX - 168.0F * uiScale;
    const float documentWidth = 360.0F * uiScale;
    const float documentX = (width - documentWidth) * 0.5F;
    return {
        .primaryDividerX = primaryDividerX,
        .primaryContentX = primaryContentX,
        .brand = {.min = {0.0F, 0.0F}, .max = {primaryDividerX, titleBarHeight}},
        .menus = {.min = {primaryDividerX, 0.0F},
                  .max = {primaryDividerX + 324.0F * uiScale, titleBarHeight}},
        .document = {.min = {documentX, 0.0F}, .max = {documentX + documentWidth, titleBarHeight}},
        .project = {.min = {projectX, 6.0F * uiScale},
                    .max = {projectX + 160.0F * uiScale, 38.0F * uiScale}},
        .minimize = {.min = {minimizeX, 0.0F}, .max = {maximizeX, titleBarHeight}},
        .maximize = {.min = {maximizeX, 0.0F}, .max = {closeX, titleBarHeight}},
        .close = {.min = {closeX, 0.0F}, .max = {width, titleBarHeight}},
    };
}

[[nodiscard]] auto ToChromeRect(const dgui::DguiRect& rect) noexcept -> platform::WindowChromeRect {
    return {.x = static_cast<std::int32_t>(rect.min.x),
            .y = static_cast<std::int32_t>(rect.min.y),
            .width = static_cast<std::int32_t>(rect.Width()),
            .height = static_cast<std::int32_t>(rect.Height())};
}

void AddHitRegion(platform::WindowHitTestProvider& provider, platform::WindowHitTestRegion region,
                  const dgui::DguiRect& rect) {
    if (dgui::IsFiniteNonEmptyRect(rect)) {
        provider.regions.push_back({.region = region, .rect = ToChromeRect(rect)});
    }
}

[[nodiscard]] auto SubmitChromeHitTest(platform::Window& window, EditorChromeController& chrome,
                                       float width, const ProductChromeGeometry& geometry,
                                       float uiScale) -> Result<void> {
    if (chrome.ChromeMode() != platform::WindowChromeMode::CustomEditorChrome) {
        return Result<void>::Ok();
    }
    const float resize = 6.0F * uiScale;
    platform::WindowHitTestProvider provider;
    provider.fallbackTitleBarHeight = static_cast<std::int32_t>(std::round(geometry.close.max.y));
    provider.fallbackResizeBorder = static_cast<std::int32_t>(resize);
    provider.maximizeButtonPaintPolicy = platform::WindowMaximizeButtonPaintPolicy::ClientDrawn;
    provider.regions.reserve(12);
    AddHitRegion(provider, platform::WindowHitTestRegion::ResizeTopLeft,
                 {.min = {0.0F, 0.0F}, .max = {resize, resize}});
    AddHitRegion(provider, platform::WindowHitTestRegion::ResizeTopRight,
                 {.min = {width - resize, 0.0F}, .max = {width, resize}});
    AddHitRegion(provider, platform::WindowHitTestRegion::ResizeTop,
                 {.min = {resize, 0.0F}, .max = {width - resize, resize}});
    AddHitRegion(provider, platform::WindowHitTestRegion::Client, geometry.brand);
    AddHitRegion(provider, platform::WindowHitTestRegion::Client, geometry.menus);
    AddHitRegion(provider, platform::WindowHitTestRegion::Client, geometry.project);
    AddHitRegion(provider, platform::WindowHitTestRegion::Client, geometry.minimize);
    AddHitRegion(provider, platform::WindowHitTestRegion::MaximizeButton, geometry.maximize);
    AddHitRegion(provider, platform::WindowHitTestRegion::Client, geometry.close);
    AddHitRegion(provider, platform::WindowHitTestRegion::Caption,
                 {.min = {0.0F, resize}, .max = {width, geometry.close.max.y}});
    return chrome.SubmitHitTestProvider(window, std::move(provider));
}

[[nodiscard]] auto DrawCenteredText(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
                                    const dgui::DguiRect& rect, std::string_view text,
                                    dgui::DguiColor color) -> Result<void> {
    DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(font, font.sizePx, text));
    return canvas.AddText(font, font.sizePx,
                          {.x = rect.min.x + (rect.Width() - size.x) * 0.5F,
                           .y = rect.min.y + (rect.Height() - size.y) * 0.5F},
                          color, text);
}

[[nodiscard]] auto DrawLeftText(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
                                const dgui::DguiRect& rect, std::string_view text,
                                dgui::DguiColor color, float inset) -> Result<void> {
    DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(font, font.sizePx, text));
    return canvas.AddText(
        font, font.sizePx,
        {.x = rect.min.x + inset, .y = rect.min.y + (rect.Height() - size.y) * 0.5F}, color, text);
}

[[nodiscard]] auto
ResolveChromeInteractions(dgui::DguiCanvas& canvas, const ProductChromeGeometry& geometry,
                          const EditorProductTypography& typography, bool interactionEnabled)
    -> Result<ProductChromeInteractions> {
    ProductChromeInteractions result{};
    DUCT_TRY_ASSIGN(result.project, canvas.HitTarget({.id = {.value = "editor.chrome.project"},
                                                      .rect = geometry.project,
                                                      .disabled = !interactionEnabled}));

    constexpr std::string_view kMenuPrefix =
        "File   Edit   Create   Scene   Build   Debug   Tools   ";
    constexpr std::string_view kWindowLabel = "Window";
    DUCT_TRY_ASSIGN(auto prefixSize, canvas.MeasureText(typography.panelTitle,
                                                        typography.panelTitle.sizePx, kMenuPrefix));
    DUCT_TRY_ASSIGN(auto labelSize, canvas.MeasureText(typography.panelTitle,
                                                       typography.panelTitle.sizePx, kWindowLabel));
    const float menuStart = geometry.primaryContentX;
    result.windowMenuRect = {
        .min = {.x = menuStart + prefixSize.x, .y = geometry.menus.min.y},
        .max = {.x = menuStart + prefixSize.x + labelSize.x, .y = geometry.menus.max.y},
    };
    DUCT_TRY_ASSIGN(result.windowMenu,
                    canvas.HitTarget({.id = {.value = "editor.chrome.menu.window"},
                                      .rect = result.windowMenuRect,
                                      .disabled = !interactionEnabled}));
    return Result<ProductChromeInteractions>::Ok(result);
}

[[nodiscard]] auto DrawProductChrome(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                     const ProductChromeGeometry& geometry,
                                     const ProductChromeInteractions& interaction,
                                     const ProductPalette& palette,
                                     const EditorProductTypography& typography,
                                     std::string_view documentLabel, std::string_view projectLabel,
                                     bool maximized, ui_runtime::UiLayoutScale layoutScale,
                                     bool interactionEnabled) -> Result<ProductWindowAction> {
    const float uiScale = layoutScale.Value();
    DUCT_TRY(canvas.AddRectFilled({0.0F, 0.0F}, {geometry.close.max.x, geometry.close.max.y},
                                  palette.chrome));
    if (interaction.project.hovered) {
        DUCT_TRY(canvas.AddRectFilled(geometry.project.min, geometry.project.max,
                                      palette.controlHover, 1.5F * uiScale));
    } else {
        DUCT_TRY(canvas.AddRectFilled(geometry.project.min, geometry.project.max, palette.control,
                                      1.5F * uiScale));
    }
    DUCT_TRY(canvas.AddRect(geometry.project.min, geometry.project.max,
                            dgui::WithAlpha(palette.border, 170), 1.5F * uiScale));

    DUCT_TRY(canvas.AddIcon(ui_theme::EditorIconRole::DuctLogo, {7.0F * uiScale, 10.0F * uiScale},
                            {31.0F * uiScale, 34.0F * uiScale}, 0xFFFFFFFFU));
    DUCT_TRY(canvas.AddIcon(ui_theme::EditorIconRole::DuctEditorWordmark,
                            {38.0F * uiScale, 13.0F * uiScale}, {158.0F * uiScale, 31.0F * uiScale},
                            0xFFFFFFFFU));
    DUCT_TRY(editor_widgets::DrawDuctCompactDivider(
        canvas, {.orientation = editor_widgets::DuctCompactDividerOrientation::Vertical,
                 .position = geometry.primaryDividerX,
                 .start = 0.0F,
                 .end = geometry.close.max.y,
                 .baseColor = palette.chrome}));
    DUCT_TRY(DrawLeftText(canvas, typography.panelTitle, geometry.menus,
                          "File   Edit   Create   Scene   Build   Debug   Tools   Window   Help",
                          palette.textSecondary, geometry.primaryContentX - geometry.menus.min.x));
    DUCT_TRY(DrawCenteredText(canvas, typography.chromeTitle, geometry.document, documentLabel,
                              palette.textSecondary));
    DUCT_TRY(canvas.AddIcon(
        ui_theme::EditorIconRole::EditorProject,
        {geometry.project.min.x + 9.0F * uiScale, geometry.project.min.y + 8.0F * uiScale},
        {geometry.project.min.x + 25.0F * uiScale, geometry.project.min.y + 24.0F * uiScale},
        interaction.project.hovered ? palette.accentHigh : palette.accent));
    DUCT_TRY(DrawLeftText(canvas, typography.panelTitle, geometry.project, projectLabel,
                          palette.text, 31.0F * uiScale));
    DUCT_TRY(canvas.AddIcon(
        ui_theme::EditorIconRole::EditorChevronDown,
        {geometry.project.max.x - 20.0F * uiScale, geometry.project.min.y + 10.0F * uiScale},
        {geometry.project.max.x - 8.0F * uiScale, geometry.project.min.y + 22.0F * uiScale},
        interaction.project.hovered ? palette.text : palette.textSecondary));

    const auto drawWindowButton =
        [&](std::string_view id, const dgui::DguiRect& rect,
            editor_widgets::DuctWindowChromeButtonRole role) -> Result<bool> {
        DUCT_TRY_ASSIGN(auto button,
                        editor_widgets::DuctWindowChromeButton(
                            context, canvas,
                            {.id = {.value = id},
                             .rect = rect,
                             .kind = editor_widgets::DuctWindowChromeButtonKind::MainWindow,
                             .role = role,
                             .maximized = maximized,
                             .interactionEnabled = interactionEnabled,
                             .scale = layoutScale}));
        return Result<bool>::Ok(button.pressed);
    };
    DUCT_TRY_ASSIGN(const bool minimize,
                    drawWindowButton("editor.chrome.minimize", geometry.minimize,
                                     editor_widgets::DuctWindowChromeButtonRole::Minimize));
    DUCT_TRY_ASSIGN(
        const bool maximize,
        drawWindowButton("editor.chrome.maximize", geometry.maximize,
                         editor_widgets::DuctWindowChromeButtonRole::MaximizeOrRestore));
    DUCT_TRY_ASSIGN(const bool close,
                    drawWindowButton("editor.chrome.close", geometry.close,
                                     editor_widgets::DuctWindowChromeButtonRole::Close));

    if (minimize) {
        return Result<ProductWindowAction>::Ok(ProductWindowAction::Minimize);
    }
    if (maximize) {
        return Result<ProductWindowAction>::Ok(ProductWindowAction::MaximizeOrRestore);
    }
    if (close) {
        return Result<ProductWindowAction>::Ok(ProductWindowAction::Close);
    }
    return Result<ProductWindowAction>::Ok(ProductWindowAction::None);
}

[[nodiscard]] auto DrawUnavailable(dgui::DguiCanvas& canvas, const dgui::DguiRect& rect,
                                   std::string_view reason,
                                   const EditorProductTypography& typography,
                                   const ProductPalette& palette,
                                   ui_runtime::UiLayoutScale layoutScale) -> Result<void> {
    if (!dgui::IsFiniteNonEmptyRect(rect)) {
        return Result<void>::Ok();
    }
    return DrawEditorUnavailableSurface(
        canvas,
        {.rect = rect,
         .availability = {.state = EditorSurfaceAvailabilityState::Unavailable, .reason = reason},
         .titleFont = typography.panelTitle,
         .bodyFont = typography.body,
         .background = palette.canvas,
         .titleColor = palette.text,
         .reasonColor = palette.textMuted,
         .uiScale = layoutScale});
}

[[nodiscard]] auto UnavailablePageReason(EditorWorkspacePage page) -> Result<std::string_view> {
    switch (page) {
    case EditorWorkspacePage::Materials:
        return Result<std::string_view>::Ok(
            "Material document and graph services are not implemented on the product path.");
    case EditorWorkspacePage::Animation:
        return Result<std::string_view>::Ok(
            "Animation clip and timeline services are not implemented on the product path.");
    case EditorWorkspacePage::Profiler:
        return Result<std::string_view>::Ok(
            "Profiler capture and sample-query services are not implemented on the product path.");
    case EditorWorkspacePage::Scene:
        break;
    }
    return Result<std::string_view>::Err(
        ErrorCode::InvalidData, "Scene is not an unavailable workspace", ErrorSubsystem::Editor);
}

[[nodiscard]] auto DrawStatusBar(dgui::DguiCanvas& canvas, const dgui::DguiRect& rect,
                                 const EditorProductFrameView& frame,
                                 EditorWorkspacePage activePage,
                                 const EditorProductTypography& typography,
                                 const ProductPalette& palette,
                                 ui_runtime::UiLayoutScale layoutScale) -> Result<void> {
    if (!dgui::IsFiniteNonEmptyRect(rect)) {
        return Result<void>::Ok();
    }
    const std::string selected =
        std::to_string(frame.selectedEntities.size()) +
        (frame.selectedEntities.size() == 1 ? " Object Selected" : " Objects Selected");
    const std::string tool = "Tool: " + std::string(frame.activeToolName);
    std::string workspace = "Workspace: Scene";
    if (activePage == EditorWorkspacePage::Materials) {
        workspace = "Workspace: Materials";
    } else if (activePage == EditorWorkspacePage::Animation) {
        workspace = "Workspace: Animation";
    } else if (activePage == EditorWorkspacePage::Profiler) {
        workspace = "Workspace: Profiler";
    }
    const std::array left{EditorStatusBarSegmentModel{.stableId = "status.selection",
                                                      .label = selected,
                                                      .tone = EditorStatusBarTextTone::Secondary},
                          EditorStatusBarSegmentModel{.stableId = "status.tool",
                                                      .label = tool,
                                                      .tone = EditorStatusBarTextTone::Muted}};
    const std::array right{EditorStatusBarSegmentModel{.stableId = "status.document",
                                                       .label = frame.activeDocumentName,
                                                       .tone = EditorStatusBarTextTone::Standard},
                           EditorStatusBarSegmentModel{.stableId = "status.workspace",
                                                       .label = workspace,
                                                       .tone = EditorStatusBarTextTone::Muted}};
    const bool ready = frame.viewportDiagnostic == EditorViewportPreviewDiagnosticState::Ready;
    const std::string_view readiness =
        ready ? std::string_view{"Editor Ready"}
              : (frame.viewportDiagnosticMessage.empty() ? std::string_view{"Viewport unavailable"}
                                                         : frame.viewportDiagnosticMessage);
    return DrawEditorStatusBar(
        canvas, {.layout = {.rect = rect, .topBorderY = std::floor(rect.min.y)},
                 .model = {.leftSegments = left,
                           .rightSegments = right,
                           .readinessLabel = readiness,
                           .readinessTone = ready ? EditorStatusBarReadinessTone::Ready
                                                  : EditorStatusBarReadinessTone::Error},
                 .fonts = {.body = typography.body, .annotation = typography.annotation},
                 .style = BuildStatusBarStyle(palette),
                 .uiScale = layoutScale});
}

struct ResetConfirmationResult {
    bool confirmed = false;
    bool cancelled = false;
};

[[nodiscard]] auto
DrawResetConfirmation(dgui::DguiFrame& frame, const EditorProductTypography& typography,
                      const ProductPalette& palette, ui_runtime::UiLayoutScale layoutScale,
                      bool interactionEnabled) -> Result<ResetConfirmationResult> {
    constexpr std::string_view kPopupId = "editor.workspace.reset_confirmation";
    const float uiScale = layoutScale.Value();
    DUCT_TRY_ASSIGN(const auto initialLayout,
                    ResolveEditorResetConfirmationLayout(0.0F, 0.0F, layoutScale));
    DUCT_TRY(dgui::OpenPopup(frame.Context(), kPopupId));
    DUCT_TRY_ASSIGN(auto popup,
                    dgui::DguiPopupScope::BeginModal(
                        frame.Context(), {.stableId = kPopupId,
                                          .title = "Reset Workspace",
                                          .initialSize = {.x = initialLayout.modal.width,
                                                          .y = initialLayout.modal.height},
                                          .noResize = true,
                                          .noMove = false,
                                          .noScrollbar = true,
                                          .noScrollWithMouse = true,
                                          .autoResize = false,
                                          .closeOnEscape = true,
                                          .activateDefaultActionOnEnter = false}));
    ResetConfirmationResult result;
    if (!popup.IsVisible()) {
        return Result<ResetConfirmationResult>::Ok(result);
    }

    DUCT_TRY_ASSIGN(auto canvas, dgui::DguiCanvas::Create(frame));
    const auto min = canvas.WindowPosition();
    DUCT_TRY_ASSIGN(const auto layout,
                    ResolveEditorResetConfirmationLayout(min.x, min.y, layoutScale));
    const dgui::DguiRect modalRect = ToDguiRect(layout.modal);
    const dgui::DguiRect headerRect = ToDguiRect(layout.header);
    const dgui::DguiRect bodyRect = ToDguiRect(layout.body);
    const dgui::DguiRect footerRect = ToDguiRect(layout.footer);
    DUCT_TRY_ASSIGN(auto shell, editor_widgets::DuctStructuredModal(
                                    frame.Context(), canvas,
                                    {.id = {.value = "editor.workspace.reset_confirmation.shell"},
                                     .title = "Reset Workspace",
                                     .titleFontRole = ui_theme::UiFontRole::PanelTitleStrong,
                                     .modalRect = modalRect,
                                     .headerRect = headerRect,
                                     .bodyRect = bodyRect,
                                     .footerRect = footerRect}));
    DUCT_TRY(canvas.AddText(
        typography.body,
        {.x = bodyRect.min.x + 20.0F * uiScale, .y = bodyRect.min.y + 24.0F * uiScale},
        palette.text, "Reset the current workspace layout?"));

    const float buttonWidth = 88.0F * uiScale;
    const float buttonHeight = 32.0F * uiScale;
    const float buttonGap = 8.0F * uiScale;
    const float buttonY = footerRect.min.y + (footerRect.Height() - buttonHeight) * 0.5F;
    const dgui::DguiRect resetRect{
        .min = {.x = footerRect.max.x - 20.0F * uiScale - buttonWidth, .y = buttonY},
        .max = {.x = footerRect.max.x - 20.0F * uiScale, .y = buttonY + buttonHeight}};
    const dgui::DguiRect cancelRect{
        .min = {.x = resetRect.min.x - buttonGap - buttonWidth, .y = buttonY},
        .max = {.x = resetRect.min.x - buttonGap, .y = buttonY + buttonHeight}};
    DUCT_TRY_ASSIGN(auto cancel,
                    editor_widgets::DuctButton(
                        frame.Context(), canvas,
                        {.id = {.value = "editor.workspace.reset_confirmation.cancel"},
                         .rect = cancelRect,
                         .kind = editor_widgets::DuctButtonKind::Dialog,
                         .semantics = {.role = editor_widgets::DuctActionRole::Secondary},
                         .label = "Cancel",
                         .fontRole = ui_theme::UiFontRole::Body,
                         .disabled = !interactionEnabled,
                         .scale = layoutScale}));
    DUCT_TRY_ASSIGN(auto reset, editor_widgets::DuctButton(
                                    frame.Context(), canvas,
                                    {.id = {.value = "editor.workspace.reset_confirmation.reset"},
                                     .rect = resetRect,
                                     .kind = editor_widgets::DuctButtonKind::Dialog,
                                     .semantics = {.role = editor_widgets::DuctActionRole::Primary},
                                     .label = "Reset",
                                     .fontRole = ui_theme::UiFontRole::Body,
                                     .disabled = !interactionEnabled,
                                     .scale = layoutScale}));
    result.confirmed = reset.clicked;
    result.cancelled = cancel.clicked || shell.closeClicked || popup.Interaction().escapePressed;
    if (result.confirmed || result.cancelled) {
        DUCT_TRY(dgui::CloseCurrentPopup(frame.Context()));
    }
    DUCT_TRY(popup.End());
    return Result<ResetConfirmationResult>::Ok(result);
}

[[nodiscard]] auto ExecuteGlobalCommand(EditorGlobalCommand command, EditorDomainSession& domain,
                                        editor_framework::EditorServices& services)
    -> Result<void> {
    switch (command) {
    case EditorGlobalCommand::NewDocument:
        DUCT_LOG_WARN(kLogCategory,
                      "New document is unavailable until the product document service owns it");
        return Result<void>::Ok();
    case EditorGlobalCommand::OpenDocument:
        return domain.CommandRouter().ExecuteByName("duct.command.file.open_scene", services);
    case EditorGlobalCommand::SaveDocument:
        return domain.CommandRouter().ExecuteByName("duct.command.file.save", services);
    case EditorGlobalCommand::Undo:
        return domain.CommandRouter().ExecuteByName("duct.command.edit.undo", services);
    case EditorGlobalCommand::Redo:
        return domain.CommandRouter().ExecuteByName("duct.command.edit.redo", services);
    }
    return Result<void>::Err(ErrorCode::InvalidData, "Global Editor command is invalid",
                             ErrorSubsystem::Editor);
}

} // namespace

struct EditorProductSurface::Impl {
    ProductUiState state{};
    const FrozenEditorPaneRegistry* paneRegistry = nullptr;
    EditorWorkspaceSession* workspaceSession = nullptr;
    EditorScenePaneFrameContext* paneFrameContext = nullptr;
    SceneWorkspacePaneKeys paneKeys{};
    std::optional<EditorProjectContentCatalog> assetCatalog{};
    std::string assetUnavailableReason{};
    EditorInspectorIntentDispatcher inspectorDispatcher{};
    std::optional<PendingProductFrame> pending{};
    std::uint64_t geometryGeneration = 0;
    bool resetConfirmationOpen = false;

    Impl(const FrozenEditorPaneRegistry& paneRegistryValue,
         EditorWorkspaceSession& workspaceSessionValue,
         EditorScenePaneFrameContext& paneFrameContextValue, SceneWorkspacePaneKeys paneKeysValue,
         std::optional<EditorProjectContentCatalog> assetCatalogValue,
         std::string assetUnavailableReasonValue)
        : paneRegistry(&paneRegistryValue), workspaceSession(&workspaceSessionValue),
          paneFrameContext(&paneFrameContextValue), paneKeys(std::move(paneKeysValue)),
          assetCatalog(std::move(assetCatalogValue)),
          assetUnavailableReason(std::move(assetUnavailableReasonValue)) {}

    [[nodiscard]] auto BuildPendingFrame(const EditorProductSurfaceDrawDesc& desc)
        -> Result<std::pair<PendingProductFrame, EditorSceneControlsProjection>> {
        PendingProductFrame next;
        EditorSceneViewportTextureSlot texture;
        if (desc.viewportTextureAvailable && desc.viewportTexture.IsValid()) {
            texture.state = EditorSceneViewportTextureState::Valid;
            texture.texture = desc.viewportTexture;
        } else {
            texture.state = EditorSceneViewportTextureState::Unavailable;
            texture.unavailableReason = "Scene preview texture is not ready.";
        }
        DUCT_TRY_ASSIGN(auto scene, EditorSceneProjection::Project({.frame = desc.frame,
                                                                    .uiState = state.viewport,
                                                                    .capabilities = {},
                                                                    .texture = texture}));
        next.scene.emplace(std::move(scene));
        DUCT_TRY_ASSIGN(
            auto controls,
            ProjectEditorSceneControls(desc.frame, workspaceSession->AcceptedState().toolStation));
        if (!state.sceneVisualReview.has_value()) {
            DUCT_TRY_ASSIGN(auto hierarchy, EditorHierarchyProjection::Project(
                                                {.sceneWorld = desc.engine->sceneWorld,
                                                 .frame = desc.frame,
                                                 .uiState = &state.hierarchy,
                                                 .capabilities = {}}));
            next.hierarchy.emplace(std::move(hierarchy));
        }
        DUCT_TRY_ASSIGN(auto inspector,
                        EditorInspectorProjection::Project({.sceneWorld = desc.engine->sceneWorld,
                                                            .reflection = desc.domain->Reflection(),
                                                            .frame = desc.frame,
                                                            .uiState = &state.inspector}));
        next.inspector.emplace(std::move(inspector));
        if (assetCatalog.has_value() && !state.assetBrowserVisualReview.has_value()) {
            DUCT_TRY_ASSIGN(auto asset, EditorAssetBrowserProjection::Project(*assetCatalog,
                                                                              state.assetBrowser));
            next.assetBrowser.emplace(std::move(asset));
        }
        DUCT_TRY_ASSIGN(auto output, EditorOutputLogProjection::Project(
                                         log::SnapshotRecentLogEntries(), state.outputLog));
        next.outputLog.emplace(std::move(output));
        return Result<std::pair<PendingProductFrame, EditorSceneControlsProjection>>::Ok(
            {std::move(next), std::move(controls)});
    }
};

EditorProductSurface::EditorProductSurface(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl)) {}

EditorProductSurface::~EditorProductSurface() = default;
EditorProductSurface::EditorProductSurface(EditorProductSurface&&) noexcept = default;
auto EditorProductSurface::operator=(EditorProductSurface&&) noexcept
    -> EditorProductSurface& = default;

auto EditorProductSurface::Create(const EditorProductSurfaceCreateDesc& desc)
    -> Result<EditorProductSurface> {
    if (desc.paneRegistry == nullptr || desc.workspaceSession == nullptr ||
        desc.paneFrameContext == nullptr) {
        return Result<EditorProductSurface>::Err(
            ErrorCode::InvalidData,
            "Editor product surface requires the frozen Pane Registry and Workspace Session",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(const float initialScale,
                    ui_runtime::ResolveUiUserScaleMultiplier(desc.initialUiScale));
    static_cast<void>(initialScale);
    DUCT_TRY(ValidateEditorWorkspaceAcceptedState(desc.workspaceSession->AcceptedState(),
                                                  *desc.paneRegistry));
    std::optional<EditorProjectContentCatalog> assetCatalog;
    std::string assetReason;
    if (!desc.assetBrowserVisualReview) {
        if (desc.project == nullptr) {
            assetReason = "Asset Browser requires an open project.";
        } else {
            auto scanned = EditorProjectContentCatalog::Scan(*desc.project);
            if (scanned.IsErr()) {
                assetReason =
                    "Asset Browser scan failed: " + std::string(scanned.GetError().Message());
            } else {
                assetCatalog.emplace(std::move(scanned).Unwrap());
            }
        }
    }
    auto impl =
        std::make_unique<Impl>(*desc.paneRegistry, *desc.workspaceSession, *desc.paneFrameContext,
                               desc.paneKeys, std::move(assetCatalog), std::move(assetReason));
    impl->state.uiScale = desc.initialUiScale;
    if (desc.consoleVisualReview) {
        DUCT_TRY_ASSIGN(auto review, EditorConsoleVisualReview::Create());
        impl->state.consoleVisualReview.emplace(std::move(review));
    }
    if (desc.sceneVisualReview) {
        DUCT_TRY_ASSIGN(auto review, EditorSceneVisualReview::Create());
        impl->state.sceneVisualReview.emplace(std::move(review));
    }
    if (desc.assetBrowserVisualReview) {
        DUCT_TRY_ASSIGN(auto review, EditorAssetBrowserVisualReview::Create());
        impl->state.assetBrowserVisualReview.emplace(std::move(review));
    }
    return Result<EditorProductSurface>::Ok(EditorProductSurface{std::move(impl)});
}

auto EditorProductSurface::Draw(const EditorProductSurfaceDrawDesc& desc) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Editor product surface is not initialized",
                                 ErrorSubsystem::Editor);
    }
    if (impl_->pending.has_value()) {
        return InvalidState<void>("Editor product surface already has a pending frame");
    }
    if (desc.engine == nullptr || desc.engine->window == nullptr ||
        desc.engine->sceneWorld == nullptr || desc.domain == nullptr || desc.chrome == nullptr ||
        desc.dguiFrame == nullptr || desc.style == nullptr || desc.frame.frameSerial == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor product surface requires live frame dependencies",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.frameDeltaSeconds) || desc.frameDeltaSeconds <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor product surface requires finite frame timing",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto logicalSize, desc.engine->window->GetLogicalSize());
    const float width = static_cast<float>(logicalSize.first);
    const float height = static_cast<float>(logicalSize.second);
    DUCT_TRY_ASSIGN(const auto layoutScale, desc.dguiFrame->Context().LayoutScale());
    if (desc.style->scale.userScale != layoutScale.Value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor product style scale must match the active DGUI frame",
                                 ErrorSubsystem::Editor);
    }
    const float uiScale = layoutScale.Value();
    const bool productInteractionEnabled = desc.interactionEnabled && !impl_->resetConfirmationOpen;
    DUCT_TRY_ASSIGN(auto layout, ResolveEditorProductLayout(width, height, layoutScale));
    DUCT_TRY_ASSIGN(auto palette, BuildProductPalette(*desc.style));
    DUCT_TRY_ASSIGN(auto frameData, impl_->BuildPendingFrame(desc));
    auto next = std::move(frameData.first);
    next.productLayout = layout;
    auto controls = std::move(frameData.second);
    DUCT_TRY_ASSIGN(auto input, dgui::QueryInputState(desc.dguiFrame->Context()));
    const auto chromeGeometry = BuildChromeGeometry(width, layout.titleBar.height, uiScale);
    DUCT_TRY(
        SubmitChromeHitTest(*desc.engine->window, *desc.chrome, width, chromeGeometry, uiScale));

    DUCT_TRY_ASSIGN(auto root, dgui::DguiWindowScope::Begin(
                                   *desc.dguiFrame,
                                   {.stableId = "duct.editor.product.surface",
                                    .title = "Duct Editor",
                                    .placement = dgui::DguiWindowPlacement::MainViewportOverlay,
                                    .overlayHeight = height,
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
                                    .noWindowPadding = true,
                                    .noWindowBorder = true}));
    if (!root.IsVisible()) {
        DUCT_TRY(root.End());
        return InvalidState<void>("Primary Editor product surface is not visible");
    }
    DUCT_TRY_ASSIGN(auto canvas, dgui::DguiCanvas::Create(*desc.dguiFrame));
    if (width > 0.0F && height > 0.0F) {
        DUCT_TRY(canvas.AddRectFilled({0.0F, 0.0F}, {width, height}, palette.chrome));
    }
    DUCT_TRY_ASSIGN(const bool maximized, desc.engine->window->IsMaximized());
    std::string documentLabel{desc.frame.activeDocumentName};
    if (desc.frame.activeDocumentDirty) {
        documentLabel += "  *";
    }
    const std::string_view projectLabel =
        desc.engine->project != nullptr && !desc.engine->project->name.empty()
            ? std::string_view{desc.engine->project->name}
            : std::string_view{"No Project"};
    DUCT_TRY_ASSIGN(auto chromeInteractions,
                    ResolveChromeInteractions(canvas, chromeGeometry, desc.style->typography,
                                              productInteractionEnabled));
    DUCT_TRY_ASSIGN(next.windowAction,
                    DrawProductChrome(desc.dguiFrame->Context(), canvas, chromeGeometry,
                                      chromeInteractions, palette, desc.style->typography,
                                      documentLabel, projectLabel, maximized, layoutScale,
                                      productInteractionEnabled));
    EditorProductMainMenuModel mainMenuModel;
    if (impl_->state.activePage == EditorWorkspacePage::Scene) {
        DUCT_TRY_ASSIGN(mainMenuModel,
                        ProjectEditorProductMainMenu(*impl_->paneRegistry,
                                                     impl_->workspaceSession->AcceptedState()));
    }
    DUCT_TRY_ASSIGN(auto mainMenu, DrawEditorProductMainMenu(
                                       desc.dguiFrame->Context(), mainMenuModel,
                                       {.triggerRect = chromeInteractions.windowMenuRect,
                                        .uiScale = layoutScale,
                                        .openRequested = chromeInteractions.windowMenu.pressed,
                                        .interactionEnabled = productInteractionEnabled}));
    next.mainMenuIntents = std::move(mainMenu.intents);
    next.mainMenuPage = impl_->state.activePage;

    const auto globalToolbarRect = ToDguiRect(layout.globalToolbar);
    if (dgui::IsFiniteNonEmptyRect(globalToolbarRect)) {
        DUCT_TRY_ASSIGN(
            auto global,
            DrawEditorGlobalToolbar(
                *desc.dguiFrame, canvas,
                {.rect = globalToolbarRect,
                 .shellAnchors = {.primaryDividerX = chromeGeometry.primaryDividerX,
                                  .primaryContentX = chromeGeometry.primaryContentX},
                 .model = {.activePage = impl_->state.activePage,
                           .buildConfiguration = impl_->state.buildConfiguration,
                           .uiScale = impl_->state.uiScale,
                           .debugSessionActive = false,
                           .saveDocumentAvailable =
                               desc.domain->DocumentController().CanSaveSceneNow(),
                           .undoAvailable = desc.domain->EditContext().commandStack.CanUndo(),
                           .redoAvailable = desc.domain->EditContext().commandStack.CanRedo()},
                 .fonts = {.label = desc.style->typography.panelTitle,
                           .body = desc.style->typography.body},
                 .style = {.background = palette.panel,
                           .raised = palette.raised,
                           .raisedHover = palette.raisedHover,
                           .inset = palette.inset,
                           .border = palette.border,
                           .text = palette.text,
                           .secondary = palette.textSecondary,
                           .accent = palette.accent,
                           .surfaceSelected = palette.surfaceSelected,
                           .success = palette.success,
                           .error = palette.error},
                 .uiScale = layoutScale,
                 .interactionEnabled = productInteractionEnabled}));
        next.globalIntents = std::move(global.intents);
    }
    const auto workspaceBackgroundRect = ToDguiRect(layout.workspaceBackground);
    if (dgui::IsFiniteNonEmptyRect(workspaceBackgroundRect)) {
        DUCT_TRY(canvas.AddRectFilled(workspaceBackgroundRect.min, workspaceBackgroundRect.max,
                                      palette.canvas));
    }

    if (impl_->state.activePage == EditorWorkspacePage::Scene) {
        const auto contextToolbarRect = ToDguiRect(layout.contextToolbar);
        if (dgui::IsFiniteNonEmptyRect(contextToolbarRect)) {
            DUCT_TRY_ASSIGN(auto context,
                            DrawEditorSceneContextToolbar(
                                canvas, desc.dguiFrame->Context(),
                                {.rect = contextToolbarRect,
                                 .model = controls.contextToolbar,
                                 .fonts = {.body = desc.style->typography.body,
                                           .annotation = desc.style->typography.annotation},
                                 .style = BuildContextToolbarStyle(palette),
                                 .uiScale = layoutScale,
                                 .interactionEnabled = productInteractionEnabled}));
            next.contextIntents = std::move(context.intents);
        }
        const auto& accepted = impl_->workspaceSession->AcceptedState();
        DUCT_TRY_ASSIGN(auto tabStyle,
                        editor_widgets::ResolveDuctPaneTabStyle(desc.dguiFrame->Context()));
        const float paneTabHeight = tabStyle.tabHeight;
        auto solveGeometry = [&](EditorWorkspaceSizeTier sizeTier) {
            return SolveWorkspaceGeometry(
                {.layout = accepted.layout,
                 .paneRegistry = *impl_->paneRegistry,
                 .anchors = accepted.anchors,
                 .toolStation = accepted.toolStation,
                 .workspaceRect = layout.workspace,
                 .viewportSizeContract = layout.viewportSizeContract,
                 .splitterThickness = layout.workspaceMetrics.splitterThickness,
                 .uiScale = layoutScale,
                 .sizeTier = sizeTier,
                 .paneTabHeight = paneTabHeight});
        };
        auto geometry = solveGeometry(EditorWorkspaceSizeTier::UsableMinimum);
        if (geometry.IsErr()) {
            geometry = solveGeometry(EditorWorkspaceSizeTier::EmergencyMinimum);
        }
        if (geometry.IsErr()) {
            return Result<void>::Err(std::move(geometry).TakeError());
        }
        next.workspaceGeometry.geometry.emplace(std::move(geometry).Unwrap());
        const auto& workspaceGeometry = *next.workspaceGeometry.geometry;
        if (impl_->geometryGeneration == std::numeric_limits<std::uint64_t>::max()) {
            impl_->geometryGeneration = 1;
        } else {
            ++impl_->geometryGeneration;
        }
        next.workspaceGeometry.generation = impl_->geometryGeneration;

        const auto productUnitsStyle = BuildSceneProductUnitsStyle(palette);
        const auto ready =
            EditorSurfaceAvailability{.state = EditorSurfaceAvailabilityState::Ready};
        const auto unavailable = [](std::string_view reason) {
            return EditorSurfaceAvailability{
                .state = EditorSurfaceAvailabilityState::Unavailable,
                .reason = reason,
            };
        };
        const std::uint64_t paneFrameSerial = desc.dguiFrame->HostToken().Serial();
        EditorScenePaneFrame paneFrame{.frameSerial = paneFrameSerial, .intents = next.paneIntents};
        if (impl_->state.sceneVisualReview.has_value()) {
            paneFrame.hierarchy = EditorSceneHierarchyPaneFrame{
                .availability = ready,
                .surface = {.model = impl_->state.sceneVisualReview->Model(),
                            .fonts = {.body = desc.style->typography.body,
                                      .annotation = desc.style->typography.annotation},
                            .style = productUnitsStyle.hierarchy,
                            .input = input}};
        } else if (next.hierarchy.has_value()) {
            paneFrame.hierarchy = EditorSceneHierarchyPaneFrame{
                .availability = ready,
                .surface = {.model = next.hierarchy->Model(),
                            .fonts = {.body = desc.style->typography.body,
                                      .annotation = desc.style->typography.annotation},
                            .style = productUnitsStyle.hierarchy,
                            .input = input}};
        }
        paneFrame.inspector = EditorInspectorPaneFrame{
            .availability = ready,
            .surface = {.model = impl_->state.sceneVisualReview.has_value()
                                     ? impl_->state.sceneVisualReview->InspectorModel()
                                     : next.inspector->Model(),
                        .fonts = {.body = desc.style->typography.body,
                                  .panelTitle = desc.style->typography.panelTitle},
                        .style = productUnitsStyle.inspector,
                        .input = input}};
        if (impl_->state.assetBrowserVisualReview.has_value()) {
            paneFrame.assetBrowser = EditorAssetBrowserPaneFrame{
                .availability = ready,
                .surface = {.model = impl_->state.assetBrowserVisualReview->Model(),
                            .uiState = impl_->state.assetBrowserVisualReview->UiState(),
                            .fonts = {.body = desc.style->typography.body,
                                      .annotation = desc.style->typography.annotation},
                            .style = productUnitsStyle.assetBrowser,
                            .availability = ready,
                            .capabilities = impl_->state.assetBrowserVisualReview->Capabilities(),
                            .input = input}};
        } else if (next.assetBrowser.has_value()) {
            paneFrame.assetBrowser = EditorAssetBrowserPaneFrame{
                .availability = ready,
                .surface = {.model = next.assetBrowser->Model(),
                            .uiState = impl_->state.assetBrowser.surface,
                            .fonts = {.body = desc.style->typography.body,
                                      .annotation = desc.style->typography.annotation},
                            .style = productUnitsStyle.assetBrowser,
                            .availability = ready,
                            .capabilities = next.assetBrowser->Capabilities(),
                            .input = input}};
        } else {
            const std::string_view reason = impl_->assetUnavailableReason.empty()
                                                ? std::string_view{"Asset Browser is unavailable."}
                                                : std::string_view{impl_->assetUnavailableReason};
            paneFrame.assetBrowser =
                EditorAssetBrowserPaneFrame{.availability = unavailable(reason),
                                            .surface = {.availability = unavailable(reason)}};
        }
        std::vector<EditorConsoleTranscriptEntryModel> consoleTranscript;
        if (impl_->state.consoleVisualReview.has_value()) {
            consoleTranscript = impl_->state.consoleVisualReview->BuildTranscriptModel();
            paneFrame.console = EditorConsolePaneFrame{
                .availability = ready,
                .surface = {.model = impl_->state.consoleVisualReview->Model(consoleTranscript),
                            .fonts = {.body = desc.style->typography.body,
                                      .annotation = desc.style->typography.annotation},
                            .style = productUnitsStyle.workTray,
                            .availability = ready,
                            .input = input}};
        } else {
            const auto availability = unavailable("Console requires a product command service.");
            paneFrame.console = EditorConsolePaneFrame{.availability = availability,
                                                       .surface = {.availability = availability}};
        }
        paneFrame.outputLog = EditorOutputLogPaneFrame{
            .availability = ready,
            .surface = {.model = next.outputLog->Model(),
                        .fonts = {.body = desc.style->typography.body,
                                  .annotation = desc.style->typography.annotation},
                        .style = productUnitsStyle.workTray,
                        .availability = ready,
                        .input = input}};

        DUCT_TRY(impl_->paneFrameContext->BeginFrame(paneFrame));
        auto workspace =
            ComposeEditorWorkspaceFrame({.paneRegistry = *impl_->paneRegistry,
                                         .acceptedState = accepted,
                                         .geometry = workspaceGeometry,
                                         .frame = *desc.dguiFrame,
                                         .feedback = impl_->workspaceSession->Feedback(),
                                         .revision = impl_->workspaceSession->Revision(),
                                         .geometryGeneration = next.workspaceGeometry.generation,
                                         .frameDeltaSeconds = desc.frameDeltaSeconds,
                                         .sizeTier = workspaceGeometry.sizeTier,
                                         .uiScale = layoutScale,
                                         .interactionEnabled = productInteractionEnabled});
        if (workspace.IsErr()) {
            auto aborted = impl_->paneFrameContext->AbortFrame(paneFrameSerial);
            if (aborted.IsErr()) {
                return Result<void>::Err(std::move(aborted).TakeError());
            }
            return Result<void>::Err(std::move(workspace).TakeError());
        }
        auto units = ComposeEditorSceneProductUnits(
            {.engine = desc.engine,
             .domain = desc.domain,
             .frame = desc.dguiFrame,
             .typography = &desc.style->typography,
             .geometry = &workspaceGeometry,
             .scene = &*next.scene,
             .controls = std::move(controls),
             .style = productUnitsStyle,
             .input = input,
             .toolRailScrollOffset = impl_->state.sceneControls.toolRailScrollOffset,
             .uiScale = layoutScale,
             .interactionEnabled = productInteractionEnabled});
        if (units.IsErr()) {
            auto aborted = impl_->paneFrameContext->AbortFrame(paneFrameSerial);
            if (aborted.IsErr()) {
                return Result<void>::Err(std::move(aborted).TakeError());
            }
            return Result<void>::Err(std::move(units).TakeError());
        }
        DUCT_TRY(impl_->paneFrameContext->FinishFrame(paneFrameSerial));
        auto workspaceResult = std::move(workspace).Unwrap();
        auto unitsResult = std::move(units).Unwrap();
        std::vector<EditorToolboxIntent> remainingToolboxIntents;
        remainingToolboxIntents.reserve(unitsResult.toolboxIntents.size());
        for (auto& intent : unitsResult.toolboxIntents) {
            if (const auto expanded = RequestedContextDeckExpansion(intent); expanded.has_value()) {
                workspaceResult.intents.push_back(EditorSetContextDeckExpandedIntent{
                    .expanded = *expanded,
                    .baseRevision = impl_->workspaceSession->Revision(),
                    .geometryGeneration = next.workspaceGeometry.generation,
                    .sizeTier = workspaceGeometry.sizeTier,
                });
                continue;
            }
            remainingToolboxIntents.push_back(std::move(intent));
        }
        unitsResult.toolboxIntents = std::move(remainingToolboxIntents);
        next.workspaceIntents = std::move(workspaceResult.intents);
        next.sceneUnits.emplace(std::move(unitsResult));
    } else {
        DUCT_TRY_ASSIGN(auto reason, UnavailablePageReason(impl_->state.activePage));
        DUCT_TRY(DrawUnavailable(canvas, ToDguiRect(layout.workspace), reason,
                                 desc.style->typography, palette, layoutScale));
    }
    DUCT_TRY(DrawStatusBar(canvas, ToDguiRect(layout.statusBar), desc.frame,
                           impl_->state.activePage, desc.style->typography, palette, layoutScale));
    if (width >= 1.0F && height >= 1.0F) {
        DUCT_TRY(canvas.AddRect({0.5F, 0.5F}, {width - 0.5F, height - 0.5F},
                                dgui::WithAlpha(palette.border, 180),
                                maximized ? 0.0F : 8.0F * uiScale, 0.5F * uiScale));
    }
    if (impl_->resetConfirmationOpen) {
        DUCT_TRY_ASSIGN(auto confirmation,
                        DrawResetConfirmation(*desc.dguiFrame, desc.style->typography, palette,
                                              layoutScale, desc.interactionEnabled));
        next.resetConfirmed = confirmation.confirmed;
        next.resetCancelled = confirmation.cancelled;
    }
    DUCT_TRY(root.End());
    impl_->pending.emplace(std::move(next));
    return Result<void>::Ok();
}

auto EditorProductSurface::Commit(const EditorProductSurfaceCommitDesc& desc) -> Result<void> {
    if (!impl_ || !impl_->pending.has_value()) {
        return InvalidState<void>("Editor product surface has no frame to commit");
    }
    if (desc.engine == nullptr || desc.engine->window == nullptr ||
        desc.engine->sceneWorld == nullptr || desc.domain == nullptr || desc.chrome == nullptr ||
        desc.services == nullptr || desc.settings == nullptr ||
        desc.domain->Reflection() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor product commit requires live product services",
                                 ErrorSubsystem::Editor);
    }
    auto& pending = *impl_->pending;
    const bool workspaceGeometryRequired =
        !pending.workspaceIntents.empty() || pending.resetConfirmed ||
        std::ranges::any_of(pending.mainMenuIntents, [](const auto& intent) {
            return std::holds_alternative<EditorShowWorkspacePaneMenuIntent>(intent) ||
                   std::holds_alternative<EditorHideWorkspacePaneMenuIntent>(intent);
        });
    if (workspaceGeometryRequired && !pending.workspaceGeometry.geometry.has_value()) {
        return InvalidState<void>("Workspace intents require solved frame geometry");
    }
    ProductUiState next = impl_->state;
    for (const auto& intent : pending.globalIntents) {
        if (const auto* page = std::get_if<EditorSelectWorkspacePageIntent>(&intent)) {
            next.activePage = page->page;
        } else if (const auto* command = std::get_if<EditorGlobalCommandIntent>(&intent)) {
            DUCT_TRY(ExecuteGlobalCommand(command->command, *desc.domain, *desc.services));
        } else if (std::holds_alternative<EditorToggleDebugSessionIntent>(intent)) {
            DUCT_LOG_WARN(kLogCategory,
                          "Debug session controls are unavailable on the product path");
        } else if (std::holds_alternative<EditorSelectBuildConfigurationIntent>(intent)) {
            DUCT_LOG_WARN(kLogCategory,
                          "Build configuration controls are unavailable on the product path");
        } else if (const auto* scale = std::get_if<EditorSelectUiScaleIntent>(&intent)) {
            DUCT_TRY_ASSIGN(const float selectedScale,
                            ui_runtime::ResolveUiUserScaleMultiplier(scale->scale));
            static_cast<void>(selectedScale);
            desc.settings->SetUiScale(scale->scale);
            next.uiScale = scale->scale;
        }
    }
    DUCT_TRY(DispatchEditorSceneContextToolbarIntents(pending.contextIntents));

    if (pending.sceneUnits.has_value()) {
        auto& units = *pending.sceneUnits;
        DUCT_TRY(DispatchEditorToolboxIntents(next.sceneControls, units.toolboxIntents,
                                              desc.domain->Tools()));
        next.sceneControls.toolRailScrollOffset = units.nextToolRailScrollOffset;
        DUCT_TRY(DispatchEditorSceneViewportIntents(next.viewport, units.viewportIntents, {}));
        if (!pending.paneIntents.hierarchy.empty()) {
            if (next.sceneVisualReview.has_value()) {
                DUCT_TRY(next.sceneVisualReview->Apply(pending.paneIntents.hierarchy));
            } else {
                if (!pending.hierarchy.has_value()) {
                    return InvalidState<void>("Hierarchy intents lost their product projection");
                }
                DUCT_TRY(DispatchEditorHierarchyIntents(
                    next.hierarchy, *pending.hierarchy, pending.paneIntents.hierarchy,
                    *desc.engine->sceneWorld, desc.domain->EditContext()));
            }
        }
        if (!pending.paneIntents.inspector.empty()) {
            DUCT_TRY(RouteEditorInspectorIntents({.visualReview = next.sceneVisualReview.has_value()
                                                                      ? &*next.sceneVisualReview
                                                                      : nullptr,
                                                  .dispatcher = &impl_->inspectorDispatcher,
                                                  .state = &next.inspector,
                                                  .projection = &*pending.inspector,
                                                  .intents = pending.paneIntents.inspector,
                                                  .sceneWorld = desc.engine->sceneWorld,
                                                  .reflection = desc.domain->Reflection(),
                                                  .editContext = &desc.domain->EditContext()}));
        }
        if (!pending.paneIntents.assetBrowser.empty()) {
            if (next.assetBrowserVisualReview.has_value()) {
                DUCT_TRY(next.assetBrowserVisualReview->Apply(pending.paneIntents.assetBrowser));
            } else {
                if (!pending.assetBrowser.has_value()) {
                    return InvalidState<void>("Asset Browser intents lost their projection");
                }
                DUCT_TRY(DispatchEditorAssetBrowserIntents(next.assetBrowser, *pending.assetBrowser,
                                                           pending.paneIntents.assetBrowser,
                                                           pending.assetBrowser->Capabilities()));
            }
        }
        if (!pending.paneIntents.outputLog.empty()) {
            DUCT_TRY(DispatchEditorOutputLogIntents(next.outputLog, *pending.outputLog,
                                                    pending.paneIntents.outputLog));
        }
        if (!pending.paneIntents.console.empty()) {
            if (!next.consoleVisualReview.has_value()) {
                return InvalidState<void>("Console intents have no visual-review owner");
            }
            DUCT_TRY(next.consoleVisualReview->Apply(pending.paneIntents.console));
        }
    }

    for (const auto& intent : pending.workspaceIntents) {
        if (const auto* activate = std::get_if<EditorActivatePaneTabIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->ActivatePaneTab(*activate));
        } else if (const auto* close = std::get_if<EditorClosePaneIntent>(&intent)) {
            DUCT_TRY(
                impl_->workspaceSession->ClosePane(*close, *pending.workspaceGeometry.geometry));
        } else if (const auto* show = std::get_if<EditorShowPaneIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->ShowPane(*show, *pending.workspaceGeometry.geometry,
                                                       impl_->paneKeys));
        } else if (const auto* reset = std::get_if<EditorResetWorkspaceIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->ResetWorkspace(
                *reset, *pending.workspaceGeometry.geometry, impl_->paneKeys,
                pending.productLayout.workspaceMetrics));
        } else if (const auto* resizePress =
                       std::get_if<EditorPressWorkspaceResizeIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->PressResize(
                *resizePress, *pending.workspaceGeometry.geometry));
        } else if (const auto* resizeMove =
                       std::get_if<EditorMoveWorkspaceResizeIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->MoveResize(*resizeMove));
        } else if (const auto* resizeRelease =
                       std::get_if<EditorReleaseWorkspaceResizeIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->ReleaseResize(*resizeRelease));
        } else if (const auto* press = std::get_if<EditorPressPaneTabIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->PressPaneTab(*press));
        } else if (const auto* move = std::get_if<EditorMovePaneTabIntent>(&intent)) {
            const EditorWorkspaceGeometry* geometry = pending.workspaceGeometry.geometry.has_value()
                                                          ? &*pending.workspaceGeometry.geometry
                                                          : nullptr;
            DUCT_TRY(impl_->workspaceSession->MovePaneTab(*move, geometry));
        } else if (const auto* release = std::get_if<EditorReleasePaneTabIntent>(&intent)) {
            const EditorWorkspaceGeometry* geometry = pending.workspaceGeometry.geometry.has_value()
                                                          ? &*pending.workspaceGeometry.geometry
                                                          : nullptr;
            DUCT_TRY(impl_->workspaceSession->ReleasePaneTab(*release, geometry));
        } else if (const auto* spanPress =
                       std::get_if<EditorPressBottomStripSpanGripIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->PressBottomStripSpanGrip(*spanPress));
        } else if (const auto* spanMove =
                       std::get_if<EditorMoveBottomStripSpanGripIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->MoveBottomStripSpanGrip(
                *spanMove, *pending.workspaceGeometry.geometry));
        } else if (const auto* spanRelease =
                       std::get_if<EditorReleaseBottomStripSpanGripIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->ReleaseBottomStripSpanGrip(*spanRelease));
        } else if (const auto* groupPress = std::get_if<EditorPressPaneGroupDragIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->PressPaneGroupDrag(*groupPress));
        } else if (const auto* groupMove = std::get_if<EditorMovePaneGroupDragIntent>(&intent)) {
            const EditorWorkspaceGeometry* geometry = pending.workspaceGeometry.geometry.has_value()
                                                          ? &*pending.workspaceGeometry.geometry
                                                          : nullptr;
            DUCT_TRY(impl_->workspaceSession->MovePaneGroupDrag(*groupMove, geometry));
        } else if (const auto* groupRelease =
                       std::get_if<EditorReleasePaneGroupDragIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->ReleasePaneGroupDrag(*groupRelease));
        } else if (std::holds_alternative<EditorCancelWorkspaceGestureIntent>(intent)) {
            impl_->workspaceSession->CancelWorkspaceGesture();
        } else if (const auto* deck = std::get_if<EditorSetContextDeckExpandedIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->SetContextDeckExpanded(
                *deck, *pending.workspaceGeometry.geometry));
        } else if (const auto* collapse =
                       std::get_if<EditorSetBottomStripCollapsedIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->SetBottomStripCollapsed(
                *collapse, *pending.workspaceGeometry.geometry));
        }
    }

    if (pending.resetConfirmed) {
        DUCT_TRY(impl_->workspaceSession->ResetWorkspace(
            {.baseRevision = impl_->workspaceSession->Revision(),
             .geometryGeneration = pending.workspaceGeometry.generation,
             .sizeTier = pending.workspaceGeometry.geometry->sizeTier},
            *pending.workspaceGeometry.geometry, impl_->paneKeys,
            pending.productLayout.workspaceMetrics));
        impl_->resetConfirmationOpen = false;
    } else if (pending.resetCancelled) {
        impl_->resetConfirmationOpen = false;
    }

    const bool mainMenuOwnerRemainsActive = next.activePage == pending.mainMenuPage;
    for (const auto& intent : pending.mainMenuIntents) {
        if (!mainMenuOwnerRemainsActive) {
            break;
        }
        if (const auto* show = std::get_if<EditorShowWorkspacePaneMenuIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->ShowPane(
                {.pane = show->pane,
                 .baseRevision = impl_->workspaceSession->Revision(),
                 .geometryGeneration = pending.workspaceGeometry.generation,
                 .sizeTier = pending.workspaceGeometry.geometry->sizeTier},
                *pending.workspaceGeometry.geometry, impl_->paneKeys));
        } else if (const auto* hide = std::get_if<EditorHideWorkspacePaneMenuIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->ClosePane(
                {.pane = hide->pane,
                 .baseRevision = impl_->workspaceSession->Revision(),
                 .geometryGeneration = pending.workspaceGeometry.generation,
                 .sizeTier = pending.workspaceGeometry.geometry->sizeTier},
                *pending.workspaceGeometry.geometry));
        } else if (std::holds_alternative<EditorResetWorkspaceMenuIntent>(intent)) {
            impl_->resetConfirmationOpen = true;
        }
    }

    Result<void> windowAction = Result<void>::Ok();
    if (pending.windowAction == ProductWindowAction::Minimize) {
        windowAction = desc.chrome->Minimize(*desc.engine->window);
    } else if (pending.windowAction == ProductWindowAction::MaximizeOrRestore) {
        windowAction = desc.chrome->MaximizeOrRestore(*desc.engine->window);
    } else if (pending.windowAction == ProductWindowAction::Close) {
        windowAction = desc.chrome->RequestClose(*desc.engine->window);
    }
    DUCT_TRY(std::move(windowAction));
    impl_->state = std::move(next);
    impl_->pending.reset();
    return Result<void>::Ok();
}

void EditorProductSurface::AbortFrame() noexcept {
    if (impl_) {
        impl_->pending.reset();
    }
}

auto EditorProductSurface::HasPendingFrame() const noexcept -> bool {
    return impl_ != nullptr && impl_->pending.has_value();
}

} // namespace duct::editor
