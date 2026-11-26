#include "editor-app/app/product/editor_product_surface.h"
#include "editor-app/app/product/editor_lighting_bake.h"
#include "editor-app/app/product/editor_profiler_model.h"
#include "editor-app/app/render/editor_asset_thumbnails.h"
#include "editor_project_assets.h"
#include "engine/core/profiler/profiler.h"

#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "editor-app/app/product/composition/editor_product_layout.h"
#include "editor-app/app/product/composition/editor_product_main_menu.h"
#include "editor-app/app/product/composition/editor_scene_product_units.h"
#include "editor-app/app/product/development/editor_asset_browser_visual_review.h"
#include "editor-app/app/product/development/editor_console_visual_review.h"
#include "editor-app/app/product/development/editor_scene_visual_review.h"
#include "editor-app/app/product/diagnostics/editor_output_log_store.h"
#include "editor-app/app/product/dispatch/editor_asset_browser_session.h"
#include "editor-app/app/product/dispatch/editor_hierarchy_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_input_ownership.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_route.h"
#include "editor-app/app/product/dispatch/editor_output_log_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_scene_controls_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_scene_intent_dispatcher.h"
#include "editor-app/app/product/editor_asset_browser_path_form.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_product_floating_tool_windows.h"
#include "editor-app/app/product/editor_product_settings.h"
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
#include "editor-app/app/product/projection/editor_hierarchy_projector.h"
#include "editor-app/app/product/projection/editor_inspector_projector.h"
#include "editor-app/app/product/projection/editor_output_log_projector.h"
#include "editor-app/app/product/projection/editor_scene_controls_projector.h"
#include "editor-app/app/product/projection/editor_scene_projector.h"
#include "editor-app/app/workbench/command/editor_command_router.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workspace/editor_scene_pane_frame_context.h"
#include "editor-app/app/workspace/editor_workspace_composition.h"
#include "editor-app/app/workspace/editor_workspace_layout_ops.h"
#include "editor-app/app/workspace/editor_workspace_session.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/log.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_binding_registry.h"
#include "engine/ui/editor_framework/editor_builtin_actions.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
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
#include <cstddef>
#include <cstdint>
#include <filesystem>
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

auto ProjectStatusBarFeedback(StatusBarModel model, std::string_view operationFeedback,
                              std::string_view assetDiagnostic) noexcept -> StatusBarModel {
    model.message = operationFeedback.empty() ? assetDiagnostic : operationFeedback;
    return model;
}

namespace {

constexpr log::Category kLogCategory{"EditorProductSurface"};
constexpr float kPrimaryDividerX = 167.0F;
constexpr float kPrimaryContentX = 177.0F;
constexpr HierarchyCapabilities kHierarchyCapabilities{.visibility = true, .locking = true};

enum class ProductWindowAction : std::uint8_t {
    None,
    Minimize,
    ToggleMaximize,
    Close,
};

struct ProductChromeGeometry {
    dgui::Vec2 origin{};
    float primaryDividerX = 0.0F;
    float primaryContentX = 0.0F;
    dgui::Rect brand{};
    dgui::Rect menus{};
    dgui::Rect project{};
    dgui::Rect minimize{};
    dgui::Rect maximize{};
    dgui::Rect close{};
};

struct ChromeMenuChip {
    const CommandMenuDescription* menu = nullptr;
    std::string popupId;
    dgui::Rect rect;
    bool hovered = false;
    bool open = false;
    bool openRequested = false;
};

struct ProductChromeInteractions {
    dgui::HitTargetResult project{};
    std::vector<ChromeMenuChip> menus;
};

// Cross-frame UI preference. Commit writes it back only after intents apply; Abort
// leaves it unchanged.
struct ProductUiState {
    WorkspacePage activePage = WorkspacePage::Scene;
    bool statsOverlay = false;
    SceneControlsUiState sceneControls{};
    std::optional<math::float3> viewportPastePosition{};
    std::optional<ViewportLightPlacement> viewportLightPlacement{};
    HierarchyUiState hierarchy{};
    InspectorUiState inspector{};
    editor_widgets::ColorPickerState quickPropertyColor{};
    AssetBrowserProductState assetBrowser{};
    OutputLogUiState outputLog{};
    std::optional<ConsoleVisualReview> consoleVisualReview{};
    std::optional<SceneVisualReview> sceneVisualReview{};
    std::optional<AssetBrowserVisualReview> assetBrowserVisualReview{};
};

// This Draw's solved geometry plus the generation stamped into Workspace intents.
struct PendingWorkspaceGeometry {
    std::optional<workspace::Geometry> geometry{};
    std::uint64_t generation = 0;
};

// This-frame freeze: projections and intents from Draw. Created on Draw success, taken
// by Commit on entry, discarded by Abort. outputLog borrows Impl::outputLogStore only
// while this object is alive.
struct PendingProductFrame {
    std::optional<profiler::DrawResult> profiler;
    std::uint64_t sceneDocumentGeneration = 0;
    std::uint64_t sceneSelectionGeneration = 0;
    std::uint64_t propertyInputGeneration = 0;
    std::optional<SceneProjection> scene{};
    std::optional<HierarchyProjection> hierarchy{};
    std::optional<InspectorProjection> inspector{};
    std::optional<AssetBrowserProjection> assetBrowser{};
    const OutputLogProjection* outputLog = nullptr;
    std::vector<ProductMenuIntent> menuIntents{};
    WorkspacePage mainMenuPage = WorkspacePage::Scene;
    std::vector<GlobalToolbarIntent> globalIntents{};
    std::vector<ContextToolbarIntent> contextIntents{};
    inspector::DrawResult quickProperties{};
    std::optional<SceneProductUnitsResult> sceneUnits{};
    ScenePaneIntentCollector paneIntents{};
    std::vector<workspace::Intent> workspaceIntents{};
    std::vector<workspace::FloatingWindowPlacement> floatingWindowPlacements{};
    std::vector<dgui::PlatformViewportId> floatingWindowMaximizeRequests{};
    PendingWorkspaceGeometry workspaceGeometry{};
    ProductLayout productLayout{};
    ProductWindowAction windowAction = ProductWindowAction::None;
    bool resetConfirmed = false;
    bool resetCancelled = false;
    bool assetPathSubmitted = false;
    bool assetPathCancelled = false;
    bool dismissPlayError = false;
    bool openPreferences = false;
    std::optional<settings::DrawResult> settings;
};

[[nodiscard]] auto SceneViewportDeviceCapabilities(const app::EngineContext& engine)
    -> SceneViewportCapabilities {
    return {.layoutControl = true,
            .wireframeShading = engine.rhiDevice->GetFeatureProfile().supportsWireframeFill};
}

[[nodiscard]] auto LayoutContainsPane(const workspace::Layout& layout, const PaneStableKey& pane)
    -> bool {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* group = std::get_if<workspace::PaneGroup>(&node.content);
        if (group == nullptr) {
            continue;
        }
        if (std::ranges::find(group->tabs, pane) != group->tabs.end()) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto RequestedContextDeckExpansion(const ToolboxIntent& intent) noexcept
    -> std::optional<bool> {
    if (const auto* open = std::get_if<SetToolboxContextDeckOpenIntent>(&intent)) {
        return open->open;
    }
    const auto* deck = std::get_if<SceneContextDeckIntent>(&intent);
    if (deck != nullptr && std::holds_alternative<CollapseSceneContextDeckIntent>(*deck)) {
        return false;
    }
    return std::nullopt;
}

[[nodiscard]] auto Srgb(std::uint8_t red, std::uint8_t green, std::uint8_t blue,
                        std::uint8_t alpha = 255) noexcept -> dgui::Color {
    return dgui::PackColor(
        ui_theme::MakeLinearColorFromSrgb8(red, green, blue, static_cast<float>(alpha) / 255.0F));
}

[[nodiscard]] auto BuildProductPalette(const ProductResolvedStyle& style)
    -> Result<ProductPalette> {
    ProductPalette palette{};
    const auto assign = [&](dgui::Color& target, ui_theme::ColorRole role) -> Result<void> {
        DUCT_TRY_ASSIGN(target, style.Color(role));
        return Result<void>::Ok();
    };
    DUCT_TRY(assign(palette.chrome, ui_theme::ColorRole::SurfaceChrome));
    DUCT_TRY(assign(palette.canvas, ui_theme::ColorRole::SurfaceCanvas));
    DUCT_TRY(assign(palette.browser, ui_theme::ColorRole::SurfacePreview));
    DUCT_TRY(assign(palette.panel, ui_theme::ColorRole::SurfacePanel));
    DUCT_TRY(assign(palette.contextToolbar, ui_theme::ColorRole::SurfaceMetadata));
    DUCT_TRY(assign(palette.toolbar, ui_theme::ColorRole::SurfaceToolbar));
    DUCT_TRY(assign(palette.raised, ui_theme::ColorRole::SurfaceRaised));
    DUCT_TRY(assign(palette.raisedHover, ui_theme::ColorRole::SurfaceRaisedHover));
    DUCT_TRY(assign(palette.control, ui_theme::ColorRole::SurfaceControl));
    DUCT_TRY(assign(palette.controlHover, ui_theme::ColorRole::SurfaceControlHover));
    DUCT_TRY(assign(palette.inset, ui_theme::ColorRole::SurfaceInset));
    DUCT_TRY(assign(palette.thumbnail, ui_theme::ColorRole::SurfaceThumbnail));
    DUCT_TRY(assign(palette.popup, ui_theme::ColorRole::SurfacePopup));
    DUCT_TRY(assign(palette.border, ui_theme::ColorRole::Border));
    DUCT_TRY(assign(palette.borderStrong, ui_theme::ColorRole::BorderStrong));
    DUCT_TRY(assign(palette.divider, ui_theme::ColorRole::Divider));
    DUCT_TRY(assign(palette.text, ui_theme::ColorRole::TextPrimary));
    DUCT_TRY(assign(palette.textSecondary, ui_theme::ColorRole::TextSecondary));
    DUCT_TRY(assign(palette.textMuted, ui_theme::ColorRole::TextDisabled));
    DUCT_TRY(assign(palette.textOnAccent, ui_theme::ColorRole::TextOnAccent));
    DUCT_TRY(assign(palette.accent, ui_theme::ColorRole::Accent));
    DUCT_TRY(assign(palette.accentHigh, ui_theme::ColorRole::AccentHovered));
    DUCT_TRY(assign(palette.accentBorder, ui_theme::ColorRole::AccentActive));
    DUCT_TRY(assign(palette.surfaceActive, ui_theme::ColorRole::SurfaceActive));
    DUCT_TRY(assign(palette.surfaceSelected, ui_theme::ColorRole::SurfaceSelected));
    DUCT_TRY(assign(palette.shadow, ui_theme::ColorRole::NavigationShadow));
    DUCT_TRY(assign(palette.info, ui_theme::ColorRole::Info));
    DUCT_TRY(assign(palette.success, ui_theme::ColorRole::Success));
    DUCT_TRY(assign(palette.warning, ui_theme::ColorRole::Warning));
    DUCT_TRY(assign(palette.error, ui_theme::ColorRole::Error));
    DUCT_TRY(assign(palette.dangerHover, ui_theme::ColorRole::DangerHovered));
    DUCT_TRY(assign(palette.gizmoX, ui_theme::ColorRole::GizmoX));
    DUCT_TRY(assign(palette.gizmoY, ui_theme::ColorRole::GizmoY));
    DUCT_TRY(assign(palette.gizmoZ, ui_theme::ColorRole::GizmoZ));
    return Result<ProductPalette>::Ok(palette);
}

[[nodiscard]] auto ToDguiRect(const workspace::LogicalRect& rect) noexcept -> dgui::Rect {
    return {
        .min = {.x = rect.x, .y = rect.y},
        .max = {.x = rect.x + rect.width, .y = rect.y + rect.height},
    };
}

[[nodiscard]] auto BuildContextToolbarStyle(const ProductPalette& palette) noexcept
    -> ContextToolbarStyle {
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

[[nodiscard]] auto BuildStatusBarStyle(const ProductPalette& palette) noexcept -> StatusBarStyle {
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

[[nodiscard]] auto BuildChromeGeometry(float width, float titleBarHeight, float uiScale,
                                       dgui::Vec2 origin) noexcept -> ProductChromeGeometry {
    const float primaryDividerX = origin.x + kPrimaryDividerX * uiScale;
    const float primaryContentX = origin.x + kPrimaryContentX * uiScale;
    const float buttonWidth = 46.0F * uiScale;
    const float right = origin.x + width;
    const float bottom = origin.y + titleBarHeight;
    const float closeX = right - buttonWidth;
    const float maximizeX = closeX - buttonWidth;
    const float minimizeX = maximizeX - buttonWidth;
    const float projectX = minimizeX - 168.0F * uiScale;
    return {
        .origin = origin,
        .primaryDividerX = primaryDividerX,
        .primaryContentX = primaryContentX,
        .brand = {.min = origin, .max = {primaryDividerX, bottom}},
        .menus = {.min = {primaryDividerX, origin.y}, .max = {primaryContentX, bottom}},
        .project = {.min = {projectX, origin.y + 6.0F * uiScale},
                    .max = {projectX + 160.0F * uiScale, origin.y + 38.0F * uiScale}},
        .minimize = {.min = {minimizeX, origin.y}, .max = {maximizeX, bottom}},
        .maximize = {.min = {maximizeX, origin.y}, .max = {closeX, bottom}},
        .close = {.min = {closeX, origin.y}, .max = {right, bottom}},
    };
}

[[nodiscard]] auto ToChromeRect(const dgui::Rect& rect) noexcept -> platform::WindowChromeRect {
    return {.x = static_cast<std::int32_t>(rect.min.x),
            .y = static_cast<std::int32_t>(rect.min.y),
            .width = static_cast<std::int32_t>(rect.Width()),
            .height = static_cast<std::int32_t>(rect.Height())};
}

void AddHitRegion(platform::WindowHitTestProvider& provider, platform::WindowHitTestRegion region,
                  const dgui::Rect& rect) {
    if (dgui::IsFiniteNonEmptyRect(rect)) {
        provider.regions.push_back({.region = region, .rect = ToChromeRect(rect)});
    }
}

[[nodiscard]] auto SubmitChromeHitTest(platform::Window& window, ChromeController& chrome,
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

[[nodiscard]] auto DrawCenteredText(dgui::Canvas& canvas, const ui_theme::FontBinding& font,
                                    const dgui::Rect& rect, std::string_view text,
                                    dgui::Color color) -> Result<void> {
    DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(font, text));
    return canvas.AddText(font,
                          {.x = rect.min.x + (rect.Width() - size.x) * 0.5F,
                           .y = rect.min.y + (rect.Height() - size.y) * 0.5F},
                          color, text);
}

[[nodiscard]] auto DrawLeftText(dgui::Canvas& canvas, const ui_theme::FontBinding& font,
                                const dgui::Rect& rect, std::string_view text, dgui::Color color,
                                float inset) -> Result<void> {
    DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(font, text));
    return canvas.AddText(
        font, {.x = rect.min.x + inset, .y = rect.min.y + (rect.Height() - size.y) * 0.5F}, color,
        text);
}

[[nodiscard]] auto ResolveChromeInteractions(const dgui::Context& context, dgui::Canvas& canvas,
                                             const ProductChromeGeometry& geometry,
                                             const ProductTypography& typography,
                                             ui_runtime::LayoutScale layoutScale,
                                             bool interactionEnabled)
    -> Result<ProductChromeInteractions> {
    ProductChromeInteractions result;
    DUCT_TRY_ASSIGN(result.project, canvas.HitTarget({.id = {.value = "editor.chrome.project"},
                                                      .rect = geometry.project,
                                                      .disabled = !interactionEnabled}));
    DUCT_TRY_ASSIGN(auto input, dgui::QueryInputState(context));
    const float scale = layoutScale.Value();
    const float gap = 8.0F * scale;
    const float height = 24.0F * scale;
    const float padding = 6.0F * scale;
    const float y = geometry.menus.min.y + (geometry.menus.Height() - height) * 0.5F;
    float x = geometry.primaryContentX;
    std::optional<std::size_t> openIndex;
    std::optional<std::size_t> hoveredIndex;
    std::optional<std::size_t> clickedIndex;
    for (const auto& menu : kMainCommandMenus) {
        DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(typography.panelTitle, menu.label));
        ChromeMenuChip chip{
            .menu = &menu,
            .popupId = "editor.product.main_menu." + std::string(menu.label) + ".popup",
            .rect = {.min = {x, y}, .max = {x + size.x + padding * 2.0F, y + height}},
        };
        DUCT_TRY_ASSIGN(chip.open, dgui::IsPopupOpen(context, chip.popupId));
        DUCT_TRY_ASSIGN(auto hit, canvas.HitTarget({.id = {.value = chip.popupId + ".trigger"},
                                                    .rect = chip.rect,
                                                    .disabled = !interactionEnabled}));
        chip.hovered = interactionEnabled && input.pointerHoverAllowed &&
                       input.pointerPositionValid &&
                       dgui::ContainsPoint(chip.rect, input.pointerPosition);
        const auto index = result.menus.size();
        if (chip.open) {
            openIndex = index;
        }
        if (chip.hovered) {
            hoveredIndex = index;
        }
        if (hit.pressed) {
            clickedIndex = index;
        }
        x = chip.rect.max.x + gap;
        result.menus.push_back(std::move(chip));
    }
    // Native popup arbitration blocks background hit items; the open menu's chips still own
    // their catalog-approved geometric hover and click regions.
    if (openIndex.has_value() && hoveredIndex.has_value() && input.primaryPointerReleased) {
        clickedIndex = hoveredIndex;
    }
    const auto target = clickedIndex.has_value() ? clickedIndex
                        : openIndex.has_value()  ? hoveredIndex
                                                 : std::nullopt;
    if (target.has_value()) {
        const bool toggleClosed = clickedIndex == openIndex && clickedIndex.has_value();
        if (openIndex.has_value() && (*target != *openIndex || toggleClosed)) {
            DUCT_TRY(dgui::ClosePopup(context, result.menus[*openIndex].popupId));
            result.menus[*openIndex].open = false;
        }
        if (!toggleClosed) {
            auto& chip = result.menus[*target];
            chip.openRequested = !chip.open;
            chip.open = true;
        }
    }
    return Result<ProductChromeInteractions>::Ok(std::move(result));
}

[[nodiscard]] auto DrawProductChrome(const dgui::Context& context, dgui::Canvas& canvas,
                                     const ProductChromeGeometry& geometry,
                                     const ProductChromeInteractions& interaction,
                                     const ProductPalette& palette,
                                     const ProductTypography& typography,
                                     std::string_view documentLabel, std::string_view projectLabel,
                                     bool maximized, ui_runtime::LayoutScale layoutScale,
                                     bool interactionEnabled) -> Result<ProductWindowAction> {
    const float uiScale = layoutScale.Value();
    DUCT_TRY(canvas.AddRectFilled(geometry.origin, geometry.close.max, palette.chrome));
    if (interaction.project.hovered) {
        DUCT_TRY(canvas.AddRectFilled(geometry.project.min, geometry.project.max,
                                      palette.controlHover, 1.5F * uiScale));
    } else {
        DUCT_TRY(canvas.AddRectFilled(geometry.project.min, geometry.project.max, palette.control,
                                      1.5F * uiScale));
    }
    DUCT_TRY(canvas.AddRect(geometry.project.min, geometry.project.max,
                            dgui::WithAlpha(palette.border, 170), 1.5F * uiScale));

    DUCT_TRY(canvas.AddIcon(
        ui_theme::EditorIconRole::DuctLogo,
        {geometry.origin.x + 7.0F * uiScale, geometry.origin.y + 10.0F * uiScale},
        {geometry.origin.x + 31.0F * uiScale, geometry.origin.y + 34.0F * uiScale}, 0xFFFFFFFFU));
    DUCT_TRY(canvas.AddIcon(
        ui_theme::EditorIconRole::DuctEditorWordmark,
        {geometry.origin.x + 38.0F * uiScale, geometry.origin.y + 13.0F * uiScale},
        {geometry.origin.x + 158.0F * uiScale, geometry.origin.y + 31.0F * uiScale}, 0xFFFFFFFFU));
    DUCT_TRY(editor_widgets::DrawCompactDivider(
        canvas, {.orientation = editor_widgets::CompactDividerOrientation::Vertical,
                 .position = geometry.primaryDividerX,
                 .start = geometry.origin.y,
                 .end = geometry.close.max.y,
                 .baseColor = palette.chrome}));
    const float chipRadius = 3.0F * uiScale;
    for (const auto& chip : interaction.menus) {
        if (chip.open) {
            DUCT_TRY(canvas.AddRectFilled(chip.rect.min, chip.rect.max, palette.surfaceActive,
                                          chipRadius));
        } else if (chip.hovered) {
            DUCT_TRY(canvas.AddRectFilled(chip.rect.min, chip.rect.max, palette.controlHover,
                                          chipRadius));
        }
        DUCT_TRY(DrawCenteredText(canvas, typography.panelTitle, chip.rect, chip.menu->label,
                                  palette.textSecondary));
    }
    const float documentLeft = interaction.menus.back().rect.max.x + 8.0F * uiScale;
    const float documentRight = geometry.project.min.x - 8.0F * uiScale;
    if (documentRight > documentLeft) {
        const auto& font = typography.chromeTitle;
        DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(font, documentLabel));
        const float centeredX = (geometry.origin.x + geometry.close.max.x - size.x) * 0.5F;
        // Keep the window-centered title within the space left by the measured menu and project.
        const float x =
            std::clamp(centeredX, documentLeft, std::max(documentLeft, documentRight - size.x));
        DUCT_TRY_ASSIGN(auto clip,
                        canvas.BeginClipScope({.min = {documentLeft, geometry.origin.y},
                                               .max = {documentRight, geometry.close.max.y},
                                               .intersect = true}));
        DUCT_TRY(canvas.AddText(
            font, {.x = x, .y = (geometry.origin.y + geometry.close.max.y - size.y) * 0.5F},
            palette.textSecondary, documentLabel));
        DUCT_TRY(clip.End());
    }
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

    const auto drawWindowButton = [&](std::string_view id, const dgui::Rect& rect,
                                      editor_widgets::WindowChromeButtonRole role) -> Result<bool> {
        DUCT_TRY_ASSIGN(auto button,
                        editor_widgets::WindowChromeButton(
                            context, canvas,
                            {.id = {.value = id},
                             .rect = rect,
                             .kind = editor_widgets::WindowChromeButtonKind::MainWindow,
                             .role = role,
                             .maximized = maximized,
                             .interactionEnabled = interactionEnabled,
                             .scale = layoutScale}));
        return Result<bool>::Ok(button.pressed);
    };
    DUCT_TRY_ASSIGN(const bool minimize,
                    drawWindowButton("editor.chrome.minimize", geometry.minimize,
                                     editor_widgets::WindowChromeButtonRole::Minimize));
    DUCT_TRY_ASSIGN(const bool maximize,
                    drawWindowButton("editor.chrome.maximize", geometry.maximize,
                                     editor_widgets::WindowChromeButtonRole::ToggleMaximize));
    DUCT_TRY_ASSIGN(const bool close,
                    drawWindowButton("editor.chrome.close", geometry.close,
                                     editor_widgets::WindowChromeButtonRole::Close));

    if (minimize) {
        return Result<ProductWindowAction>::Ok(ProductWindowAction::Minimize);
    }
    if (maximize) {
        return Result<ProductWindowAction>::Ok(ProductWindowAction::ToggleMaximize);
    }
    if (close) {
        return Result<ProductWindowAction>::Ok(ProductWindowAction::Close);
    }
    return Result<ProductWindowAction>::Ok(ProductWindowAction::None);
}

[[nodiscard]] auto DrawUnavailable(dgui::Canvas& canvas, const dgui::Rect& rect,
                                   std::string_view reason, const ProductTypography& typography,
                                   const ProductPalette& palette,
                                   ui_runtime::LayoutScale layoutScale) -> Result<void> {
    if (!dgui::IsFiniteNonEmptyRect(rect)) {
        return Result<void>::Ok();
    }
    return DrawUnavailableSurface(
        canvas, {.rect = rect,
                 .availability = {.state = SurfaceAvailabilityState::Unavailable, .reason = reason},
                 .titleFont = typography.panelTitle,
                 .bodyFont = typography.body,
                 .background = palette.canvas,
                 .titleColor = palette.text,
                 .reasonColor = palette.textMuted,
                 .uiScale = layoutScale});
}

[[nodiscard]] auto UnavailablePageReason(WorkspacePage page) -> Result<std::string_view> {
    switch (page) {
    case WorkspacePage::Materials:
        return Result<std::string_view>::Ok(
            "Material document and graph services are not implemented on the product path.");
    case WorkspacePage::Animation:
        return Result<std::string_view>::Ok(
            "Animation clip and timeline services are not implemented on the product path.");
    case WorkspacePage::Profiler:
    case WorkspacePage::Scene:
        break;
    }
    return Result<std::string_view>::Err(
        ErrorCode::InvalidData, "Workspace has a live product surface", ErrorSubsystem::Editor);
}

[[nodiscard]] auto DrawStatusBar(dgui::Canvas& canvas, const dgui::Rect& rect,
                                 const ProductFrameView& frame, WorkspacePage activePage,
                                 const ProductTypography& typography, const ProductPalette& palette,
                                 ui_runtime::LayoutScale layoutScale,
                                 std::string_view operationFeedback,
                                 std::string_view assetDiagnostic, const LightingBake* lighting)
    -> Result<void> {
    if (!dgui::IsFiniteNonEmptyRect(rect)) {
        return Result<void>::Ok();
    }
    const std::string selected =
        std::to_string(frame.selectedEntities.size()) +
        (frame.selectedEntities.size() == 1 ? " Object Selected" : " Objects Selected");
    const std::string tool = "Tool: " + std::string(frame.activeToolName);
    std::string workspace = "Workspace: Scene";
    if (activePage == WorkspacePage::Materials) {
        workspace = "Workspace: Materials";
    } else if (activePage == WorkspacePage::Animation) {
        workspace = "Workspace: Animation";
    } else if (activePage == WorkspacePage::Profiler) {
        workspace = "Workspace: Profiler";
    }
    std::vector left{StatusBarSegmentModel{.stableId = "status.selection",
                                           .label = selected,
                                           .tone = StatusBarTextTone::Secondary},
                     StatusBarSegmentModel{.stableId = "status.tool",
                                           .label = tool,
                                           .tone = StatusBarTextTone::Muted}};
    std::string lightingLabel;
    if (lighting) {
        const auto text = lighting->StatusText();
        if (!text.empty()) {
            lightingLabel = "Lighting: " + text;
            left.push_back({.stableId = "status.lighting",
                            .label = lightingLabel,
                            .tone = lighting->ActivityText().empty()
                                        ? StatusBarTextTone::Muted
                                        : StatusBarTextTone::Secondary});
        }
    }
    const std::array right{StatusBarSegmentModel{.stableId = "status.document",
                                                 .label = frame.activeDocumentName,
                                                 .tone = StatusBarTextTone::Standard},
                           StatusBarSegmentModel{.stableId = "status.workspace",
                                                 .label = workspace,
                                                 .tone = StatusBarTextTone::Muted}};
    const bool ready = frame.viewportDiagnostic == ViewportPreviewDiagnosticState::Ready;
    const std::string_view readiness =
        ready ? std::string_view{"Editor Ready"}
              : (frame.viewportDiagnosticMessage.empty() ? std::string_view{"Viewport unavailable"}
                                                         : frame.viewportDiagnosticMessage);
    return ::duct::editor::DrawStatusBar(
        canvas,
        {.layout = {.rect = rect, .topBorderY = std::floor(rect.min.y)},
         .model = ProjectStatusBarFeedback({.leftSegments = left,
                                            .rightSegments = right,
                                            .readinessLabel = readiness,
                                            .readinessTone = ready ? StatusBarReadinessTone::Ready
                                                                   : StatusBarReadinessTone::Error},
                                           operationFeedback, assetDiagnostic),
         .fonts = {.body = typography.body, .annotation = typography.annotation},
         .style = BuildStatusBarStyle(palette),
         .uiScale = layoutScale});
}

struct AssetPathFormResult {
    bool submitted = false;
    bool cancelled = false;
};

[[nodiscard]] auto DrawAssetPathForm(dgui::Frame& frame, AssetPathForm& form,
                                     const ProductTypography& typography,
                                     const ProductPalette& palette, ui_runtime::LayoutScale scale)
    -> Result<AssetPathFormResult> {
    constexpr std::string_view id = "editor.asset_browser.path_form";
    const std::string_view title = form.folderTrash                                ? "Delete Folder"
                                   : form.action == asset_browser::Action::Trash   ? "Delete Asset"
                                   : form.action == asset_browser::Action::Restore ? "Restore Asset"
                                                                                   : "Move Asset";
    const bool confirmation = form.action == asset_browser::Action::Trash ||
                              form.action == asset_browser::Action::Restore;
    const float modalHeight = form.folderTrash ? 360.0F : 260.0F;
    DUCT_TRY(dgui::OpenPopup(frame.Context(), id));
    DUCT_TRY_ASSIGN(auto popup, dgui::PopupScope::BeginModal(
                                    frame.Context(), {.stableId = id,
                                                      .title = title,
                                                      .initialSize = {480.0F * scale.Value(),
                                                                      modalHeight * scale.Value()},
                                                      .noResize = true,
                                                      .noScrollbar = true,
                                                      .closeOnEscape = true}));
    AssetPathFormResult result;
    if (!popup.IsVisible())
        return Result<AssetPathFormResult>::Ok(result);
    if (form.dialog.phase == AssetPathDialogPhase::Completed) {
        DUCT_TRY(dgui::CloseCurrentPopup(frame.Context()));
        DUCT_TRY(popup.End());
        result.cancelled = true;
        return Result<AssetPathFormResult>::Ok(result);
    }
    DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(frame));
    const auto origin = canvas.WindowPosition();
    const float unit = scale.Value();
    const dgui::Rect rect{origin, {origin.x + 480.0F * unit, origin.y + modalHeight * unit}};
    DUCT_TRY_ASSIGN(auto regions, editor_widgets::ResolveStructuredModalRegions(rect, 52.0F * unit,
                                                                                60.0F * unit));
    DUCT_TRY_ASSIGN(auto shell,
                    editor_widgets::StructuredModal(frame.Context(), canvas,
                                                    {.id = {.value = id},
                                                     .title = title,
                                                     .modalRect = rect,
                                                     .headerRect = regions.headerRect,
                                                     .bodyRect = regions.bodyRect,
                                                     .footerRect = regions.footerRect}));
    const auto& dialog = form.dialog;
    const bool busy = AssetPathDialogBusy(dialog);
    const std::string_view listing =
        form.folderTrash ? std::string_view{dialog.listing} : std::string_view{form.value};
    const std::string_view status =
        dialog.status.empty() && dialog.phase == AssetPathDialogPhase::Executing
            ? kAssetBrowserApplyingAssetOperation
            : std::string_view{dialog.status};
    if (form.folderTrash) {
        DUCT_TRY(
            dgui::SetCursorScreenPosition(frame.Context(), {regions.bodyRect.min.x + 16.0F * unit,
                                                            regions.bodyRect.min.y + 8.0F * unit}));
        DUCT_TRY_ASSIGN(
            auto body,
            dgui::ChildScope::Begin(
                frame.Context(),
                {
                    .stableId = "editor.asset_browser.trash_listing",
                    .size = {regions.bodyRect.max.x - regions.bodyRect.min.x - 32.0F * unit,
                             regions.bodyRect.max.y - regions.bodyRect.min.y - 16.0F * unit},
                    .verticalScrollbarSemanticTarget =
                        "editor.asset_browser.trash_listing.scrollbar",
                }));
        if (!status.empty())
            DUCT_TRY(dgui::TextWrapped(frame.Context(), status, ui_theme::FontRole::Body));
        if (!dialog.error.empty())
            DUCT_TRY(dgui::TextWrapped(frame.Context(), dialog.error, ui_theme::FontRole::Body));
        if (!listing.empty())
            DUCT_TRY(dgui::TextWrapped(frame.Context(), listing, ui_theme::FontRole::Body));
        DUCT_TRY(body.End());
    } else {
        DUCT_TRY(canvas.AddText(
            typography.body, {origin.x + 20.0F * unit, origin.y + 68.0F * unit}, palette.text,
            confirmation
                ? std::string_view{form.displayName.empty() ? form.value : form.displayName}
                : "Destination path relative to Content"));
        DUCT_TRY(dgui::SetCursorScreenPosition(frame.Context(),
                                               {origin.x + 20.0F * unit, origin.y + 96.0F * unit}));
        if (!busy && !confirmation) {
            DUCT_TRY_ASSIGN(auto input,
                            dgui::TextInput(frame.Context(),
                                            dgui::DynamicTextInputDesc{
                                                .id = {.value = "editor.asset_browser.folder_name"},
                                                .value = &form.value,
                                                .font = ui_theme::FontRole::Body,
                                                .width = 440.0F * unit}));
            (void)input;
        }
        if (confirmation)
            DUCT_TRY(canvas.AddText(typography.body,
                                    {origin.x + 20.0F * unit, origin.y + 102.0F * unit},
                                    palette.textSecondary,
                                    form.action == asset_browser::Action::Trash
                                        ? "Check references and move this source to Trash?"
                                        : "Restore this source to its original location?"));
        DUCT_TRY_ASSIGN(auto clip, canvas.BeginClipScope(
                                       {.min = regions.bodyRect.min, .max = regions.bodyRect.max}));
        if (!status.empty())
            DUCT_TRY(canvas.AddText(typography.annotation,
                                    {origin.x + 20.0F * unit, origin.y + 142.0F * unit},
                                    palette.textSecondary, status));
        if (!dialog.error.empty())
            DUCT_TRY(canvas.AddText(
                typography.annotation,
                {origin.x + 20.0F * unit, origin.y + (status.empty() ? 142.0F : 166.0F) * unit},
                palette.textSecondary, dialog.error));
        DUCT_TRY(clip.End());
    }
    const float buttonTop = modalHeight - 46.0F;
    const float buttonBottom = modalHeight - 14.0F;
    auto button = [&](std::string_view buttonId, std::string_view label, float x,
                      editor_widgets::ActionRole role) -> Result<editor_widgets::ButtonResult> {
        return editor_widgets::Button(
            frame.Context(), canvas,
            {.id = {.value = buttonId},
             .rect = {{origin.x + x * unit, origin.y + buttonTop * unit},
                      {origin.x + (x + 88.0F) * unit, origin.y + buttonBottom * unit}},
             .kind = editor_widgets::ButtonKind::Dialog,
             .semantics = {.role = role,
                           .effect = form.action == asset_browser::Action::Trash &&
                                             role == editor_widgets::ActionRole::Primary &&
                                             !dialog.refreshOnly
                                         ? editor_widgets::ActionEffect::DestructiveCommit
                                         : editor_widgets::ActionEffect::Normal},
             .label = label,
             .fontRole = ui_theme::FontRole::Body,
             .disabled =
                 (role == editor_widgets::ActionRole::Primary && (busy || !dialog.canCommit)) ||
                 (role == editor_widgets::ActionRole::Secondary &&
                  dialog.phase == AssetPathDialogPhase::Executing),
             .scale = scale});
    };
    DUCT_TRY_ASSIGN(auto cancel, button("editor.asset_browser.folder_cancel", "Cancel", 276.0F,
                                        editor_widgets::ActionRole::Secondary));
    DUCT_TRY_ASSIGN(auto create, button("editor.asset_browser.path_apply",
                                        AssetPathDialogPrimaryLabel(form.action, dialog), 372.0F,
                                        editor_widgets::ActionRole::Primary));
    result.submitted = create.clicked;
    result.cancelled = dialog.phase != AssetPathDialogPhase::Executing &&
                       (cancel.clicked || shell.closeClicked || popup.Interaction().escapePressed);
    if (result.cancelled)
        DUCT_TRY(dgui::CloseCurrentPopup(frame.Context()));
    DUCT_TRY(popup.End());
    return Result<AssetPathFormResult>::Ok(result);
}

struct ResetConfirmationResult {
    bool confirmed = false;
    bool cancelled = false;
};

[[nodiscard]] auto DrawResetConfirmation(dgui::Frame& frame, const ProductTypography& typography,
                                         const ProductPalette& palette,
                                         ui_runtime::LayoutScale layoutScale,
                                         bool interactionEnabled)
    -> Result<ResetConfirmationResult> {
    constexpr std::string_view kPopupId = "editor.workspace.reset_confirmation";
    const float uiScale = layoutScale.Value();
    DUCT_TRY_ASSIGN(const auto initialLayout,
                    ResolveResetConfirmationLayout(0.0F, 0.0F, layoutScale));
    DUCT_TRY(dgui::OpenPopup(frame.Context(), kPopupId));
    DUCT_TRY_ASSIGN(auto popup,
                    dgui::PopupScope::BeginModal(frame.Context(),
                                                 {.stableId = kPopupId,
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

    DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(frame));
    const auto min = canvas.WindowPosition();
    DUCT_TRY_ASSIGN(const auto layout, ResolveResetConfirmationLayout(min.x, min.y, layoutScale));
    const dgui::Rect modalRect = ToDguiRect(layout.modal);
    const dgui::Rect headerRect = ToDguiRect(layout.header);
    const dgui::Rect bodyRect = ToDguiRect(layout.body);
    const dgui::Rect footerRect = ToDguiRect(layout.footer);
    DUCT_TRY_ASSIGN(auto shell, editor_widgets::StructuredModal(
                                    frame.Context(), canvas,
                                    {.id = {.value = "editor.workspace.reset_confirmation.shell"},
                                     .title = "Reset Workspace",
                                     .titleFontRole = ui_theme::FontRole::PanelTitleStrong,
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
    const dgui::Rect resetRect{
        .min = {.x = footerRect.max.x - 20.0F * uiScale - buttonWidth, .y = buttonY},
        .max = {.x = footerRect.max.x - 20.0F * uiScale, .y = buttonY + buttonHeight}};
    const dgui::Rect cancelRect{
        .min = {.x = resetRect.min.x - buttonGap - buttonWidth, .y = buttonY},
        .max = {.x = resetRect.min.x - buttonGap, .y = buttonY + buttonHeight}};
    DUCT_TRY_ASSIGN(auto cancel, editor_widgets::Button(
                                     frame.Context(), canvas,
                                     {.id = {.value = "editor.workspace.reset_confirmation.cancel"},
                                      .rect = cancelRect,
                                      .kind = editor_widgets::ButtonKind::Dialog,
                                      .semantics = {.role = editor_widgets::ActionRole::Secondary},
                                      .label = "Cancel",
                                      .fontRole = ui_theme::FontRole::Body,
                                      .disabled = !interactionEnabled,
                                      .scale = layoutScale}));
    DUCT_TRY_ASSIGN(auto reset, editor_widgets::Button(
                                    frame.Context(), canvas,
                                    {.id = {.value = "editor.workspace.reset_confirmation.reset"},
                                     .rect = resetRect,
                                     .kind = editor_widgets::ButtonKind::Dialog,
                                     .semantics = {.role = editor_widgets::ActionRole::Primary},
                                     .label = "Reset",
                                     .fontRole = ui_theme::FontRole::Body,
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

[[nodiscard]] auto DrawPlaySessionFailure(dgui::Frame& frame, const DomainSession& domain,
                                          ui_runtime::LayoutScale scale) -> Result<bool> {
    constexpr std::string_view kPopup = "editor.play_session.failure";
    const float unit = scale.Value();
    DUCT_TRY(dgui::OpenPopup(frame.Context(), kPopup));
    DUCT_TRY_ASSIGN(auto popup, dgui::PopupScope::BeginModal(
                                    frame.Context(), {.stableId = kPopup,
                                                      .title = domain.PlaySessionErrorTitle(),
                                                      .initialSize = {560.0F * unit, 256.0F * unit},
                                                      .noResize = true,
                                                      .noScrollbar = true,
                                                      .closeOnEscape = true}));
    if (!popup.IsVisible())
        return Result<bool>::Ok(false);
    DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(frame));
    const auto origin = canvas.WindowPosition();
    const dgui::Rect rect{origin, {origin.x + 560.0F * unit, origin.y + 256.0F * unit}};
    DUCT_TRY_ASSIGN(const auto regions, editor_widgets::ResolveStructuredModalRegions(
                                            rect, 40.0F * unit, 60.0F * unit));
    DUCT_TRY_ASSIGN(auto shell, editor_widgets::StructuredModal(
                                    frame.Context(), canvas,
                                    {.id = {.value = "editor.play_session.failure.shell"},
                                     .title = domain.PlaySessionErrorTitle(),
                                     .titleFontRole = ui_theme::FontRole::PanelTitleStrong,
                                     .modalRect = rect,
                                     .headerRect = regions.headerRect,
                                     .bodyRect = regions.bodyRect,
                                     .footerRect = regions.footerRect}));
    DUCT_TRY(
        dgui::SetCursorScreenPosition(frame.Context(), {regions.bodyRect.min.x + 16.0F * unit,
                                                        regions.bodyRect.min.y + 8.0F * unit}));
    DUCT_TRY_ASSIGN(auto body,
                    dgui::ChildScope::Begin(frame.Context(),
                                            {.stableId = "editor.play_session.failure.body",
                                             .size = {regions.bodyRect.Width() - 32.0F * unit,
                                                      regions.bodyRect.Height() - 16.0F * unit}}));
    DUCT_TRY(dgui::TextWrapped(frame.Context(), FormatError(*domain.PlaySessionError()),
                               ui_theme::FontRole::Body));
    DUCT_TRY(body.End());
    const dgui::Rect button{{rect.max.x - 108.0F * unit, regions.footerRect.min.y + 14.0F * unit},
                            {rect.max.x - 20.0F * unit, regions.footerRect.min.y + 46.0F * unit}};
    DUCT_TRY_ASSIGN(auto close, editor_widgets::Button(
                                    frame.Context(), canvas,
                                    {.id = {.value = "editor.play_session.failure.close"},
                                     .rect = button,
                                     .kind = editor_widgets::ButtonKind::Dialog,
                                     .semantics = {.role = editor_widgets::ActionRole::Secondary,
                                                   .effect = editor_widgets::ActionEffect::Normal},
                                     .label = "Close",
                                     .fontRole = ui_theme::FontRole::Body,
                                     .scale = scale}));
    const bool dismissed = close.clicked || shell.closeClicked || popup.Interaction().escapePressed;
    if (dismissed)
        DUCT_TRY(dgui::CloseCurrentPopup(frame.Context()));
    DUCT_TRY(popup.End());
    return Result<bool>::Ok(dismissed);
}

[[nodiscard]] auto
ExecuteGlobalCommand(GlobalCommand command, DomainSession& domain,
                     editor_framework::Services& services,
                     const std::function<Result<void>(PlayMode)>& requestPlayMode) -> Result<void> {
    switch (command) {
    case GlobalCommand::NewDocument:
        DUCT_LOG_WARN(kLogCategory,
                      "New document is unavailable until the product document service owns it");
        return Result<void>::Ok();
    case GlobalCommand::OpenDocument:
        return domain.CommandRouter().ExecuteByName("duct.command.file.open_scene", services);
    case GlobalCommand::SaveDocument:
        return domain.CommandRouter().ExecuteByName("duct.command.file.save", services);
    case GlobalCommand::Undo:
        return domain.CommandRouter().ExecuteByName("duct.command.edit.undo", services);
    case GlobalCommand::Redo:
        return domain.CommandRouter().ExecuteByName("duct.command.edit.redo", services);
    case GlobalCommand::Play:
    case GlobalCommand::Simulate:
    case GlobalCommand::Stop: {
        const auto mode = command == GlobalCommand::Play       ? PlayMode::Play
                          : command == GlobalCommand::Simulate ? PlayMode::Simulate
                                                               : PlayMode::Edit;
        if (!requestPlayMode) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Session controls require the Workbench owner",
                                     ErrorSubsystem::Editor);
        }
        auto request = requestPlayMode(mode);
        if (request.IsErr()) {
            domain.ReportPlaySessionError(std::move(request).TakeError(), mode);
        }
        return Result<void>::Ok();
    }
    }
    return Result<void>::Err(ErrorCode::InvalidData, "Global Editor command is invalid",
                             ErrorSubsystem::Editor);
}

} // namespace

struct ProductSurface::Impl {
    ProductUiState state{};
    const FrozenPaneRegistry* paneRegistry = nullptr;
    workspace::Session* workspaceSession = nullptr;
    ScenePaneFrameContext* paneFrameContext = nullptr;
    SceneWorkspacePaneKeys paneKeys{};
    // Cross-frame waits (catalog, path form, folder edit). Draw may poll these
    // before pending exists; Abort does not roll them back.
    std::optional<AssetBrowserCatalog> assetCatalog{};
    std::shared_ptr<const ProjectAssetSnapshot> assetSnapshot{};
    std::string assetUnavailableReason{};
    AssetBrowserSession assetBrowserSession{};
    InspectorIntentDispatcher inspectorDispatcher{};
    OutputLogStore outputLogStore{};
    ProfilerModel profilerModel;
    profiler::State profilerState;
    profiler::Overlay overlay;
    float overlaySeconds = .25F;
    FloatingToolWindows floatingToolWindows{};
    std::optional<PendingProductFrame> pending{};
    std::uint64_t geometryGeneration = 0;
    bool resetConfirmationOpen = false;
    ProductSettings settings{};

    Impl(const FrozenPaneRegistry& paneRegistryValue, workspace::Session& workspaceSessionValue,
         ScenePaneFrameContext& paneFrameContextValue, SceneWorkspacePaneKeys paneKeysValue)
        : paneRegistry(&paneRegistryValue), workspaceSession(&workspaceSessionValue),
          paneFrameContext(&paneFrameContextValue), paneKeys(std::move(paneKeysValue)) {}

    auto SyncAssetCatalog(const ProjectAssets& assets) -> Result<void> {
        assetUnavailableReason = std::string(assets.Diagnostic());
        if (assets.Snapshot() != assetSnapshot && !state.assetBrowserVisualReview.has_value()) {
            assetSnapshot = assets.Snapshot();
            assetCatalog.reset();
            if (assetSnapshot) {
                DUCT_TRY_ASSIGN(auto catalog,
                                AssetBrowserCatalog::FromCatalog(
                                    assetSnapshot->catalog, assetSnapshot->projectId,
                                    assetSnapshot->sessionEpoch, assetSnapshot->bakedLighting));
                assetCatalog.emplace(std::move(catalog));
                ReconcileAssetBrowserState(*assetCatalog, state.assetBrowser);
            }
        }
        if (!assetCatalog && assets.IsOpen() && !state.assetBrowserVisualReview) {
            asset_database::Catalog awaitingQuery;
            awaitingQuery.folders.emplace_back("");
            DUCT_TRY_ASSIGN(auto catalog, AssetBrowserCatalog::FromCatalog(awaitingQuery));
            assetCatalog.emplace(std::move(catalog));
            ReconcileAssetBrowserState(*assetCatalog, state.assetBrowser);
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto CanImportAssets(const ProjectAssets& assets) const -> bool {
        if (!assetCatalog || state.assetBrowserVisualReview || !assets.CanImport() ||
            assetBrowserSession.NameEdit() || assetBrowserSession.HasModal())
            return false;
        const auto& folders = assetCatalog->Folders();
        const auto folder = std::ranges::find(folders, state.assetBrowser.currentFolderId,
                                              &ProjectContentFolder::stableId);
        return folder != folders.end() && folder->contentFolder;
    }

    [[nodiscard]] auto ProjectAssetBrowser(const DomainSession& domain)
        -> Result<AssetBrowserProjection> {
        core::AssetId activeScene;
        const auto* document = domain.Documents().GetActiveDocument();
        if (document && document->Type() == editor_framework::DocumentType::Scene)
            activeScene =
                static_cast<const SceneDocument*>(document)->Source().sourceAssetId.value_or(
                    core::AssetId{});
        return AssetBrowserProjection::Project(*assetCatalog, state.assetBrowser, activeScene,
                                               domain.SceneWorld());
    }

    [[nodiscard]] auto BuildPendingFrame(const ProductSurfaceDrawDesc& desc)
        -> Result<std::pair<PendingProductFrame, SceneControlsProjection>> {
        PendingProductFrame next;
        next.sceneDocumentGeneration = desc.domain->SceneEdit().DocumentGeneration();
        next.sceneSelectionGeneration = desc.domain->SceneEdit().SelectionGeneration();
        next.propertyInputGeneration = desc.domain->SceneEdit().InspectorInputGeneration();
        // Import is global and Profiler still has a scene viewport.
        DUCT_TRY(SyncAssetCatalog(desc.domain->ProjectAssets()));
        std::array<scene_viewport::TextureSlot, kViewportSlotCount> textures{};
        for (std::size_t slot = 0; slot < textures.size(); ++slot) {
            textures[slot] =
                desc.viewportTextures[slot].IsValid()
                    ? scene_viewport::TextureSlot{.state = scene_viewport::TextureState::Valid,
                                                  .texture = desc.viewportTextures[slot]}
                    : scene_viewport::TextureSlot{
                          .state = scene_viewport::TextureState::Unavailable,
                          .unavailableReason = "Scene preview texture is not ready."};
        }
        auto viewportCapabilities = SceneViewportDeviceCapabilities(*desc.engine);
        if (desc.domain->Viewport().PrimaryOnly())
            viewportCapabilities.splitLayoutControl = false;
        std::array<render::IndirectLightingView, kViewportSlotCount> indirectViews{};
        for (std::size_t slot = 0; slot < indirectViews.size(); ++slot) {
            indirectViews[slot] = desc.domain->Viewport().IndirectLightingView(
                slot, static_cast<bool>(desc.engine->playWorld));
        }
        DUCT_TRY_ASSIGN(auto scene,
                        SceneProjection::Project({.frame = desc.frame,
                                                  .uiState = desc.domain->Viewport().DisplayState(),
                                                  .capabilities = viewportCapabilities,
                                                  .indirectLightingViews = indirectViews,
                                                  .textures = textures}));
        next.scene.emplace(std::move(scene));
        if (state.activePage != WorkspacePage::Scene)
            return Result<std::pair<PendingProductFrame, SceneControlsProjection>>::Ok(
                {std::move(next), SceneControlsProjection{}});
        DUCT_PROFILE_SCOPE("Project Scene panes", duct::profiler::Owner::Editor);
        ReconcileHierarchyRename(state.hierarchy, *desc.engine->sceneWorld,
                                 next.sceneDocumentGeneration);
        DUCT_TRY_ASSIGN(
            auto controls,
            ProjectSceneControls(desc.frame, workspaceSession->AcceptedState().toolStation,
                                 state.sceneControls, desc.domain->SceneEdit().ToolSettings(),
                                 desc.domain->Commands(), desc.domain->Bindings(),
                                 {.services = desc.services}));
        const auto* displayedWorld = desc.engine->playWorld
                                         ? &desc.engine->playWorld->sceneWorld.get()
                                         : desc.engine->sceneWorld;
        const bool sceneReadOnly = !desc.domain->CommandRouter().CanExecute().executable;
        if (!state.sceneVisualReview.has_value()) {
            DUCT_TRY_ASSIGN(
                auto hierarchy,
                HierarchyProjection::Project({.sceneWorld = displayedWorld,
                                              .frame = desc.frame,
                                              .uiState = &state.hierarchy,
                                              .capabilities = kHierarchyCapabilities,
                                              .hidden = &desc.domain->SceneEdit().HiddenSceneIds(),
                                              .locked = &desc.domain->SceneEdit().LockedSceneIds(),
                                              .readOnly = sceneReadOnly}));
            next.hierarchy.emplace(std::move(hierarchy));
        }
        std::optional<UiKey> editingProperty;
        if (const auto* key = desc.domain->SceneEdit().ActiveInspectorKey()) {
            editingProperty = *key;
        }
        const auto inspectorAssets = desc.domain->ProjectAssets().Snapshot();
        DUCT_TRY_ASSIGN(auto inspector,
                        InspectorProjection::Project(
                            {.sceneWorld = displayedWorld,
                             .reflection = desc.domain->Reflection(),
                             .frame = desc.frame,
                             .uiState = &state.inspector,
                             .editingProperty = editingProperty,
                             .readOnly = sceneReadOnly,
                             .reflectionStatus =
                                 [domain = desc.domain](auto id) {
                                     return domain->Lighting() ? domain->Lighting()->ProbeState(id)
                                                               : LightingProbeState{};
                                 },
                             .lightingActivity = desc.domain->Lighting()
                                                     ? desc.domain->Lighting()->ActivityText()
                                                     : std::string{},
                             .irradianceStatus =
                                 [domain = desc.domain](auto id) {
                                     return domain->Lighting() ? domain->Lighting()->VolumeState(id)
                                                               : LightingVolumeState{};
                                 },
                             .projectAssets = inspectorAssets.get(),
                             .assetRegistry = desc.engine->assetRegistry}));
        next.inspector.emplace(std::move(inspector));
        if (assetCatalog && !state.assetBrowserVisualReview) {
            DUCT_TRY_ASSIGN(auto asset, ProjectAssetBrowser(*desc.domain));
            const auto* selected =
                asset_browser::FindAsset(asset.Model(), state.assetBrowser.selectedAssetId);
            if (selected && !selected->diagnostic.empty())
                assetUnavailableReason = selected->diagnostic;
            next.assetBrowser.emplace(std::move(asset));
        }
        const bool outputLogOpen =
            LayoutContainsPane(workspaceSession->AcceptedState().layout, paneKeys.output);
        DUCT_TRY(outputLogStore.Sync(state.outputLog, outputLogOpen));
        next.outputLog = &outputLogStore.Projection();
        return Result<std::pair<PendingProductFrame, SceneControlsProjection>>::Ok(
            {std::move(next), std::move(controls)});
    }
};

ProductSurface::ProductSurface(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}

ProductSurface::~ProductSurface() = default;
ProductSurface::ProductSurface(ProductSurface&&) noexcept = default;
auto ProductSurface::operator=(ProductSurface&&) noexcept -> ProductSurface& = default;

auto ProductSurface::Create(ProductSurfaceCreateDesc desc) -> Result<ProductSurface> {
    if (desc.paneRegistry == nullptr || desc.workspaceSession == nullptr ||
        desc.paneFrameContext == nullptr) {
        return Result<ProductSurface>::Err(
            ErrorCode::InvalidData,
            "Editor product surface requires the frozen Pane Registry and Workspace Session",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY(workspace::ValidateAcceptedState(desc.workspaceSession->AcceptedState(),
                                              *desc.paneRegistry));
    auto impl = std::make_unique<Impl>(*desc.paneRegistry, *desc.workspaceSession,
                                       *desc.paneFrameContext, desc.paneKeys);
    impl->settings = std::move(desc.settings);
    if (desc.consoleVisualReview) {
        DUCT_TRY_ASSIGN(auto review, ConsoleVisualReview::Create());
        impl->state.consoleVisualReview.emplace(std::move(review));
    }
    if (desc.sceneVisualReview) {
        DUCT_TRY_ASSIGN(auto review, SceneVisualReview::Create());
        impl->state.sceneVisualReview.emplace(std::move(review));
    }
    if (desc.assetBrowserVisualReview) {
        DUCT_TRY_ASSIGN(auto review, AssetBrowserVisualReview::Create());
        impl->state.assetBrowserVisualReview.emplace(std::move(review));
    }
    return Result<ProductSurface>::Ok(ProductSurface{std::move(impl)});
}

namespace {

auto DrawSceneContextMenus(const ProductSurfaceDrawDesc& desc, dgui::Canvas& canvas,
                           const ProductMenuModel& menuModel, ProductUiState& state,
                           PendingProductFrame& next, ui_runtime::LayoutScale layoutScale,
                           bool productInteractionEnabled) -> Result<void> {
    std::optional<dgui::Vec2> hierarchyMenuAt;
    bool hierarchyRowMenu = false;
    std::vector<hierarchy::Intent> remainingHierarchyIntents;
    for (const auto& intent : next.paneIntents.hierarchy) {
        const auto* row = std::get_if<hierarchy::OpenRowContextMenuIntent>(&intent);
        const auto* empty = std::get_if<hierarchy::OpenEmptyContextMenuIntent>(&intent);
        if (!row && !empty) {
            remainingHierarchyIntents.push_back(intent);
            continue;
        }
        if (!productInteractionEnabled || !desc.domain->CommandRouter().CanExecute().executable ||
            desc.domain->SceneEdit().HasActiveInteraction() || !next.hierarchy ||
            state.sceneVisualReview)
            continue;
        DUCT_TRY(DispatchHierarchyIntents(state.hierarchy, *next.hierarchy, std::span{&intent, 1},
                                          desc.domain->SceneEdit(), *desc.engine->sceneWorld));
        hierarchyMenuAt = row ? row->position : empty->position;
        hierarchyRowMenu = row != nullptr;
    }
    next.paneIntents.hierarchy = std::move(remainingHierarchyIntents);
    const auto& selection = desc.domain->EditContext().selection;
    struct ContextMenu {
        std::string_view popupId;
        const CommandMenuDescription& description;
        std::optional<dgui::Vec2> origin;
    };
    constexpr std::string_view kViewportPopupId = "editor.product.viewport.context_menu";
    constexpr std::string_view kHierarchyPopupId = "editor.product.hierarchy.context_menu";
    // Row and empty menus use distinct popup IDs, so their identity survives later frames.
    constexpr std::string_view kHierarchyEmptyPopupId =
        "editor.product.hierarchy.empty_context_menu";
    const ContextMenu contextMenus[]{
        {kViewportPopupId, selection.HasSelection() ? kViewportSelectedMenu : kViewportEmptyMenu,
         next.sceneUnits->viewportContextMenuAt},
        {kHierarchyPopupId, kHierarchyRowMenu, hierarchyRowMenu ? hierarchyMenuAt : std::nullopt},
        {kHierarchyEmptyPopupId, kHierarchyEmptyMenu,
         !hierarchyRowMenu ? hierarchyMenuAt : std::nullopt},
    };
    for (const auto& menu : contextMenus) {
        std::string contextTitle;
        if (&menu.description == &kViewportSelectedMenu ||
            &menu.description == &kHierarchyRowMenu) {
            DUCT_TRY_ASSIGN(const bool open,
                            dgui::IsPopupOpen(desc.dguiFrame->Context(), menu.popupId));
            if (open || menu.origin) {
                if (selection.selected.size() > 1)
                    contextTitle = std::to_string(selection.selected.size()) + " objects";
                else if (const auto primary = desc.domain->SceneEdit().PrimarySceneEntity();
                         primary && next.hierarchy) {
                    for (const auto& row : next.hierarchy->Model().rows) {
                        DUCT_TRY_ASSIGN(auto address, next.hierarchy->Resolve(row.key));
                        if (address.kind == HierarchyAddressKind::Entity &&
                            address.entity == *primary) {
                            contextTitle = row.label;
                            break;
                        }
                    }
                }
            }
        }
        DUCT_TRY_ASSIGN(auto drawn,
                        DrawProductCommandMenu(desc.dguiFrame->Context(), canvas, menuModel,
                                               {.menu = &menu.description,
                                                .commands = &desc.domain->Commands(),
                                                .bindings = &desc.domain->Bindings(),
                                                .invokeContext = {.services = desc.services},
                                                .popupId = menu.popupId,
                                                .title = contextTitle,
                                                .popupOrigin = menu.origin.value_or(dgui::Vec2{}),
                                                .uiScale = layoutScale,
                                                .openRequested = menu.origin.has_value(),
                                                .interactionEnabled = productInteractionEnabled}));
        for (auto& intent : drawn.intents)
            next.menuIntents.push_back(std::move(intent));
    }
    return Result<void>::Ok();
}

} // namespace

auto ProductSurface::Draw(const ProductSurfaceDrawDesc& desc) -> Result<void> {
    DUCT_PROFILE_SCOPE("Product surface", duct::profiler::Owner::Editor);
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Editor product surface is not initialized",
                                 ErrorSubsystem::Editor);
    }
    if (impl_->pending.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor product surface already has a pending frame",
                                 ErrorSubsystem::Editor);
    }
    if (desc.engine == nullptr || desc.engine->window == nullptr ||
        desc.engine->sceneWorld == nullptr || desc.domain == nullptr || desc.services == nullptr ||
        desc.chrome == nullptr || desc.dguiFrame == nullptr || desc.style == nullptr ||
        desc.settings == nullptr || desc.frame.frameSerial == 0) {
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
    DUCT_TRY(
        impl_->assetBrowserSession.Poll(impl_->state.assetBrowser, desc.domain->ProjectAssets()));
    const bool productInteractionEnabled = desc.interactionEnabled && !HasModal();
    DUCT_TRY_ASSIGN(auto clientLayout, ResolveProductLayout(width, height, layoutScale));
    DUCT_TRY_ASSIGN(auto palette, BuildProductPalette(*desc.style));
    const auto mode = desc.domain->CurrentPlayMode();
    const auto modeName = mode == PlayMode::Edit   ? "Edit"
                          : mode == PlayMode::Play ? "Play"
                                                   : "Simulate";
    if (desc.engine->applicationControl) {
        impl_->profilerModel.Observe(desc.engine->applicationControl->GetFrameTiming(),
                                     desc.engine->applicationControl->GetGpuFrameTiming(), modeName,
                                     desc.engine->applicationControl->GetCpuScopeTiming());
    }
    if (impl_->state.activePage == WorkspacePage::Profiler)
        impl_->profilerModel.RefreshView(desc.frameDeltaSeconds, impl_->profilerState);
    impl_->overlaySeconds += desc.frameDeltaSeconds;
    if (impl_->state.statsOverlay && impl_->overlaySeconds >= .25F) {
        impl_->overlay = impl_->profilerModel.RecentStats();
        impl_->overlaySeconds = 0;
    }
    DUCT_TRY_ASSIGN(auto frameData, impl_->BuildPendingFrame(desc));
    auto next = std::move(frameData.first);
    auto controls = std::move(frameData.second);
    DUCT_TRY_ASSIGN(auto input, dgui::QueryInputState(desc.dguiFrame->Context()));
    // Native cancellation produces no button-up to commit. End the product gesture before
    // taking feedback for either the main window or any floating window.
    if (!input.applicationFocused || !input.pointerPositionValid ||
        (!input.primaryPointerDown && !input.primaryPointerReleased)) {
        impl_->workspaceSession->CancelWorkspaceGesture();
    }

    DUCT_TRY_ASSIGN(auto root,
                    dgui::WindowScope::Begin(
                        *desc.dguiFrame, {.stableId = "duct.editor.product.surface",
                                          .title = "Duct Editor",
                                          .placement = dgui::WindowPlacement::MainViewportOverlay,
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
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Primary Editor product surface is not visible",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(*desc.dguiFrame));
    const auto rootOrigin = canvas.WindowPosition();
    DUCT_TRY_ASSIGN(auto layout, PlaceProductLayout(std::move(clientLayout),
                                                    {.x = rootOrigin.x, .y = rootOrigin.y}));
    next.productLayout = layout;
    const auto chromeGeometry =
        BuildChromeGeometry(width, layout.titleBar.height, uiScale, rootOrigin);
    if (width > 0.0F && height > 0.0F) {
        DUCT_TRY(canvas.AddRectFilled(rootOrigin, {rootOrigin.x + width, rootOrigin.y + height},
                                      palette.chrome));
    }
    DUCT_TRY_ASSIGN(const bool maximized, desc.engine->window->IsMaximized());
    std::string documentLabel{desc.frame.activeDocumentName};
    if (desc.frame.activeDocumentDirty) {
        documentLabel += "  *";
    }
    const auto name = impl_->settings.ProjectName();
    const std::string_view projectLabel = !name.empty() ? name
                                          : desc.engine->project
                                              ? std::string_view{desc.engine->project->name}
                                              : "No Project";
    DUCT_TRY_ASSIGN(auto chromeInteractions,
                    ResolveChromeInteractions(desc.dguiFrame->Context(), canvas, chromeGeometry,
                                              desc.style->typography, layoutScale,
                                              productInteractionEnabled));
    auto clientChromeGeometry = BuildChromeGeometry(width, layout.titleBar.height, uiScale, {});
    clientChromeGeometry.menus.max.x = chromeInteractions.menus.back().rect.max.x - rootOrigin.x;
    DUCT_TRY(SubmitChromeHitTest(*desc.engine->window, *desc.chrome, width, clientChromeGeometry,
                                 uiScale));
    DUCT_TRY_ASSIGN(next.windowAction,
                    DrawProductChrome(desc.dguiFrame->Context(), canvas, chromeGeometry,
                                      chromeInteractions, palette, desc.style->typography,
                                      documentLabel, projectLabel, maximized, layoutScale,
                                      productInteractionEnabled));
    ProductMenuModel menuModel;
    if (impl_->state.activePage == WorkspacePage::Scene) {
        DUCT_TRY_ASSIGN(menuModel,
                        BuildProductMenuModel(*impl_->paneRegistry,
                                              impl_->workspaceSession->AcceptedState(),
                                              desc.domain->SceneEdit().SelectedSceneIds()));
    }
    if (!HasModal() && productInteractionEnabled &&
        impl_->CanImportAssets(desc.domain->ProjectAssets()))
        menuModel.importAsset = {.executable = true};
    menuModel.statsOverlay = impl_->state.statsOverlay;
    menuModel.autoPreview = desc.domain->Lighting() && desc.domain->Lighting()->AutoPreview();
    menuModel.reflectionProbes = desc.domain->Viewport().ReflectionProbesVisible(
        desc.domain->Viewport().DisplayActiveSlot());
    menuModel.irradianceVolumes = desc.domain->Viewport().IrradianceVolumesVisible(
        desc.domain->Viewport().DisplayActiveSlot());
    menuModel.viewportGrid =
        desc.domain->Viewport().GridVisible(desc.domain->Viewport().DisplayActiveSlot());
    menuModel.viewportBounds =
        desc.domain->Viewport().BoundsVisible(desc.domain->Viewport().DisplayActiveSlot());
    menuModel.volumeBounds =
        desc.domain->Viewport().VolumeBoundsVisible(desc.domain->Viewport().DisplayActiveSlot());
    menuModel.viewportIcons =
        desc.domain->Viewport().IconsVisible(desc.domain->Viewport().DisplayActiveSlot());
    for (const auto& chip : chromeInteractions.menus) {
        DUCT_TRY_ASSIGN(auto mainMenu,
                        DrawProductCommandMenu(desc.dguiFrame->Context(), canvas, menuModel,
                                               {.menu = chip.menu,
                                                .commands = &desc.domain->Commands(),
                                                .bindings = &desc.domain->Bindings(),
                                                .invokeContext = {.services = desc.services},
                                                .popupId = chip.popupId,
                                                .triggerRect = chip.rect,
                                                .popupOrigin = {chip.rect.min.x, chip.rect.max.y},
                                                .uiScale = layoutScale,
                                                .openRequested = chip.openRequested,
                                                .interactionEnabled = productInteractionEnabled}));
        for (auto& intent : mainMenu.intents) {
            next.menuIntents.push_back(std::move(intent));
        }
    }
    next.mainMenuPage = impl_->state.activePage;

    const auto globalToolbarRect = ToDguiRect(layout.globalToolbar);
    if (dgui::IsFiniteNonEmptyRect(globalToolbarRect)) {
        const auto playMode = desc.domain->CurrentPlayMode();
        constexpr std::array<std::string_view, 5> actions{
            "duct.action.save", "duct.action.undo", "duct.action.redo", kStartPlaySessionAction,
            kStartSimulateSessionAction};
        std::array<std::string, actions.size()> shortcuts;
        for (std::size_t i = 0; i < actions.size(); ++i) {
            DUCT_TRY_ASSIGN(const auto chord, desc.domain->Bindings().FindChord(actions[i]));
            if (chord) {
                DUCT_TRY_ASSIGN(shortcuts[i], editor_framework::FormatChord(*chord));
            }
        }
        DUCT_TRY_ASSIGN(
            auto global,
            DrawGlobalToolbar(
                *desc.dguiFrame, canvas,
                {.rect = globalToolbarRect,
                 .shellAnchors = {.primaryDividerX = chromeGeometry.primaryDividerX,
                                  .primaryContentX = chromeGeometry.primaryContentX},
                 .model =
                     {.activePage = impl_->state.activePage,
                      .settingsOpen = impl_->settings.IsOpen(),
                      .runningMode = playMode == PlayMode::Edit
                                         ? std::nullopt
                                         : std::optional{playMode == PlayMode::Play
                                                             ? global_toolbar::PlayMode::Play
                                                             : global_toolbar::PlayMode::Simulate},
                      .startSessionAvailable = desc.domain->CanRequestPlayMode(PlayMode::Play),
                      .stopSessionAvailable = desc.domain->CanRequestPlayMode(PlayMode::Edit),
                      .sceneEditAvailable = desc.domain->CommandRouter().CanExecute().executable,
                      .saveDocumentAvailable = desc.domain->DocumentController().CanSaveSceneNow(),
                      .undoAvailable = desc.domain->EditContext().commandStack.CanUndo(),
                      .redoAvailable = desc.domain->EditContext().commandStack.CanRedo()},
                 .fonts = {.label = desc.style->typography.panelTitle,
                           .body = desc.style->typography.body},
                 .shortcuts = {.save = shortcuts[0],
                               .undo = shortcuts[1],
                               .redo = shortcuts[2],
                               .play = shortcuts[3],
                               .simulate = shortcuts[4]},
                 .style = {.background = palette.panel,
                           .raised = palette.raised,
                           .raisedHover = palette.raisedHover,
                           .inset = palette.inset,
                           .border = palette.border,
                           .text = palette.text,
                           .secondary = palette.textSecondary,
                           .accent = palette.accent,
                           .surfaceSelected = palette.surfaceSelected},
                 .uiScale = layoutScale,
                 .interactionEnabled = productInteractionEnabled}));
        next.globalIntents = std::move(global.intents);
    }
    const auto workspaceBackgroundRect = ToDguiRect(layout.workspaceBackground);
    if (dgui::IsFiniteNonEmptyRect(workspaceBackgroundRect)) {
        DUCT_TRY(canvas.AddRectFilled(workspaceBackgroundRect.min, workspaceBackgroundRect.max,
                                      palette.canvas));
    }

    if (impl_->state.activePage != WorkspacePage::Scene && desc.assetThumbnails)
        DUCT_TRY(desc.assetThumbnails->ObserveVisible({}));
    if (impl_->state.activePage != WorkspacePage::Scene &&
        !impl_->state.quickPropertyColor.popupId.empty()) {
        DUCT_TRY(
            dgui::ClosePopup(desc.dguiFrame->Context(), impl_->state.quickPropertyColor.popupId));
        impl_->state.quickPropertyColor.popupId.clear();
    }
    if (impl_->state.activePage == WorkspacePage::Scene) {
        const auto productUnitsStyle = BuildSceneProductUnitsStyle(palette);
        const auto contextToolbarRect = ToDguiRect(layout.contextToolbar);
        if (dgui::IsFiniteNonEmptyRect(contextToolbarRect)) {
            DUCT_TRY_ASSIGN(auto tooltipCanvas,
                            dgui::Canvas::Create(*desc.dguiFrame, dgui::CanvasLayer::Foreground));
            DUCT_TRY_ASSIGN(
                auto context,
                DrawSceneContextToolbar(canvas, desc.dguiFrame->Context(),
                                        {.rect = contextToolbarRect,
                                         .model = controls.contextToolbar,
                                         .fonts = {.body = desc.style->typography.body,
                                                   .annotation = desc.style->typography.annotation},
                                         .style = BuildContextToolbarStyle(palette),
                                         .tooltipCanvas = &tooltipCanvas,
                                         .uiScale = layoutScale,
                                         .interactionEnabled = productInteractionEnabled}));
            next.contextIntents = std::move(context.intents);
            const auto quick = impl_->state.sceneVisualReview.has_value()
                                   ? std::span<const inspector::QuickProperty>{}
                                   : next.inspector->QuickProperties();
            DUCT_TRY_ASSIGN(
                next.quickProperties,
                inspector::DrawQuickProperties(canvas, desc.dguiFrame->Context(),
                                               {.rect = context.quickPropertiesRect,
                                                .entityName = next.inspector->Model().identity.name,
                                                .entityIcon = next.inspector->QuickPropertiesIcon(),
                                                .properties = quick,
                                                .font = desc.style->typography.body,
                                                .style = productUnitsStyle.inspector,
                                                .tooltipCanvas = &tooltipCanvas,
                                                .colorPicker = &impl_->state.quickPropertyColor,
                                                .inputGeneration = next.propertyInputGeneration,
                                                .interactionEnabled = productInteractionEnabled}));
            if (next.quickProperties.owner.paneDrawn)
                DUCT_TRY(
                    editor_widgets::DrawCompactDivider(canvas, context.quickPropertiesDivider));
        }
        const auto& accepted = impl_->workspaceSession->AcceptedState();
        if (!accepted.layout.floatingRoots.empty() && desc.managedWindows == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Floating Tool Windows require a managed window platform",
                                     ErrorSubsystem::Editor);
        }
        DUCT_TRY(impl_->floatingToolWindows.Reconcile(accepted.layout.floatingRoots, *desc.chrome));
        workspace::AcceptedState presentation = accepted;
        impl_->floatingToolWindows.ApplyRuntimeGeometry(presentation);
        DUCT_TRY_ASSIGN(auto tabStyle,
                        editor_widgets::ResolvePaneTabStyle(desc.dguiFrame->Context()));
        const float paneTabHeight = tabStyle.tabHeight;
        DUCT_TRY_ASSIGN(auto geometry,
                        SolvePresentationGeometry(presentation, *impl_->paneRegistry, layout,
                                                  layoutScale, paneTabHeight));
        impl_->floatingToolWindows.ObserveHostBounds(geometry);
        next.workspaceGeometry.geometry.emplace(std::move(geometry));
        auto& workspaceGeometry = *next.workspaceGeometry.geometry;
        if (impl_->geometryGeneration == std::numeric_limits<std::uint64_t>::max()) {
            impl_->geometryGeneration = 1;
        } else {
            ++impl_->geometryGeneration;
        }
        next.workspaceGeometry.generation = impl_->geometryGeneration;
        workspace::HostId pointerHost =
            impl_->floatingToolWindows.ResolvePointerHost(input.pointerViewport);
        WorkspaceIntentAccumulator workspaceIntents;

        std::vector<asset_browser::AssetModel> thumbnailModels;
        if (desc.assetThumbnails) {
            DUCT_TRY(desc.assetThumbnails->Prepare(desc.domain->ProjectAssets().Snapshot()));
        }
        const auto ready = SurfaceAvailability{.state = SurfaceAvailabilityState::Ready};
        const auto unavailable = [](std::string_view reason) {
            return SurfaceAvailability{
                .state = SurfaceAvailabilityState::Unavailable,
                .reason = reason,
            };
        };
        const std::uint64_t paneFrameSerial = desc.dguiFrame->HostToken().Serial();
        ScenePaneFrame paneFrame{.frameSerial = paneFrameSerial, .intents = next.paneIntents};
        if (impl_->state.sceneVisualReview.has_value()) {
            paneFrame.hierarchy = SceneHierarchyPaneFrame{
                .availability = ready,
                .surface = {.model = impl_->state.sceneVisualReview->Model(),
                            .fonts = {.body = desc.style->typography.body,
                                      .annotation = desc.style->typography.annotation},
                            .style = productUnitsStyle.hierarchy,
                            .input = input}};
        } else if (next.hierarchy.has_value()) {
            paneFrame.hierarchy = SceneHierarchyPaneFrame{
                .availability = ready,
                .surface = {.model = next.hierarchy->Model(),
                            .fonts = {.body = desc.style->typography.body,
                                      .annotation = desc.style->typography.annotation},
                            .style = productUnitsStyle.hierarchy,
                            .input = input}};
        }
        paneFrame.inspector = InspectorPaneFrame{
            .availability = ready,
            .surface = {.model = impl_->state.sceneVisualReview.has_value()
                                     ? impl_->state.sceneVisualReview->InspectorModel()
                                     : next.inspector->Model(),
                        .fonts = {.body = desc.style->typography.body,
                                  .panelTitle = desc.style->typography.panelTitle},
                        .style = productUnitsStyle.inspector,
                        .input = input,
                        .colorPicker = &impl_->state.inspector.colorPicker,
                        .rotationEdit = &impl_->state.inspector.rotationEdit,
                        .inputGeneration = desc.domain->SceneEdit().InspectorInputGeneration()}};
        if (impl_->state.assetBrowserVisualReview.has_value()) {
            paneFrame.assetBrowser = AssetBrowserPaneFrame{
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
            auto browserModel = next.assetBrowser->Model();
            if (desc.assetThumbnails) {
                thumbnailModels.assign(browserModel.assets.begin(), browserModel.assets.end());
                for (auto& asset : thumbnailModels) {
                    if (asset.preview == asset_browser::PreviewKind::Texture ||
                        asset.preview == asset_browser::PreviewKind::Mesh ||
                        asset.preview == asset_browser::PreviewKind::Material) {
                        asset.thumbnail = desc.assetThumbnails->Lookup(asset.stableId);
                    }
                }
                browserModel.assets = thumbnailModels;
            }
            if (impl_->assetBrowserSession.NameEdit() &&
                !impl_->assetBrowserSession.NameEdit()->awaitingCatalog) {
                browserModel.editingItemId = impl_->assetBrowserSession.NameEdit()->itemId;
                browserModel.editingItemName = impl_->assetBrowserSession.NameEdit()->draft;
                browserModel.editingItemFocus =
                    impl_->assetBrowserSession.NameEdit()->focusRequested;
                browserModel.editingItemPresentation =
                    impl_->assetBrowserSession.NameEdit()->presentation;
            }
            paneFrame.assetBrowser = AssetBrowserPaneFrame{
                .availability = ready,
                .surface = {.model = browserModel,
                            .uiState = impl_->state.assetBrowser.surface,
                            .fonts = {.body = desc.style->typography.body,
                                      .annotation = desc.style->typography.annotation},
                            .style = productUnitsStyle.assetBrowser,
                            .availability = ready,
                            .capabilities = OverlayAssetBrowserSessionCapabilities(
                                next.assetBrowser->Capabilities(),
                                !desc.domain->ProjectAssets().IsScanning(),
                                desc.domain->ProjectAssets().CanImport(),
                                impl_->assetBrowserSession.NameEdit().has_value()),
                            .input = input}};
        } else {
            const std::string_view reason = impl_->assetUnavailableReason.empty()
                                                ? std::string_view{"Asset Browser is unavailable."}
                                                : std::string_view{impl_->assetUnavailableReason};
            paneFrame.assetBrowser =
                AssetBrowserPaneFrame{.availability = unavailable(reason),
                                      .surface = {.availability = unavailable(reason)}};
        }
        std::vector<ConsoleTranscriptEntryModel> consoleTranscript;
        if (impl_->state.consoleVisualReview.has_value()) {
            consoleTranscript = impl_->state.consoleVisualReview->BuildTranscriptModel();
            paneFrame.console = ConsolePaneFrame{
                .availability = ready,
                .surface = {.model = impl_->state.consoleVisualReview->Model(consoleTranscript),
                            .fonts = {.body = desc.style->typography.body,
                                      .annotation = desc.style->typography.annotation},
                            .style = productUnitsStyle.workTray,
                            .availability = ready,
                            .input = input}};
        } else {
            const auto availability = unavailable("Console requires a product command service.");
            paneFrame.console = ConsolePaneFrame{.availability = availability,
                                                 .surface = {.availability = availability}};
        }
        if (next.outputLog == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidState, "Output Log projection is missing",
                                     ErrorSubsystem::Editor);
        }
        paneFrame.outputLog = OutputLogPaneFrame{
            .availability = ready,
            .surface = {.model = next.outputLog->Model(),
                        .fonts = {.body = desc.style->typography.body,
                                  .annotation = desc.style->typography.annotation},
                        .style = productUnitsStyle.workTray,
                        .availability = ready,
                        .input = input}};

        DUCT_TRY(impl_->paneFrameContext->BeginFrame(paneFrame));
        std::optional<SceneProductUnitsResult> composedUnits;
        auto composeScene = [&]() -> Result<void> {
            const auto primaryRoots = SceneWorkspaceProductRoots(presentation.anchors);
            DUCT_TRY_ASSIGN(auto primaryWorkspace,
                            workspace::ComposeFrame(
                                {.paneRegistry = *impl_->paneRegistry,
                                 .acceptedState = presentation,
                                 .geometry = workspaceGeometry,
                                 .roots = primaryRoots,
                                 .frame = *desc.dguiFrame,
                                 .input = input,
                                 .feedback = impl_->workspaceSession->Feedback(),
                                 .host = workspace::HostId::Primary(),
                                 .pointerHost = pointerHost,
                                 .revision = impl_->workspaceSession->Revision(),
                                 .geometryGeneration = next.workspaceGeometry.generation,
                                 .frameDeltaSeconds = desc.frameDeltaSeconds,
                                 .sizeTier = workspaceGeometry.sizeTier,
                                 .uiScale = layoutScale,
                                 .interactionEnabled = productInteractionEnabled,
                                 .productShell = true,
                                 .focusedPane = desc.inputSession ? desc.inputSession->FocusedPane(
                                                                        desc.engine->window->Id())
                                                                  : std::nullopt}));
            workspaceIntents.Absorb(std::move(primaryWorkspace));

            if (!accepted.layout.floatingRoots.empty()) {
                FloatingToolWindowFrame floatingFrame{
                    .frame = *desc.dguiFrame,
                    .chrome = *desc.chrome,
                    .managedWindows = *desc.managedWindows,
                    .paneRegistry = *impl_->paneRegistry,
                    .workspaceSession = *impl_->workspaceSession,
                    .productLayout = layout,
                    .input = input,
                    .uiScale = layoutScale,
                    .paneTabHeight = paneTabHeight,
                    .frameDeltaSeconds = desc.frameDeltaSeconds,
                    .interactionEnabled = productInteractionEnabled,
                    .geometryGeneration = next.workspaceGeometry.generation,
                    .presentation = presentation,
                    .geometry = workspaceGeometry,
                    .placements = next.floatingWindowPlacements,
                    .maximizeRequests = next.floatingWindowMaximizeRequests,
                    .workspaceIntents = workspaceIntents,
                    .pointerHost = pointerHost,
                    .inputSession = desc.inputSession,
                };
                for (const auto& acceptedRoot : accepted.layout.floatingRoots) {
                    DUCT_TRY(impl_->floatingToolWindows.Compose(acceptedRoot, floatingFrame));
                }
            }

            DUCT_TRY_ASSIGN(
                auto units,
                ComposeSceneProductUnits(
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
                     .frameDeltaSeconds = desc.frameDeltaSeconds,
                     .uiScale = layoutScale,
                     .statsOverlay = impl_->state.statsOverlay ? &impl_->overlay : nullptr,
                     .interactionEnabled = productInteractionEnabled,
                     .viewportFocused =
                         desc.inputSession &&
                         desc.inputSession->Owns(ViewportFocus{}, desc.engine->window->Id()),
                     .viewportContextMenuAt =
                         desc.viewportContextMenu && productInteractionEnabled &&
                                 !desc.domain->SceneEdit().HasActiveInteraction() &&
                                 desc.viewportContextMenu->window == desc.engine->window->Id() &&
                                 std::ranges::none_of(chromeInteractions.menus,
                                                      [](const auto& chip) { return chip.open; })
                             ? std::optional<dgui::Vec2>{{rootOrigin.x +
                                                              desc.viewportContextMenu->position.x,
                                                          rootOrigin.y +
                                                              desc.viewportContextMenu->position.y}}
                             : std::nullopt}));
            composedUnits.emplace(std::move(units));
            return Result<void>::Ok();
        }();
        if (composeScene.IsErr()) {
            DUCT_TRY(impl_->paneFrameContext->AbortFrame(paneFrameSerial));
            return Result<void>::Err(std::move(composeScene).TakeError());
        }
        DUCT_TRY(impl_->paneFrameContext->FinishFrame(paneFrameSerial));
        if (desc.assetThumbnails) {
            DUCT_TRY(desc.assetThumbnails->ObserveVisible(next.paneIntents.visibleAssetIds));
        }
        auto unitsResult = std::move(*composedUnits);
        std::vector<ToolboxIntent> remainingToolboxIntents;
        remainingToolboxIntents.reserve(unitsResult.toolboxIntents.size());
        for (auto& intent : unitsResult.toolboxIntents) {
            if (const auto expanded = RequestedContextDeckExpansion(intent); expanded.has_value()) {
                workspaceIntents.intents.push_back(workspace::SetContextDeckExpandedIntent{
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
        next.workspaceIntents = workspaceIntents.Finish();
        next.sceneUnits.emplace(std::move(unitsResult));
        const ProductMenuModel contextMenuModel{
            .renameEntity = menuModel.renameEntity,
            .paste = desc.domain->SceneEdit().PasteAvailability(),
            .pastePosition = next.sceneUnits->viewportContextMenuAt
                                 ? next.sceneUnits->viewportContextSelection.pastePosition
                                 : impl_->state.viewportPastePosition,
            .placeLocalLight = desc.domain->LocalLightPlacementAvailability(
                next.sceneUnits->viewportContextMenuAt
                    ? next.sceneUnits->viewportContextSelection.lightPlacement
                    : impl_->state.viewportLightPlacement),
        };
        DUCT_TRY(DrawSceneContextMenus(desc, canvas, contextMenuModel, impl_->state, next,
                                       layoutScale, productInteractionEnabled));
    } else if (impl_->state.activePage == WorkspacePage::Profiler) {
        const auto backend =
            desc.engine->rhiDevice && desc.engine->rhiDevice->GetBackend() == rhi::Backend::D3D12
                ? "D3D12"
                : "Vulkan";
        const auto& model = impl_->profilerModel.Project(impl_->profilerState, backend);
        DUCT_TRY_ASSIGN(auto foreground,
                        dgui::Canvas::Create(*desc.dguiFrame, dgui::CanvasLayer::Foreground));
        DUCT_TRY_ASSIGN(
            auto profiler,
            profiler::Draw(canvas, desc.dguiFrame->Context(),
                           {.rect = ToDguiRect(layout.workspaceBackground),
                            .model = &model,
                            .state = impl_->profilerState,
                            .input = input,
                            .deltaSeconds = desc.frameDeltaSeconds,
                            .scale = layoutScale,
                            .interactionEnabled = productInteractionEnabled,
                            .keyboardFocused =
                                desc.inputSession &&
                                desc.inputSession->Owns(ProfilerFocus{}, desc.engine->window->Id()),
                            .tooltipCanvas = &foreground}));
        SceneProductUnitsResult viewport;
        const auto styles = BuildSceneProductUnitsStyle(palette);
        DUCT_TRY(ComposeSceneViewport(
            {.engine = desc.engine,
             .domain = desc.domain,
             .frame = desc.dguiFrame,
             .typography = &desc.style->typography,
             .scene = &*next.scene,
             .style = styles,
             .input = input,
             .frameDeltaSeconds = desc.frameDeltaSeconds,
             .uiScale = layoutScale,
             .interactionEnabled = productInteractionEnabled,
             .viewportFocused =
                 desc.inputSession &&
                 desc.inputSession->Owns(ViewportFocus{}, desc.engine->window->Id())},
            profiler.geometry.viewport, viewport));
        next.sceneUnits.emplace(std::move(viewport));
        next.profiler.emplace(std::move(profiler));
    } else {
        DUCT_TRY_ASSIGN(auto reason, UnavailablePageReason(impl_->state.activePage));
        DUCT_TRY(DrawUnavailable(canvas, ToDguiRect(layout.workspace), reason,
                                 desc.style->typography, palette, layoutScale));
    }
    if (auto* lighting = desc.domain->Lighting()) {
        auto feedback = lighting->TakeFeedback();
        if (!feedback.empty())
            impl_->assetBrowserSession.Feedback() = std::move(feedback);
    }
    DUCT_TRY(DrawStatusBar(canvas, ToDguiRect(layout.statusBar), desc.frame,
                           impl_->state.activePage, desc.style->typography, palette, layoutScale,
                           impl_->assetBrowserSession.Feedback(), impl_->assetUnavailableReason,
                           desc.domain->Lighting()));
    if (width >= 1.0F && height >= 1.0F) {
        DUCT_TRY(canvas.AddRect({rootOrigin.x + 0.5F, rootOrigin.y + 0.5F},
                                {rootOrigin.x + width - 0.5F, rootOrigin.y + height - 0.5F},
                                dgui::WithAlpha(palette.border, 180),
                                maximized ? 0.0F : 8.0F * uiScale, 0.5F * uiScale));
    }
    if (impl_->assetBrowserSession.PathForm()) {
        DUCT_TRY_ASSIGN(auto form,
                        DrawAssetPathForm(*desc.dguiFrame, *impl_->assetBrowserSession.PathForm(),
                                          desc.style->typography, palette, layoutScale));
        next.assetPathSubmitted = form.submitted;
        next.assetPathCancelled = form.cancelled;
    }
    if (impl_->resetConfirmationOpen) {
        DUCT_TRY_ASSIGN(auto confirmation,
                        DrawResetConfirmation(*desc.dguiFrame, desc.style->typography, palette,
                                              layoutScale, desc.interactionEnabled));
        next.resetConfirmed = confirmation.confirmed;
        next.resetCancelled = confirmation.cancelled;
    }
    if (impl_->settings.IsOpen() && desc.interactionEnabled && !desc.domain->PlaySessionError()) {
        const auto& camera = desc.domain->CameraTuning();
        auto* document = desc.domain->Documents().GetActiveDocument();
        auto* sceneDocument = document &&
                                      document->Type() == editor_framework::DocumentType::Scene &&
                                      desc.domain->CurrentPlayMode() == PlayMode::Edit
                                  ? static_cast<SceneDocument*>(document)
                                  : nullptr;
        const auto fields = impl_->settings.ProjectFields(*desc.settings, camera, sceneDocument);
        DUCT_TRY_ASSIGN(auto settingsResult,
                        settings::Draw(*desc.dguiFrame,
                                       {{rootOrigin.x, rootOrigin.y},
                                        {rootOrigin.x + width, rootOrigin.y + height}},
                                       impl_->settings.Model(fields, *desc.settings, camera),
                                       impl_->settings.View(), desc.style->modalDim));
        next.settings = std::move(settingsResult);
    }
    if (desc.domain->PlaySessionError()) {
        DUCT_TRY_ASSIGN(next.dismissPlayError,
                        DrawPlaySessionFailure(*desc.dguiFrame, *desc.domain, layoutScale));
    }
    DUCT_TRY(root.End());
    impl_->pending.emplace(std::move(next));
    for (const auto& intent : impl_->pending->menuIntents) {
        if (std::holds_alternative<ImportAssetIntent>(intent)) {
            DUCT_TRY(QueuePaneAction(impl_->paneKeys.assetBrowser,
                                     editor_framework::kImportAssetAction, *desc.domain));
        } else if (std::holds_alternative<RenameEntityIntent>(intent)) {
            DUCT_TRY(QueuePaneAction(impl_->paneKeys.hierarchy, editor_framework::kRenameAction,
                                     *desc.domain));
        }
    }
    return Result<void>::Ok();
}

auto ProductSurface::Commit(const ProductSurfaceCommitDesc& desc) -> Result<void> {
    if (!impl_ || !impl_->pending.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor product surface has no frame to commit",
                                 ErrorSubsystem::Editor);
    }
    auto pending = std::move(*impl_->pending);
    impl_->pending.reset();
    if (desc.engine == nullptr || desc.engine->window == nullptr ||
        desc.engine->sceneWorld == nullptr || desc.domain == nullptr || desc.chrome == nullptr ||
        desc.services == nullptr || desc.settings == nullptr ||
        desc.domain->Reflection() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor product commit requires live product services",
                                 ErrorSubsystem::Editor);
    }
    AssetBrowserServices assetServices{
        .assets = &desc.domain->ProjectAssets(),
        .catalog = impl_->assetCatalog ? &*impl_->assetCatalog : nullptr,
        .dialogOwner = desc.engine->window,
        .scene = desc.engine->sceneWorld,
        .types = &desc.domain->Reflection()->Types(),
    };
    if (const auto* document = desc.domain->Documents().GetActiveDocument();
        document != nullptr && document->SourcePath())
        assetServices.activeSceneSource = *document->SourcePath();
    impl_->assetBrowserSession.CommitPathForm(pending.assetPathSubmitted,
                                              pending.assetPathCancelled, assetServices);

    const bool workspaceGeometryRequired =
        !pending.workspaceIntents.empty() || pending.resetConfirmed ||
        std::ranges::any_of(pending.menuIntents, [](const auto& intent) {
            return std::holds_alternative<ShowWorkspacePaneIntent>(intent) ||
                   std::holds_alternative<HideWorkspacePaneIntent>(intent);
        });
    if (workspaceGeometryRequired && !pending.workspaceGeometry.geometry.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Workspace intents require solved frame geometry",
                                 ErrorSubsystem::Editor);
    }
    ProductUiState next = impl_->state;
    if (pending.profiler) {
        impl_->profilerState = std::move(pending.profiler->state);
        if (pending.profiler->togglePause)
            impl_->profilerModel.TogglePause();
    }
    if (pending.sceneUnits && pending.sceneUnits->viewportContextMenuAt) {
        next.viewportPastePosition = pending.sceneUnits->viewportContextSelection.pastePosition;
        next.viewportLightPlacement = pending.sceneUnits->viewportContextSelection.lightPlacement;
    }
    if (next.hierarchy.nameEdit) {
        next.hierarchy.nameEdit->focusRequested = false;
    }
    for (const auto& intent : pending.globalIntents) {
        if (const auto* page = std::get_if<SelectWorkspacePageIntent>(&intent)) {
            next.activePage = page->page;
        } else if (const auto* command = std::get_if<GlobalCommandIntent>(&intent)) {
            DUCT_TRY(ExecuteGlobalCommand(command->command, *desc.domain, *desc.services,
                                          desc.requestPlayMode));
        } else if (std::holds_alternative<OpenSettingsIntent>(intent)) {
            impl_->settings.Open();
        }
    }
    if (pending.openPreferences)
        impl_->settings.Open(settings::Page::General);
    if (pending.settings) {
        auto* document = desc.domain->Documents().GetActiveDocument();
        auto* sceneDocument =
            document && document->Type() == editor_framework::DocumentType::Scene &&
                    desc.domain->CurrentPlayMode() == PlayMode::Edit &&
                    pending.sceneDocumentGeneration == desc.domain->SceneEdit().DocumentGeneration()
                ? static_cast<SceneDocument*>(document)
                : nullptr;
        auto applied = impl_->settings.Commit(std::move(*pending.settings), *desc.settings,
                                              desc.domain->CameraTuning(), sceneDocument);
        if (applied.IsErr())
            DUCT_LOG_ERROR_OBJECT(kLogCategory, applied.GetError());
    }
    const bool sceneEditing = desc.domain->CommandRouter().CanExecute().executable;
    if (pending.dismissPlayError) {
        desc.domain->DismissPlaySessionError();
    }
    if (sceneEditing) {
        DUCT_TRY(DispatchContextToolbarIntents(pending.contextIntents, desc.domain->SceneEdit()));
    } else {
        next.hierarchy.nameEdit.reset();
    }

    if (pending.sceneUnits.has_value()) {
        auto& units = *pending.sceneUnits;
        if (sceneEditing) {
            DUCT_TRY(DispatchToolboxIntents(next.sceneControls, units.toolboxIntents,
                                            desc.domain->SceneEdit(), units.contextDeckTool));
        }
        next.sceneControls.toolRailScrollOffset = units.nextToolRailScrollOffset;
        auto viewportIntents = units.viewportIntents;
        std::erase_if(viewportIntents, [&](const auto& intent) {
            const auto* drop = std::get_if<scene_viewport::DropAssetIntoSceneIntent>(&intent);
            if (!drop)
                return false;
            if (!sceneEditing)
                return true;
            auto placed =
                pending.sceneDocumentGeneration == desc.domain->SceneEdit().DocumentGeneration()
                    ? desc.domain->PlaceAssetAtViewport(*drop)
                    : Result<void>::Err(ErrorCode::InvalidState,
                                        "Scene document changed before asset drop",
                                        ErrorSubsystem::Editor);
            impl_->assetBrowserSession.Feedback() = placed.IsErr()
                                                        ? std::string(placed.GetError().Message())
                                                        : "Asset placed in Scene.";
            return true;
        });
        DUCT_TRY(DispatchSceneViewportIntents(
            desc.domain->Viewport(), viewportIntents,
            {.capabilities = SceneViewportDeviceCapabilities(*desc.engine),
             .playWorld = static_cast<bool>(desc.engine->playWorld)}));
        if (!sceneEditing) {
            std::erase_if(pending.paneIntents.hierarchy, [](const auto& intent) {
                return !std::holds_alternative<hierarchy::SelectTabIntent>(intent) &&
                       !std::holds_alternative<hierarchy::SetFilterIntent>(intent) &&
                       !std::holds_alternative<hierarchy::SetScrollIntent>(intent) &&
                       !std::holds_alternative<hierarchy::SetRowExpandedIntent>(intent);
            });
            std::erase_if(pending.paneIntents.inspector, [](const auto& intent) {
                return std::holds_alternative<inspector::EditPropertyIntent>(intent) ||
                       std::holds_alternative<inspector::InvokeActionIntent>(intent);
            });
        }
        if (!pending.paneIntents.hierarchy.empty()) {
            if (next.sceneVisualReview.has_value()) {
                DUCT_TRY(next.sceneVisualReview->Apply(pending.paneIntents.hierarchy));
            } else {
                if (!pending.hierarchy.has_value()) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Hierarchy intents lost their product projection",
                                             ErrorSubsystem::Editor);
                }
                DUCT_TRY(DispatchHierarchyIntents(
                    next.hierarchy, *pending.hierarchy, pending.paneIntents.hierarchy,
                    desc.domain->SceneEdit(),
                    desc.engine->playWorld ? desc.engine->playWorld->sceneWorld.get()
                                           : *desc.engine->sceneWorld,
                    kHierarchyCapabilities));
            }
        }
        auto& sceneEdit = desc.domain->SceneEdit();
        sceneEdit.SetActiveDocument(desc.domain->Documents().GetActiveDocument());
        const bool quickCurrent =
            sceneEditing && next.activePage == WorkspacePage::Scene &&
            sceneEdit.DocumentGeneration() == pending.sceneDocumentGeneration &&
            sceneEdit.SelectionGeneration() == pending.sceneSelectionGeneration &&
            sceneEdit.InspectorInputGeneration() == pending.propertyInputGeneration;
        if (!pending.paneIntents.inspector.empty() ||
            (sceneEditing && pending.paneIntents.inspectorOwner.paneDrawn) ||
            (quickCurrent && pending.quickProperties.owner.paneDrawn)) {
            DUCT_TRY(RouteInspectorIntents(
                {.visualReview =
                     next.sceneVisualReview.has_value() ? &*next.sceneVisualReview : nullptr,
                 .dispatcher = &impl_->inspectorDispatcher,
                 .state = &next.inspector,
                 .projection = pending.inspector.has_value() ? &*pending.inspector : nullptr,
                 .sceneEdit = sceneEditing ? &sceneEdit : nullptr,
                 .intents = pending.paneIntents.inspector,
                 .owner = sceneEditing ? &pending.paneIntents.inspectorOwner : nullptr,
                 .quickIntents =
                     quickCurrent
                         ? std::span<const inspector::Intent>{pending.quickProperties.intents}
                         : std::span<const inspector::Intent>{},
                 .quickOwner = quickCurrent ? &pending.quickProperties.owner : nullptr,
                 .reflection = desc.domain->Reflection(),
                 .domain = sceneEditing ? desc.domain : nullptr}));
        }
        if (!pending.paneIntents.assetBrowser.empty()) {
            impl_->assetBrowserSession.Feedback().clear();
            if (next.assetBrowserVisualReview.has_value()) {
                DUCT_TRY(next.assetBrowserVisualReview->Apply(pending.paneIntents.assetBrowser));
            } else {
                if (!pending.assetBrowser.has_value()) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Asset Browser intents lost their projection",
                                             ErrorSubsystem::Editor);
                }
                auto assetCapabilities = OverlayAssetBrowserSessionCapabilities(
                    pending.assetBrowser->Capabilities(),
                    !desc.domain->ProjectAssets().IsScanning(),
                    desc.domain->ProjectAssets().CanImport(),
                    impl_->assetBrowserSession.NameEdit().has_value());
                const bool hadModal = impl_->assetBrowserSession.HasModal();
                DUCT_TRY(impl_->assetBrowserSession.Apply(next.assetBrowser, *pending.assetBrowser,
                                                          pending.paneIntents.assetBrowser,
                                                          assetCapabilities, assetServices));
                if (!hadModal && impl_->assetBrowserSession.HasModal())
                    DUCT_TRY(desc.domain->SceneEdit().NotifyModalOpening());
                if (desc.domain->ProjectAssets().HasPendingNativeDialog())
                    DUCT_TRY(desc.domain->SceneEdit().NotifyModalOpening());
            }
        }
        if (!pending.paneIntents.outputLog.empty()) {
            if (pending.outputLog == nullptr) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Output Log intents lost their product projection",
                                         ErrorSubsystem::Editor);
            }
            DUCT_TRY_ASSIGN(const auto clipboard,
                            DispatchOutputLogIntents(next.outputLog, *pending.outputLog,
                                                     pending.paneIntents.outputLog));
            if (clipboard) {
                auto copied = desc.engine->platform
                                  ? desc.engine->platform->SetClipboardText(*clipboard)
                                  : Result<void>::Err(ErrorCode::NotInitialized,
                                                      "Editor platform is unavailable",
                                                      ErrorSubsystem::Editor);
                if (copied.IsErr())
                    log::WriteErrorAt(log::Level::Warn, {"OutputLog"}, __FILE__, __LINE__,
                                      std::move(copied).TakeError().WithContext(
                                          "Copying Output Log to the clipboard"));
            }
        }
        if (!pending.paneIntents.console.empty()) {
            if (!next.consoleVisualReview.has_value()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Console intents have no visual-review owner",
                                         ErrorSubsystem::Editor);
            }
            DUCT_TRY(next.consoleVisualReview->Apply(pending.paneIntents.console));
        }
    }

    const workspace::Session::ApplyIntentDesc workspaceApply{
        .geometry = pending.workspaceGeometry.geometry.has_value()
                        ? &*pending.workspaceGeometry.geometry
                        : nullptr,
        .paneKeys = &impl_->paneKeys,
        .metrics = &pending.productLayout.workspaceMetrics,
    };
    const auto previousFloatingRoots =
        impl_->workspaceSession->AcceptedState().layout.floatingRoots;
    DUCT_TRY(impl_->workspaceSession->Apply(pending.workspaceIntents, workspaceApply));
    impl_->floatingToolWindows.RequestPlacements(
        previousFloatingRoots, impl_->workspaceSession->AcceptedState().layout.floatingRoots);

    if (!pending.floatingWindowMaximizeRequests.empty() && desc.managedWindows == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Floating Tool Window actions require a managed window platform",
                                 ErrorSubsystem::Editor);
    }
    for (const auto viewport : pending.floatingWindowMaximizeRequests) {
        DUCT_TRY(desc.managedWindows->ToggleMaximize(viewport));
    }

    if (!impl_->workspaceSession->Feedback().IsWorkspaceGestureActive()) {
        const auto& floatingRoots = impl_->workspaceSession->AcceptedState().layout.floatingRoots;
        DUCT_TRY(impl_->workspaceSession->UpdateFloatingWindowPlacements(
            impl_->floatingToolWindows.FilterLivePlacements(floatingRoots,
                                                            pending.floatingWindowPlacements)));
    }

    if (pending.resetConfirmed) {
        DUCT_TRY(impl_->workspaceSession->Apply(
            workspace::ResetLayoutIntent{
                .baseRevision = impl_->workspaceSession->Revision(),
                .geometryGeneration = pending.workspaceGeometry.generation,
                .sizeTier = pending.workspaceGeometry.geometry.has_value()
                                ? pending.workspaceGeometry.geometry->sizeTier
                                : workspace::SizeTier::UsableMinimum,
            },
            workspaceApply));
        impl_->resetConfirmationOpen = false;
    } else if (pending.resetCancelled) {
        impl_->resetConfirmationOpen = false;
    }

    const bool mainMenuOwnerRemainsActive = next.activePage == pending.mainMenuPage;
    for (const auto& intent : pending.menuIntents) {
        if (!mainMenuOwnerRemainsActive) {
            break;
        }
        if (const auto* show = std::get_if<ShowWorkspacePaneIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->Apply(
                workspace::ShowPaneIntent{
                    .pane = show->pane,
                    .baseRevision = impl_->workspaceSession->Revision(),
                    .geometryGeneration = pending.workspaceGeometry.generation,
                    .sizeTier = pending.workspaceGeometry.geometry.has_value()
                                    ? pending.workspaceGeometry.geometry->sizeTier
                                    : workspace::SizeTier::UsableMinimum,
                },
                workspaceApply));
        } else if (const auto* hide = std::get_if<HideWorkspacePaneIntent>(&intent)) {
            DUCT_TRY(impl_->workspaceSession->Apply(
                workspace::ClosePaneIntent{
                    .pane = hide->pane,
                    .baseRevision = impl_->workspaceSession->Revision(),
                    .geometryGeneration = pending.workspaceGeometry.generation,
                    .sizeTier = pending.workspaceGeometry.geometry.has_value()
                                    ? pending.workspaceGeometry.geometry->sizeTier
                                    : workspace::SizeTier::UsableMinimum,
                },
                workspaceApply));
        } else if (std::holds_alternative<ResetWorkspaceIntent>(intent)) {
            impl_->resetConfirmationOpen = true;
        } else if (const auto* command = std::get_if<ExecuteMenuCommandIntent>(&intent)) {
            if (const auto page = SettingsPageForCommand(command->stableName))
                impl_->settings.Open(page);
            else if (command->stableName == "duct.command.debug.profiler")
                next.activePage = WorkspacePage::Profiler;
            else if (command->stableName == "duct.command.debug.stats")
                next.statsOverlay = !next.statsOverlay;
            else
                DUCT_TRY(desc.domain->CommandRouter().ExecuteByName(command->stableName,
                                                                    *desc.services));
        } else if (const auto* paste = std::get_if<PasteIntent>(&intent)) {
            if (!desc.domain->SceneEdit().PasteAvailability().executable) {
                continue;
            }
            DUCT_TRY(paste->worldPosition ? desc.domain->SceneEdit().Paste(*paste->worldPosition)
                                          : desc.domain->SceneEdit().Paste());
        } else if (const auto* light = std::get_if<PlaceLocalLightIntent>(&intent)) {
            DUCT_TRY(desc.domain->PlaceLocalLight(light->kind, next.viewportLightPlacement));
        }
    }

    Result<void> windowAction = Result<void>::Ok();
    if (pending.windowAction == ProductWindowAction::Minimize) {
        windowAction = desc.chrome->Minimize(*desc.engine->window);
    } else if (pending.windowAction == ProductWindowAction::ToggleMaximize) {
        windowAction = desc.chrome->ToggleMaximize(*desc.engine->window);
    } else if (pending.windowAction == ProductWindowAction::Close) {
        windowAction = desc.chrome->RequestClose(*desc.engine->window);
    }
    DUCT_TRY(std::move(windowAction));
    impl_->state = std::move(next);
    if (desc.engine->applicationControl)
        desc.engine->applicationControl->SetCpuScopeRecordingEnabled(
            impl_->state.activePage == WorkspacePage::Profiler || impl_->state.statsOverlay);

    return Result<void>::Ok();
}

auto ProductSurface::ActivePage() const noexcept -> WorkspacePage {
    return impl_->state.activePage;
}

void ProductSurface::AbortFrame() noexcept {
    // Discards this-frame pending only; cross-frame waits and ProductUiState stay.
    if (impl_) {
        impl_->pending.reset();
    }
}

auto ProductSurface::HasPendingFrame() const noexcept -> bool {
    return impl_ != nullptr && impl_->pending.has_value();
}

auto ProductSurface::PublishInputFocus(InputSession& session,
                                       std::span<const dgui::InputObservation> observations,
                                       IManagedWindowPlatform& windows,
                                       platform::WindowId primaryWindow) const -> Result<void> {
    std::vector<FocusLocation> locations;
    std::vector<FocusRequest> requests;
    const auto& accepted = impl_->workspaceSession->AcceptedState();
    for (const auto& observation : observations) {
        DUCT_TRY_ASSIGN(const auto host, windows.QueryPlatformViewport(observation.viewport));
        if (!host.active)
            continue;
        FocusLocation location{.target = ViewportFocus{}, .window = host.windowId};
        if (observation.scope == "editor.profiler") {
            location.target = ProfilerFocus{};
            location.active = impl_->state.activePage == WorkspacePage::Profiler;
        } else if (observation.scope != "editor.viewport") {
            const PaneStableKey key{observation.scope};
            const auto group =
                std::ranges::find_if(accepted.layout.nodes.Nodes(), [&](const auto& node) {
                    const auto* panes = std::get_if<workspace::PaneGroup>(&node.content);
                    return panes && std::ranges::find(panes->tabs, key) != panes->tabs.end();
                });
            if (group == accepted.layout.nodes.Nodes().end())
                continue;
            const auto& panes = std::get<workspace::PaneGroup>(group->content);
            location.target = key;
            location.tabs = panes.tabs;
            location.active = panes.activePane == key;
            // Resolve the accepted destination independently of where the previous frame drew it.
            location.window = primaryWindow;
            for (const auto& root : accepted.layout.floatingRoots) {
                DUCT_TRY_ASSIGN(const bool contains, workspace::SubtreeContainsNode(
                                                         accepted.layout, root.root, group->id));
                if (!contains)
                    continue;
                const auto* runtime = impl_->floatingToolWindows.Find(root.windowId);
                location.window = runtime ? runtime->platformWindow.value_or(platform::WindowId{})
                                          : platform::WindowId{};
                break;
            }
            if (accepted.anchors.bottomStrip.collapsed && accepted.anchors.bottomStrip.root) {
                DUCT_TRY_ASSIGN(const bool collapsed,
                                workspace::SubtreeContainsNode(accepted.layout,
                                                               *accepted.anchors.bottomStrip.root,
                                                               group->id));
                location.active = location.active && !collapsed;
            }
        }
        if (observation.focusRequested && location.window == host.windowId)
            requests.push_back({location.target, location.window});
        if (std::ranges::find(locations, location.target, &FocusLocation::target) ==
            locations.end())
            locations.push_back(std::move(location));
        if (host.focused)
            session.InitializeWindowFocus(host.windowId);
    }
    session.Publish(std::move(locations), requests);
    return Result<void>::Ok();
}

auto ProductSurface::QueuePaneAction(const PaneStableKey& pane, std::string_view action,
                                     const DomainSession& domain) -> Result<void> {
    if (pane == impl_->paneKeys.hierarchy) {
        if (!domain.CommandRouter().CanExecute().executable)
            return Result<void>::Ok();
        if (action != editor_framework::kRenameAction || !impl_->pending ||
            !impl_->pending->hierarchy || HasModal() || impl_->state.sceneVisualReview) {
            return Result<void>::Ok();
        }
        const auto primary = domain.SceneEdit().PrimarySceneEntity();
        if (!primary) {
            return Result<void>::Ok();
        }
        for (const auto& row : impl_->pending->hierarchy->Model().rows) {
            DUCT_TRY_ASSIGN(auto address, impl_->pending->hierarchy->Resolve(row.key));
            if (address.kind == HierarchyAddressKind::Entity && address.entity == *primary) {
                impl_->pending->paneIntents.hierarchy.emplace_back(
                    hierarchy::BeginRenameIntent{.key = row.key});
                break;
            }
        }
        return Result<void>::Ok();
    }
    if (pane != impl_->paneKeys.assetBrowser || !impl_->pending ||
        impl_->assetBrowserSession.NameEdit() || HasModal())
        return Result<void>::Ok();
    if (!impl_->pending->assetBrowser) {
        if (action != editor_framework::kImportAssetAction ||
            !impl_->CanImportAssets(domain.ProjectAssets()))
            return Result<void>::Ok();
        DUCT_TRY_ASSIGN(auto projection, impl_->ProjectAssetBrowser(domain));
        impl_->pending->assetBrowser.emplace(std::move(projection));
    }
    const auto capabilities = OverlayAssetBrowserSessionCapabilities(
        impl_->pending->assetBrowser->Capabilities(), !domain.ProjectAssets().IsScanning(),
        domain.ProjectAssets().CanImport(), false);
    impl_->assetBrowserSession.QueuePaneAction(action, *impl_->pending->assetBrowser, capabilities,
                                               impl_->pending->paneIntents.assetBrowser);
    return Result<void>::Ok();
}

auto ProductSurface::HasPendingInputActivation() const -> bool {
    return (impl_->state.hierarchy.nameEdit && impl_->state.hierarchy.nameEdit->focusRequested) ||
           (impl_->assetBrowserSession.NameEdit() &&
            impl_->assetBrowserSession.NameEdit()->focusRequested);
}

void ProductSurface::QueuePreferences() {
    if (impl_->pending)
        impl_->pending->openPreferences = true;
}

auto ProductSurface::HasModal() const -> bool {
    return impl_->settings.IsOpen() || (impl_->pending && impl_->pending->openPreferences) ||
           impl_->resetConfirmationOpen || impl_->assetBrowserSession.PathForm().has_value();
}

} // namespace duct::editor
