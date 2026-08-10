#include "editor-app/app/product/editor_product_surface.h"
#include "editor-app/app/bootstrap/editor_settings_session.h"

#include "editor-app/app/product/development/editor_console_visual_review.h"
#include "editor-app/app/product/dispatch/editor_asset_browser_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_hierarchy_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_output_log_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_scene_controls_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_scene_intent_dispatcher.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
#include "editor-app/app/product/projection/editor_hierarchy_projector.h"
#include "editor-app/app/product/projection/editor_inspector_projector.h"
#include "editor-app/app/product/projection/editor_output_log_projector.h"
#include "editor-app/app/product/projection/editor_pane_service_projector.h"
#include "editor-app/app/product/projection/editor_scene_controls_projector.h"
#include "editor-app/app/product/projection/editor_scene_projector.h"
#include "editor-app/app/workbench/command/editor_command_router.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workspace/editor_workspace_constraints.h"
#include "editor-app/app/workspace/editor_workspace_presets.h"
#include "editor-app/app/workspace/editor_workspace_runtime.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/core/log/recent_log.h"
#include "engine/platform/window.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_framework/editor_services.h"
#include "engine/ui/editor_surfaces/editor_asset_browser_surface.h"
#include "engine/ui/editor_surfaces/editor_console_surface.h"
#include "engine/ui/editor_surfaces/editor_context_toolbar_surface.h"
#include "engine/ui/editor_surfaces/editor_global_toolbar_surface.h"
#include "engine/ui/editor_surfaces/editor_inspector_surface.h"
#include "engine/ui/editor_surfaces/editor_output_log_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_hierarchy_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"
#include "engine/ui/editor_surfaces/editor_status_bar_surface.h"
#include "engine/ui/editor_surfaces/editor_surface_availability.h"
#include "engine/ui/editor_surfaces/editor_toolbox_pane_surface.h"
#include "engine/ui/editor_widgets/duct_compact_divider.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace duct::editor {

namespace {

constexpr log::Category kLogCategory{"EditorProductSurface"};
constexpr EditorWindowHostId kPrimaryWindowHost{1};
constexpr EditorWorkspaceHostId kPrimaryWorkspaceHost{1};
constexpr EditorWorkspaceInstanceId kSceneWorkspace{1};
constexpr dgui::DguiDockHostId kSceneDockHost{101};
constexpr std::string_view kSceneDockHostStableId = "duct.editor.workspace.scene";

constexpr float kTitleBarHeight = 44.0F;
constexpr float kGlobalToolbarHeight = 34.0F;
constexpr float kContextToolbarTopGap = 1.0F;
constexpr float kContextToolbarHeight = 31.0F;
constexpr float kContextToolbarBottomGap = 2.0F;
constexpr float kStatusBarHeight = 22.0F;
constexpr float kMinimumWorkspaceWidth = 720.0F;
constexpr float kMinimumWorkspaceHeight = 360.0F;
constexpr float kPrimaryDividerX = 167.0F;
constexpr float kPrimaryContentX = 177.0F;

enum class ProductWindowAction : std::uint8_t {
    None,
    Minimize,
    MaximizeOrRestore,
    Close,
};

struct ProductLayout {
    dgui::DguiRect titleBar{};
    dgui::DguiRect globalToolbar{};
    dgui::DguiRect workspaceBackground{};
    dgui::DguiRect contextToolbar{};
    dgui::DguiRect dockHost{};
    dgui::DguiRect statusBar{};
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
    dgui::DguiHitTargetResult minimize{};
    dgui::DguiHitTargetResult maximize{};
    dgui::DguiHitTargetResult close{};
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
    bool workTrayOpen = true;
};

struct ProductDockState {
    std::optional<dgui::DguiDockTopologySnapshot> topology{};
    dgui::DguiVec2 presetExtent{};
    std::uint64_t topologyRevision = 1;
    bool presetDirty = true;
    bool appliedWorkTrayOpen = true;
    float rememberedWorkTrayHeight = 0.0F;
};

struct PendingProductFrame {
    std::optional<EditorSceneProjection> scene{};
    std::optional<EditorHierarchyProjection> hierarchy{};
    std::optional<EditorInspectorProjection> inspector{};
    std::optional<EditorAssetBrowserProjection> assetBrowser{};
    std::optional<EditorOutputLogProjection> outputLog{};
    std::vector<EditorGlobalToolbarIntent> globalIntents{};
    std::vector<EditorContextToolbarIntent> contextIntents{};
    std::vector<EditorToolboxPaneIntent> toolboxIntents{};
    std::vector<EditorSceneViewportIntent> viewportIntents{};
    std::vector<EditorSceneHierarchyIntent> hierarchyIntents{};
    std::vector<EditorInspectorIntent> inspectorIntents{};
    std::vector<EditorAssetBrowserIntent> assetBrowserIntents{};
    std::vector<EditorOutputLogIntent> outputLogIntents{};
    std::vector<EditorConsoleIntent> consoleIntents{};
    std::optional<dgui::DguiDockTopologySnapshot> observedTopology{};
    std::optional<EditorPaneInstanceId> closeRequested{};
    std::optional<bool> requestedWorkTrayOpen{};
    std::optional<dgui::DguiDockPaneId> requestedWorkTrayTab{};
    ProductWindowAction windowAction = ProductWindowAction::None;
};

[[nodiscard]] auto InvalidState(std::string message) -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto Srgb(std::uint8_t red, std::uint8_t green, std::uint8_t blue,
                        std::uint8_t alpha = 255) noexcept -> dgui::DguiColor {
    return dgui::PackColor(
        ui_theme::MakeLinearColorFromSrgb8(red, green, blue, static_cast<float>(alpha) / 255.0F));
}

[[nodiscard]] auto WithAlpha(dgui::DguiColor color, std::uint8_t alpha) noexcept
    -> dgui::DguiColor {
    return (color & 0x00FFFFFFU) | (static_cast<dgui::DguiColor>(alpha) << 24U);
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

[[nodiscard]] auto BuildProductLayout(float width, float height, float uiScale)
    -> Result<ProductLayout> {
    const float titleBarHeight = kTitleBarHeight * uiScale;
    const float globalToolbarHeight = kGlobalToolbarHeight * uiScale;
    const float contextToolbarTopGap = kContextToolbarTopGap * uiScale;
    const float contextToolbarHeight = kContextToolbarHeight * uiScale;
    const float contextToolbarBottomGap = kContextToolbarBottomGap * uiScale;
    const float statusBarHeight = kStatusBarHeight * uiScale;
    const float workspaceTop = titleBarHeight + globalToolbarHeight + contextToolbarTopGap +
                               contextToolbarHeight + contextToolbarBottomGap;
    const float statusTop = height - statusBarHeight;
    if (!std::isfinite(width) || !std::isfinite(height) || !std::isfinite(uiScale) ||
        uiScale <= 0.0F || width < kMinimumWorkspaceWidth * uiScale ||
        statusTop - workspaceTop < kMinimumWorkspaceHeight * uiScale) {
        return Result<ProductLayout>::Err(
            ErrorCode::InvalidData,
            "Editor product surface requires a finite window large enough for its workspace",
            ErrorSubsystem::Editor);
    }
    return Result<ProductLayout>::Ok({
        .titleBar = {.min = {0.0F, 0.0F}, .max = {width, titleBarHeight}},
        .globalToolbar = {.min = {0.0F, titleBarHeight},
                          .max = {width, titleBarHeight + globalToolbarHeight}},
        .workspaceBackground = {.min = {0.0F, titleBarHeight + globalToolbarHeight},
                                .max = {width, statusTop}},
        .contextToolbar = {.min = {4.0F * uiScale,
                                   titleBarHeight + globalToolbarHeight + contextToolbarTopGap},
                           .max = {width - 4.0F * uiScale, titleBarHeight + globalToolbarHeight +
                                                               contextToolbarTopGap +
                                                               contextToolbarHeight}},
        .dockHost = {.min = {0.0F, workspaceTop}, .max = {width, statusTop}},
        .statusBar = {.min = {0.0F, statusTop}, .max = {width, height}},
    });
}

[[nodiscard]] auto ScenePaneKinds() -> std::span<const EditorPaneKind> {
    static constexpr std::array kKinds{
        EditorPaneKind::Toolbox,   EditorPaneKind::SceneViewport, EditorPaneKind::Hierarchy,
        EditorPaneKind::Inspector, EditorPaneKind::AssetBrowser,  EditorPaneKind::Console,
        EditorPaneKind::OutputLog,
    };
    return kKinds;
}

[[nodiscard]] auto BuildDefaultProductDocument() -> Result<EditorWorkspaceLayoutDocumentV1> {
    EditorWorkspaceLayoutDocumentV1 document;
    document.hosts.push_back({.id = kPrimaryWindowHost,
                              .kind = EditorWindowHostKind::PrimaryEditor,
                              .stableId = "editor.primary"});
    document.workspaceRuntime.hosts.push_back({.id = kPrimaryWorkspaceHost,
                                               .windowHost = kPrimaryWindowHost,
                                               .orderedTabs = {kSceneWorkspace},
                                               .activeTab = kSceneWorkspace,
                                               .primary = true});
    document.workspaces.push_back({.id = kSceneWorkspace,
                                   .kind = EditorWorkspaceKind::Scene,
                                   .stableId = "workspace.scene.primary",
                                   .dockHost = kSceneDockHost,
                                   .dockHostStableId = std::string(kSceneDockHostStableId),
                                   .presetId = "builtin.scene.v1"});
    std::uint64_t id = 1;
    for (const auto kind : ScenePaneKinds()) {
        const EditorPaneInstanceState state{
            .id = EditorPaneInstanceId{id},
            .kind = kind,
            .workspaceKind = EditorWorkspaceKind::Scene,
            .workspace = kSceneWorkspace,
            .dockPane = dgui::DguiDockPaneId{id},
            .windowHost = kPrimaryWindowHost,
            .dockHost = kSceneDockHost,
            .open = true,
            .toolboxContextDeckExpanded = true,
        };
        document.panes.push_back(
            {.stableId = "workspace.scene.pane." + std::to_string(id), .state = state});
        ++id;
    }
    document.activeWorkspace = kSceneWorkspace;
    document.activePane = EditorPaneInstanceId{2};
    DUCT_TRY(ValidateEditorWorkspaceLayoutDocument(document));
    return Result<EditorWorkspaceLayoutDocumentV1>::Ok(std::move(document));
}

[[nodiscard]] auto
ValidateFirstBatchProductDocument(const EditorWorkspaceLayoutDocumentV1& document) -> Result<void> {
    DUCT_TRY(ValidateEditorWorkspaceLayoutDocument(document));
    if (document.workspaces.size() != 1 ||
        document.workspaces.front().kind != EditorWorkspaceKind::Scene ||
        document.workspaces.front().id != kSceneWorkspace ||
        document.workspaces.front().dockHost != kSceneDockHost ||
        document.workspaceRuntime.hosts.size() != 1 ||
        document.workspaceRuntime.hosts.front().id != kPrimaryWorkspaceHost ||
        document.workspaceRuntime.hosts.front().windowHost != kPrimaryWindowHost) {
        return Result<void>::Err(
            ErrorCode::SchemaVersionMismatch,
            "This Editor build only restores the first-batch primary Scene workspace contract",
            ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

class ProductDocking final {
  public:
    [[nodiscard]] static auto
    Create(EditorWorkspaceLayoutDocumentV1 document,
           std::optional<EditorPaneKind> preferredInitialWorkTrayPane = std::nullopt)
        -> Result<ProductDocking> {
        DUCT_TRY(ValidateFirstBatchProductDocument(document));
        DUCT_TRY_ASSIGN(auto catalog, EditorPaneCatalog::CreateBuiltIn());
        EditorPaneRuntimeState paneState;
        paneState.panes.reserve(document.panes.size());
        for (const auto& pane : document.panes) {
            paneState.panes.push_back(pane.state);
        }
        DUCT_TRY_ASSIGN(auto panes,
                        EditorPaneRuntime::Create(std::move(catalog), std::move(paneState)));
        DUCT_TRY_ASSIGN(auto workspaces, EditorWorkspaceRuntime::Create(document.workspaceRuntime));
        ProductDockState dockState;
        DUCT_TRY_ASSIGN(auto assetBrowserDefinition,
                        panes.Catalog().Definition(EditorPaneKind::AssetBrowser));
        dockState.rememberedWorkTrayHeight = assetBrowserDefinition.get().preferredExtent.height;
        const auto toolbox = std::ranges::find_if(panes.State().panes, [](const auto& pane) {
            return pane.kind == EditorPaneKind::Toolbox;
        });
        if (toolbox == panes.State().panes.end()) {
            return Result<ProductDocking>::Err(ErrorCode::InvalidData,
                                               "Scene workspace is missing its Toolbox pane",
                                               ErrorSubsystem::Editor);
        }
        dockState.appliedWorkTrayOpen = true;
        return Result<ProductDocking>::Ok(ProductDocking{std::move(document), std::move(workspaces),
                                                         std::move(panes), dockState,
                                                         preferredInitialWorkTrayPane});
    }

    ProductDocking(const ProductDocking&) = delete;
    auto operator=(const ProductDocking&) -> ProductDocking& = delete;
    ProductDocking(ProductDocking&&) noexcept = default;
    auto operator=(ProductDocking&&) noexcept -> ProductDocking& = default;

    [[nodiscard]] auto Document() const -> EditorWorkspaceLayoutDocumentV1 {
        auto document = document_;
        document.workspaceRuntime = workspaceRuntime_.State();
        document.panes.clear();
        for (const auto& pane : paneRuntime_.State().panes) {
            const auto record = std::ranges::find_if(document_.panes, [&](const auto& candidate) {
                return candidate.state.id == pane.id;
            });
            const std::string stableId =
                record == document_.panes.end()
                    ? "workspace.scene.pane." + std::to_string(pane.id.Value())
                    : record->stableId;
            document.panes.push_back({.stableId = stableId, .state = pane});
        }
        const auto active =
            document.activePane.has_value()
                ? std::ranges::find_if(document.panes,
                                       [&](const auto& pane) {
                                           return pane.state.id == *document.activePane &&
                                                  pane.state.open;
                                       })
                : document.panes.end();
        if (active == document.panes.end()) {
            const auto viewport = std::ranges::find_if(document.panes, [](const auto& pane) {
                return pane.state.kind == EditorPaneKind::SceneViewport && pane.state.open;
            });
            const auto firstOpen = std::ranges::find_if(
                document.panes, [](const auto& pane) { return pane.state.open; });
            document.activePane =
                viewport != document.panes.end()    ? std::optional{viewport->state.id}
                : firstOpen != document.panes.end() ? std::optional{firstOpen->state.id}
                                                    : std::nullopt;
        }
        return document;
    }

    [[nodiscard]] auto Panes() const
        -> std::vector<std::reference_wrapper<const EditorPaneInstanceState>> {
        std::vector<std::reference_wrapper<const EditorPaneInstanceState>> result;
        for (const auto& pane : paneRuntime_.State().panes) {
            if (pane.workspace == kSceneWorkspace && pane.open && pane.dockHost == kSceneDockHost) {
                result.emplace_back(std::cref(pane));
            }
        }
        return result;
    }

    [[nodiscard]] auto PaneState() const noexcept -> const EditorPaneRuntimeState& {
        return paneRuntime_.State();
    }

    [[nodiscard]] auto Pane(EditorPaneKind kind) const
        -> Result<std::reference_wrapper<const EditorPaneInstanceState>> {
        const auto found =
            std::ranges::find_if(paneRuntime_.State().panes, [kind](const auto& pane) {
                return pane.workspace == kSceneWorkspace && pane.kind == kind;
            });
        if (found == paneRuntime_.State().panes.end()) {
            return Result<std::reference_wrapper<const EditorPaneInstanceState>>::Err(
                ErrorCode::InvalidState, "Scene workspace is missing a required pane",
                ErrorSubsystem::Editor);
        }
        return Result<std::reference_wrapper<const EditorPaneInstanceState>>::Ok(std::cref(*found));
    }

    [[nodiscard]] auto EnsurePreset(dgui::DguiVec2 extent) -> Result<void> {
        if (!std::isfinite(extent.x) || !std::isfinite(extent.y) || extent.x <= 0.0F ||
            extent.y <= 0.0F) {
            return InvalidState("Scene workspace preset requires a positive host extent");
        }
        if (!state_.presetDirty && state_.topology.has_value()) {
            state_.presetExtent = extent;
            return Result<void>::Ok();
        }
        std::vector<EditorPaneInstanceState> panes;
        for (const auto& pane : paneRuntime_.State().panes) {
            if (pane.workspace == kSceneWorkspace) {
                panes.push_back(pane);
            }
        }
        DUCT_TRY_ASSIGN(state_.topology,
                        BuildEditorSceneWorkspacePreset(
                            paneRuntime_.Catalog(),
                            {.dockHost = kSceneDockHost, .hostExtent = extent, .panes = panes}));
        if (preferredInitialWorkTrayPane_.has_value()) {
            DUCT_TRY_ASSIGN(auto preferredPane, Pane(*preferredInitialWorkTrayPane_));
            const auto bottom =
                std::ranges::find(state_.topology->nodes, scene_preset_nodes::Bottom,
                                  &dgui::DguiDockSemanticNode::id);
            auto* leaf = bottom == state_.topology->nodes.end()
                             ? nullptr
                             : std::get_if<dgui::DguiDockLeafNode>(&bottom->content);
            if (leaf == nullptr ||
                std::ranges::find(leaf->tabs, preferredPane.get().dockPane) == leaf->tabs.end()) {
                return InvalidState("Preferred Work Tray pane is absent from the Scene preset");
            }
            leaf->activeTab = preferredPane.get().dockPane;
            preferredInitialWorkTrayPane_.reset();
        }
        state_.presetExtent = extent;
        state_.presetDirty = false;
        state_.appliedWorkTrayOpen = true;
        ++state_.topologyRevision;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto SetToolboxExpanded(bool expanded) -> Result<void> {
        DUCT_TRY_ASSIGN(auto pane, Pane(EditorPaneKind::Toolbox));
        if (pane.get().toolboxContextDeckExpanded == expanded) {
            return Result<void>::Ok();
        }
        DUCT_TRY_ASSIGN(auto mutation,
                        paneRuntime_.SetToolboxContextDeckExpanded(pane.get().id, expanded));
        bool preferredExtentRequested = false;
        bool persistenceRequested = false;
        for (const auto& effect : mutation.effects) {
            if (const auto* extent = std::get_if<EditorSetPanePreferredExtentEffect>(&effect)) {
                if (preferredExtentRequested || extent->pane != pane.get().id ||
                    !std::isfinite(extent->preferredExtent.width) ||
                    extent->preferredExtent.width <= 0.0F) {
                    return InvalidState("Toolbox expansion produced an invalid extent effect");
                }
                preferredExtentRequested = true;
            } else if (std::holds_alternative<EditorPersistPaneLayoutEffect>(effect)) {
                if (persistenceRequested) {
                    return InvalidState("Toolbox expansion produced duplicate persistence effects");
                }
                persistenceRequested = true;
            } else {
                return InvalidState("Toolbox expansion produced an unsupported pane effect");
            }
        }
        if (!preferredExtentRequested || !persistenceRequested) {
            return InvalidState("Toolbox expansion did not close its layout effects");
        }
        // The pane model is read by BuildEditorWorkspaceDockModel on the next frame. Advancing the
        // revision in the same transaction forces DGUI to materialize the new fixed-width
        // constraint before the expanded Context Deck is allowed to draw at its full geometry.
        ++state_.topologyRevision;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto SynchronizeWorkTrayOpen(bool open, float collapsedExtent, float uiScale)
        -> Result<void> {
        if (!std::isfinite(collapsedExtent) || collapsedExtent <= 0.0F || !std::isfinite(uiScale) ||
            uiScale <= 0.0F) {
            return InvalidState("Work Tray collapse requires a positive tab-bar extent");
        }
        if (state_.appliedWorkTrayOpen == open || !state_.topology.has_value()) {
            return Result<void>::Ok();
        }
        const auto group = std::ranges::find(state_.topology->nodes, scene_preset_nodes::Bottom,
                                             &dgui::DguiDockSemanticNode::id);
        if (group == state_.topology->nodes.end()) {
            state_.appliedWorkTrayOpen = open;
            return Result<void>::Ok();
        }
        DUCT_TRY_ASSIGN(auto viewport,
                        paneRuntime_.Catalog().Definition(EditorPaneKind::SceneViewport));
        if (group->rect.Height() <= 0.0F) {
            const auto parent = std::ranges::find_if(state_.topology->nodes, [&](const auto& node) {
                const auto* split = std::get_if<dgui::DguiDockSplitNode>(&node.content);
                return split != nullptr && (split->firstChild == scene_preset_nodes::Bottom ||
                                            split->secondChild == scene_preset_nodes::Bottom);
            });
            auto* split = parent == state_.topology->nodes.end()
                              ? nullptr
                              : std::get_if<dgui::DguiDockSplitNode>(&parent->content);
            if (split == nullptr || split->axis != dgui::DguiDockSplitAxis::Vertical ||
                state_.presetExtent.y <= collapsedExtent + viewport.get().minimumExtent.height) {
                return InvalidState("Work Tray cannot initialize collapsed preset geometry");
            }
            const bool groupFirst = split->firstChild == scene_preset_nodes::Bottom;
            split->splitRatio = groupFirst ? collapsedExtent / state_.presetExtent.y
                                           : 1.0F - collapsedExtent / state_.presetExtent.y;
            DUCT_TRY(dgui::ValidateDguiDockTopology(*state_.topology));
            state_.appliedWorkTrayOpen = false;
            ++state_.topologyRevision;
            return Result<void>::Ok();
        }
        DUCT_TRY_ASSIGN(
            auto resized,
            ResizeEditorDockGroup({.topology = *state_.topology,
                                   .groupNode = scene_preset_nodes::Bottom,
                                   .expandedExtent = state_.rememberedWorkTrayHeight,
                                   .collapsedExtent = collapsedExtent,
                                   .siblingMinimumExtent = viewport.get().minimumExtent.height,
                                   .uiScale = uiScale,
                                   .expanded = open}));
        state_.topology = std::move(resized.topology);
        state_.rememberedWorkTrayHeight = resized.rememberedExpandedExtent;
        state_.appliedWorkTrayOpen = open;
        ++state_.topologyRevision;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto ObserveTopology(dgui::DguiDockTopologySnapshot topology) -> Result<void> {
        if (topology.host != kSceneDockHost) {
            return InvalidState("Observed Scene topology belongs to another dock host");
        }
        DUCT_TRY(dgui::ValidateDguiDockTopology(topology));
        for (const auto& pane : paneRuntime_.State().panes) {
            if (!pane.open) {
                continue;
            }
            const auto native =
                std::ranges::find(topology.panes, pane.dockPane, &dgui::DguiDockPaneTopology::id);
            if (native != topology.panes.end() && native->docked && !native->rawFloating) {
                DUCT_TRY(paneRuntime_.RecordStableDockCommit(pane.id, topology));
            }
        }
        state_.topology = std::move(topology);
        return Result<void>::Ok();
    }

    [[nodiscard]] auto ClosePane(EditorPaneInstanceId pane,
                                 const dgui::DguiDockTopologySnapshot& topology) -> Result<void> {
        DUCT_TRY_ASSIGN(auto mutation, paneRuntime_.ClosePane(
                                           pane, EditorWindowHostKind::PrimaryEditor, topology));
        std::optional<dgui::DguiDockTopologySnapshot> next;
        for (auto& effect : mutation.effects) {
            if (auto* applied = std::get_if<EditorApplyPaneDockTopologyEffect>(&effect)) {
                next = std::move(applied->topology);
            } else if (!std::holds_alternative<EditorPersistPaneLayoutEffect>(effect)) {
                return InvalidState("Primary Scene pane close produced an unsupported host effect");
            }
        }
        if (!next.has_value()) {
            return InvalidState("Primary Scene pane close did not produce a topology");
        }
        state_.topology = std::move(next);
        ++state_.topologyRevision;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto CaptureLayout() const -> Result<EditorWorkspaceLayoutBundle> {
        return CaptureEditorWorkspaceLayout(
            Document(), std::array{EditorDockHostCaptureSource{.dockHost = kSceneDockHost,
                                                               .runtime = &dockRuntime_}});
    }

    [[nodiscard]] auto RestoreNativeLayout(const EditorWorkspaceLayoutRestorePlan& plan)
        -> Result<void> {
        DUCT_TRY(dockRuntime_.Reset());
        const auto decision = std::ranges::find(plan.dockHosts, kSceneDockHost,
                                                &EditorDockHostRestoreDecision::dockHost);
        if (decision == plan.dockHosts.end()) {
            return InvalidState("Scene workspace restore plan omitted its dock host");
        }
        if (decision->mode == EditorDockHostRestoreMode::NativeBlob) {
            if (!decision->blob.has_value()) {
                return InvalidState("Scene workspace native restore omitted its layout blob");
            }
            DUCT_TRY(dockRuntime_.RestoreLayout(kSceneDockHost, *decision->blob));
        }
        state_.topology.reset();
        state_.presetDirty = true;
        ++state_.topologyRevision;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto Runtime() noexcept -> dgui::DguiDockRuntime& { return dockRuntime_; }
    [[nodiscard]] auto Runtime() const noexcept -> const dgui::DguiDockRuntime& {
        return dockRuntime_;
    }
    [[nodiscard]] auto State() noexcept -> ProductDockState& { return state_; }
    [[nodiscard]] auto State() const noexcept -> const ProductDockState& { return state_; }
    [[nodiscard]] auto Catalog() const noexcept -> const EditorPaneCatalog& {
        return paneRuntime_.Catalog();
    }

  private:
    ProductDocking(EditorWorkspaceLayoutDocumentV1 document,
                   EditorWorkspaceRuntime workspaceRuntime, EditorPaneRuntime paneRuntime,
                   ProductDockState state,
                   std::optional<EditorPaneKind> preferredInitialWorkTrayPane)
        : document_(std::move(document)), workspaceRuntime_(std::move(workspaceRuntime)),
          paneRuntime_(std::move(paneRuntime)), state_(std::move(state)),
          preferredInitialWorkTrayPane_(preferredInitialWorkTrayPane) {}

    EditorWorkspaceLayoutDocumentV1 document_{};
    EditorWorkspaceRuntime workspaceRuntime_;
    EditorPaneRuntime paneRuntime_;
    dgui::DguiDockRuntime dockRuntime_{};
    ProductDockState state_{};
    std::optional<EditorPaneKind> preferredInitialWorkTrayPane_{};
};

[[nodiscard]] auto BuildContextToolbarStyle(const ProductPalette& palette) noexcept
    -> EditorContextToolbarStyle {
    return {
        .background = palette.contextToolbar,
        .dividerBase = palette.toolbar,
        .raised = palette.raised,
        .raisedHover = palette.raisedHover,
        .inset = palette.inset,
        .border = palette.border,
        .text = palette.text,
        .textSecondary = palette.textSecondary,
        .textMuted = palette.textMuted,
        .accent = palette.accent,
        .surfaceSelected = palette.surfaceSelected,
    };
}

[[nodiscard]] auto BuildToolboxStyle(const ProductPalette& palette) noexcept
    -> EditorToolboxPaneStyle {
    return {
        .toolRail = {.surface = palette.toolbar,
                     .selectedSurface = palette.surfaceSelected,
                     .hoverSurface = palette.raisedHover,
                     .pressedSurface = palette.inset,
                     .pressedBorder = WithAlpha(palette.border, 96),
                     .accent = palette.accent,
                     .primaryText = palette.text,
                     .secondaryText = palette.textSecondary,
                     .mutedText = palette.textMuted,
                     .tooltipSurface = WithAlpha(palette.popup, 248),
                     .tooltipBorder = WithAlpha(palette.borderStrong, 210),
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
                        .axisText = {Srgb(186, 96, 96), Srgb(104, 160, 108), Srgb(98, 130, 186)},
                        .text = palette.text,
                        .textSecondary = palette.textSecondary,
                        .textMuted = palette.textMuted,
                        .textOnAccent = palette.textOnAccent},
    };
}

[[nodiscard]] auto BuildViewportStyle(const ProductPalette& palette) noexcept
    -> EditorSceneViewportStyle {
    return {
        .canvas = palette.canvas,
        .borderStrong = palette.borderStrong,
        .text = palette.text,
        .textSecondary = palette.textSecondary,
        .textMuted = palette.textMuted,
        .accent = palette.accent,
        .accentHigh = palette.accentHigh,
        .shadow = palette.shadow,
        .success = palette.success,
        .warning = palette.warning,
        .error = palette.error,
    };
}

[[nodiscard]] auto BuildHierarchyStyle(const ProductPalette& palette) noexcept
    -> EditorSceneHierarchyStyle {
    return {
        .panel = palette.browser,
        .header = palette.toolbar,
        .headerShadow = palette.shadow,
        .inset = palette.inset,
        .border = palette.border,
        .raisedHover = palette.raisedHover,
        .tabSelected = palette.surfaceActive,
        .surfaceSelected = palette.surfaceSelected,
        .accent = palette.accent,
        .text = palette.text,
        .textSecondary = palette.textSecondary,
        .textMuted = palette.textMuted,
    };
}

[[nodiscard]] auto BuildInspectorStyle(const ProductPalette& palette) noexcept
    -> EditorInspectorStyle {
    return {
        .panel = palette.panel,
        .toolbar = palette.toolbar,
        .inset = palette.inset,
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
        .axisColors = {Srgb(186, 96, 96), Srgb(104, 160, 108), Srgb(98, 130, 186)},
        .meshGradient = {Srgb(101, 112, 113), Srgb(48, 55, 56), Srgb(25, 29, 30), Srgb(62, 70, 71)},
        .materialBase = Srgb(53, 51, 47),
        .materialMid = Srgb(91, 87, 78),
        .materialHighlight = Srgb(145, 140, 125),
        .materialOutline = Srgb(118, 115, 105),
        .scrollTrack = Srgb(12, 12, 12, 150),
        .scrollThumb = Srgb(70, 70, 70, 200),
        .scrollThumbHovered = Srgb(92, 92, 92, 220),
    };
}

[[nodiscard]] auto BuildAssetBrowserStyle(const ProductPalette& palette) noexcept
    -> EditorAssetBrowserStyle {
    return {
        .canvas = palette.canvas,
        .browser = palette.browser,
        .toolbar = palette.toolbar,
        .raised = palette.raised,
        .raisedHover = palette.raisedHover,
        .control = palette.control,
        .inset = palette.inset,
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
        .textureNeutral = Srgb(66, 61, 53),
    };
}

[[nodiscard]] auto BuildWorkTrayStyle(const ProductPalette& palette) noexcept
    -> EditorWorkTrayStyle {
    return {
        .canvas = palette.canvas,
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
        .success = palette.success,
    };
}

[[nodiscard]] auto BuildStatusBarStyle(const ProductPalette& palette) noexcept
    -> EditorStatusBarStyle {
    return {
        .chrome = palette.chrome,
        .borderStrong = palette.borderStrong,
        .textSecondary = palette.textSecondary,
        .textMuted = palette.textMuted,
        .textSubdued = Srgb(130, 138, 140),
        .textStandard = Srgb(170, 177, 179),
        .textStrong = Srgb(190, 197, 199),
        .success = palette.success,
        .warning = palette.warning,
        .error = palette.error,
    };
}

[[nodiscard]] auto BuildChromeGeometry(float width, float uiScale) noexcept
    -> ProductChromeGeometry {
    const float buttonWidth = 46.0F * uiScale;
    const float closeX = width - buttonWidth;
    const float maximizeX = closeX - buttonWidth;
    const float minimizeX = maximizeX - buttonWidth;
    const float projectX = minimizeX - 168.0F * uiScale;
    const float documentWidth = 360.0F * uiScale;
    const float documentX = (width - documentWidth) * 0.5F;
    return {
        .brand = {.min = {0.0F, 0.0F},
                  .max = {kPrimaryDividerX * uiScale, kTitleBarHeight * uiScale}},
        .menus = {.min = {kPrimaryDividerX * uiScale, 0.0F},
                  .max = {(kPrimaryDividerX + 324.0F) * uiScale, kTitleBarHeight * uiScale}},
        .document = {.min = {documentX, 0.0F},
                     .max = {documentX + documentWidth, kTitleBarHeight * uiScale}},
        .project = {.min = {projectX, 6.0F * uiScale},
                    .max = {projectX + 160.0F * uiScale, 38.0F * uiScale}},
        .minimize = {.min = {minimizeX, 0.0F}, .max = {maximizeX, kTitleBarHeight * uiScale}},
        .maximize = {.min = {maximizeX, 0.0F}, .max = {closeX, kTitleBarHeight * uiScale}},
        .close = {.min = {closeX, 0.0F}, .max = {width, kTitleBarHeight * uiScale}},
    };
}

[[nodiscard]] auto ToChromeRect(const dgui::DguiRect& rect) noexcept -> platform::WindowChromeRect {
    return {.x = static_cast<std::int32_t>(rect.min.x),
            .y = static_cast<std::int32_t>(rect.min.y),
            .width = static_cast<std::int32_t>(rect.Width()),
            .height = static_cast<std::int32_t>(rect.Height())};
}

void AddHitTestRegion(platform::WindowHitTestProvider& provider,
                      platform::WindowHitTestRegion region, const dgui::DguiRect& rect) {
    if (rect.Width() > 0.0F && rect.Height() > 0.0F) {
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
    provider.fallbackTitleBarHeight =
        static_cast<std::int32_t>(std::round(kTitleBarHeight * uiScale));
    provider.fallbackResizeBorder = static_cast<std::int32_t>(resize);
    provider.maximizeButtonPaintPolicy = platform::WindowMaximizeButtonPaintPolicy::ClientDrawn;
    provider.regions.reserve(12);
    AddHitTestRegion(provider, platform::WindowHitTestRegion::ResizeTopLeft,
                     {.min = {0.0F, 0.0F}, .max = {resize, resize}});
    AddHitTestRegion(provider, platform::WindowHitTestRegion::ResizeTopRight,
                     {.min = {width - resize, 0.0F}, .max = {width, resize}});
    AddHitTestRegion(provider, platform::WindowHitTestRegion::ResizeTop,
                     {.min = {resize, 0.0F}, .max = {width - resize, resize}});
    AddHitTestRegion(provider, platform::WindowHitTestRegion::Client, geometry.brand);
    AddHitTestRegion(provider, platform::WindowHitTestRegion::Client, geometry.menus);
    AddHitTestRegion(provider, platform::WindowHitTestRegion::Client, geometry.project);
    AddHitTestRegion(provider, platform::WindowHitTestRegion::Client, geometry.minimize);
    AddHitTestRegion(provider, platform::WindowHitTestRegion::MaximizeButton, geometry.maximize);
    AddHitTestRegion(provider, platform::WindowHitTestRegion::Client, geometry.close);
    AddHitTestRegion(provider, platform::WindowHitTestRegion::Caption,
                     {.min = {0.0F, resize}, .max = {width, kTitleBarHeight * uiScale}});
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

[[nodiscard]] auto ResolveChromeInteractions(dgui::DguiCanvas& canvas,
                                             const ProductChromeGeometry& geometry,
                                             bool interactionEnabled)
    -> Result<ProductChromeInteractions> {
    ProductChromeInteractions result{};
    struct Target {
        std::string_view id;
        const dgui::DguiRect* rect = nullptr;
        dgui::DguiHitTargetResult* output = nullptr;
    };
    const std::array targets{
        Target{"editor.chrome.project", &geometry.project, &result.project},
        Target{"editor.chrome.minimize", &geometry.minimize, &result.minimize},
        Target{"editor.chrome.maximize", &geometry.maximize, &result.maximize},
        Target{"editor.chrome.close", &geometry.close, &result.close},
    };
    for (const auto& target : targets) {
        DUCT_TRY_ASSIGN(*target.output, canvas.HitTarget({.id = {.value = target.id},
                                                          .rect = *target.rect,
                                                          .disabled = !interactionEnabled}));
    }
    return Result<ProductChromeInteractions>::Ok(result);
}

[[nodiscard]] auto
DrawProductChrome(dgui::DguiCanvas& canvas, const ProductChromeGeometry& geometry,
                  const ProductChromeInteractions& interaction, const ProductPalette& palette,
                  const EditorProductTypography& typography, std::string_view documentLabel,
                  std::string_view projectLabel, bool maximized, float uiScale)
    -> Result<ProductWindowAction> {
    DUCT_TRY(canvas.AddRectFilled({0.0F, 0.0F}, {geometry.close.max.x, kTitleBarHeight * uiScale},
                                  palette.chrome));
    if (interaction.project.hovered) {
        DUCT_TRY(canvas.AddRectFilled(geometry.project.min, geometry.project.max,
                                      palette.controlHover, 1.5F * uiScale));
    } else {
        DUCT_TRY(canvas.AddRectFilled(geometry.project.min, geometry.project.max, palette.control,
                                      1.5F * uiScale));
    }
    DUCT_TRY(canvas.AddRect(geometry.project.min, geometry.project.max,
                            WithAlpha(palette.border, 170), 1.5F * uiScale));

    if (interaction.minimize.hovered) {
        DUCT_TRY(canvas.AddRectFilled(geometry.minimize.min, geometry.minimize.max,
                                      palette.controlHover));
    }
    if (interaction.maximize.hovered) {
        DUCT_TRY(canvas.AddRectFilled(geometry.maximize.min, geometry.maximize.max,
                                      palette.controlHover));
    }
    if (interaction.close.hovered) {
        DUCT_TRY(canvas.AddRectFilled(geometry.close.min, geometry.close.max, palette.dangerHover));
    }

    DUCT_TRY(canvas.AddIcon(ui_theme::EditorIconRole::DuctLogo, {7.0F * uiScale, 10.0F * uiScale},
                            {31.0F * uiScale, 34.0F * uiScale}, 0xFFFFFFFFU));
    DUCT_TRY(canvas.AddIcon(ui_theme::EditorIconRole::DuctEditorWordmark,
                            {38.0F * uiScale, 13.0F * uiScale}, {158.0F * uiScale, 31.0F * uiScale},
                            0xFFFFFFFFU));
    DUCT_TRY(editor_widgets::DrawDuctCompactDivider(
        canvas, {.orientation = editor_widgets::DuctCompactDividerOrientation::Vertical,
                 .position = kPrimaryDividerX * uiScale,
                 .start = 0.0F,
                 .end = kTitleBarHeight * uiScale,
                 .baseColor = palette.chrome}));
    DUCT_TRY(DrawLeftText(canvas, typography.panelTitle, geometry.menus,
                          "File   Edit   Create   Scene   Build   Debug   Tools   Window   Help",
                          palette.textSecondary,
                          kPrimaryContentX * uiScale - geometry.menus.min.x));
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

    const auto drawWindowIcon = [&](ui_theme::EditorIconRole role, const dgui::DguiRect& rect,
                                    bool hovered) -> Result<void> {
        const float size = 20.0F * uiScale;
        const dgui::DguiVec2 min{.x = rect.min.x + (rect.Width() - size) * 0.5F,
                                 .y = rect.min.y + (rect.Height() - size) * 0.5F};
        return canvas.AddIcon(role, min, {.x = min.x + size, .y = min.y + size},
                              hovered ? palette.text : palette.textSecondary);
    };
    DUCT_TRY(drawWindowIcon(ui_theme::EditorIconRole::ChromeMinimize, geometry.minimize,
                            interaction.minimize.hovered));
    DUCT_TRY(drawWindowIcon(maximized ? ui_theme::EditorIconRole::ChromeUnmaximize
                                      : ui_theme::EditorIconRole::ChromeMaximize,
                            geometry.maximize, interaction.maximize.hovered));
    DUCT_TRY(drawWindowIcon(ui_theme::EditorIconRole::ChromeClose, geometry.close,
                            interaction.close.hovered));

    if (interaction.minimize.pressed) {
        return Result<ProductWindowAction>::Ok(ProductWindowAction::Minimize);
    }
    if (interaction.maximize.pressed) {
        return Result<ProductWindowAction>::Ok(ProductWindowAction::MaximizeOrRestore);
    }
    if (interaction.close.pressed) {
        return Result<ProductWindowAction>::Ok(ProductWindowAction::Close);
    }
    return Result<ProductWindowAction>::Ok(ProductWindowAction::None);
}

[[nodiscard]] constexpr auto OwnsPaneContentScrolling(EditorPaneKind kind) noexcept -> bool {
    return kind == EditorPaneKind::Toolbox || kind == EditorPaneKind::SceneViewport ||
           kind == EditorPaneKind::Hierarchy || kind == EditorPaneKind::Inspector ||
           kind == EditorPaneKind::AssetBrowser || kind == EditorPaneKind::Console ||
           kind == EditorPaneKind::OutputLog;
}

[[nodiscard]] auto CollapsedDockTabHeight(const EditorProductResolvedStyle& style,
                                          const EditorProductTypography& typography, float uiScale)
    -> Result<float> {
    DUCT_TRY_ASSIGN(const float padding, style.Metric(ui_theme::UiMetricRole::DockTabPadding));
    const float height = typography.body.sizePx + std::max(2.0F * uiScale, padding * 0.5F) * 2.0F;
    if (!std::isfinite(height) || height <= 0.0F) {
        return Result<float>::Err(ErrorCode::InvalidState,
                                  "Work Tray collapse requires resolved dock chrome metrics",
                                  ErrorSubsystem::Editor);
    }
    return Result<float>::Ok(height);
}

[[nodiscard]] auto DrawUnavailable(dgui::DguiCanvas& canvas, const dgui::DguiRect& rect,
                                   std::string_view reason,
                                   const EditorProductTypography& typography,
                                   const ProductPalette& palette, float uiScale) -> Result<void> {
    return DrawEditorUnavailableSurface(
        canvas,
        {.rect = rect,
         .availability = {.state = EditorSurfaceAvailabilityState::Unavailable, .reason = reason},
         .titleFont = typography.panelTitle,
         .bodyFont = typography.body,
         .background = palette.canvas,
         .titleColor = palette.text,
         .reasonColor = palette.textMuted,
         .uiScale = uiScale});
}

[[nodiscard]] auto DrawUnavailablePageContext(dgui::DguiCanvas& canvas, const dgui::DguiRect& rect,
                                              EditorWorkspacePage page,
                                              const EditorProductTypography& typography,
                                              const ProductPalette& palette, float uiScale)
    -> Result<void> {
    std::string_view label = "Unavailable Workspace";
    switch (page) {
    case EditorWorkspacePage::Materials:
        label = "Materials";
        break;
    case EditorWorkspacePage::Animation:
        label = "Animation";
        break;
    case EditorWorkspacePage::Profiler:
        label = "Profiler";
        break;
    case EditorWorkspacePage::Scene:
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Scene cannot use the unavailable page context",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY(canvas.AddRectFilled(rect.min, rect.max, palette.contextToolbar));
    DUCT_TRY(DrawLeftText(canvas, typography.body, rect, label, palette.text, 10.0F * uiScale));
    return DrawLeftText(canvas, typography.annotation,
                        {.min = {rect.max.x - 250.0F * uiScale, rect.min.y}, .max = rect.max},
                        "Product service not connected", palette.textMuted, 8.0F * uiScale);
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
        ErrorCode::InvalidData, "Scene is not an unavailable product page", ErrorSubsystem::Editor);
}

struct SceneDrawContext {
    app::EngineContext& engine;
    EditorDomainSession& domain;
    dgui::DguiFrame& frame;
    const EditorProductResolvedStyle& style;
    const EditorProductTypography& typography;
    const ProductPalette& palette;
    const EditorPaneServiceProjection& services;
    ProductDocking& docking;
    ProductUiState& state;
    EditorSceneControlsProjection controls;
    PendingProductFrame& pending;
    dgui::DguiInputState input{};
    EditorSceneViewportTextureSlot texture{};
    float uiScale = 1.0F;
    bool interactionEnabled = true;
};

[[nodiscard]] auto DrawScenePane(dgui::DguiCanvas& canvas, dgui::DguiCanvas& foregroundCanvas,
                                 const EditorPaneInstanceState& pane,
                                 const dgui::DguiDockPaneResult& paneFrame,
                                 SceneDrawContext& context) -> Result<void> {
    DUCT_TRY_ASSIGN(auto availability,
                    context.services.SurfaceAvailability(EditorWorkspaceKind::Scene, pane.kind));
    if (pane.kind == EditorPaneKind::Console && context.state.consoleVisualReview.has_value()) {
        availability = {.state = EditorSurfaceAvailabilityState::Ready};
    }
    if (availability.state == EditorSurfaceAvailabilityState::Unavailable) {
        return DrawUnavailable(canvas, paneFrame.contentRect, availability.reason,
                               context.typography, context.palette, context.uiScale);
    }
    switch (pane.kind) {
    case EditorPaneKind::Toolbox: {
        DUCT_TRY_ASSIGN(auto result,
                        DrawEditorToolboxPane(
                            canvas, foregroundCanvas, context.frame.Context(),
                            {.contentRect = paneFrame.contentRect,
                             .model = context.controls.toolbox,
                             .fonts = {.panelTitle = context.typography.panelTitle,
                                       .deckSectionTitle = context.typography.deckSectionTitle,
                                       .body = context.typography.body,
                                       .annotation = context.typography.annotation},
                             .style = BuildToolboxStyle(context.palette),
                             .input = context.input,
                             .uiScale = context.uiScale,
                             .interactionEnabled = context.interactionEnabled}));
        context.pending.toolboxIntents = std::move(result.intents);
        return Result<void>::Ok();
    }
    case EditorPaneKind::SceneViewport: {
        if (!context.pending.scene.has_value()) {
            return InvalidState("Scene viewport projection is not available");
        }
        const auto view = context.pending.scene->View();
        DUCT_TRY_ASSIGN(
            auto result,
            DrawEditorSceneViewportPane(
                canvas, {.contentRect = paneFrame.contentRect,
                         .mode = EditorSceneViewportPaneMode::Product,
                         .host = EditorSceneViewportPaneHostContext{.dockHost = kSceneDockHost,
                                                                    .dockPane = pane.dockPane,
                                                                    .platformViewport =
                                                                        paneFrame.platformViewport,
                                                                    .dpiScale = paneFrame.dpiScale,
                                                                    .visible = paneFrame.visible,
                                                                    .focused = paneFrame.focused,
                                                                    .hovered = paneFrame.hovered},
                         .metrics = {.quadCellGap = 2.0F},
                         .model = view.viewport,
                         .fonts = {.body = context.typography.body},
                         .style = BuildViewportStyle(context.palette),
                         .texture = view.texture,
                         .uiScale = context.uiScale,
                         .interactionEnabled = context.interactionEnabled}));
        context.pending.viewportIntents = std::move(result.intents);
        if (context.engine.window != nullptr && result.geometry.visible &&
            result.geometry.imageRect.Width() > 0.0F && result.geometry.imageRect.Height() > 0.0F) {
            DUCT_TRY(context.domain.Viewport().ObserveViewportPane(
                pane.id, context.engine.window->Id(), result.geometry));
        }
        return Result<void>::Ok();
    }
    case EditorPaneKind::Hierarchy: {
        if (!context.pending.hierarchy.has_value()) {
            return InvalidState("Hierarchy projection is not available");
        }
        DUCT_TRY_ASSIGN(auto result, DrawEditorSceneHierarchy(
                                         canvas, context.frame.Context(),
                                         {.rect = paneFrame.contentRect,
                                          .model = context.pending.hierarchy->Model(),
                                          .fonts = {.body = context.typography.body,
                                                    .annotation = context.typography.annotation},
                                          .style = BuildHierarchyStyle(context.palette),
                                          .input = context.input,
                                          .uiScale = context.uiScale,
                                          .interactionEnabled = context.interactionEnabled}));
        context.pending.hierarchyIntents = std::move(result.intents);
        return Result<void>::Ok();
    }
    case EditorPaneKind::Inspector: {
        if (!context.pending.inspector.has_value()) {
            return InvalidState("Inspector projection is not available");
        }
        DUCT_TRY_ASSIGN(auto result,
                        DrawEditorInspector(canvas, context.frame.Context(),
                                            {.rect = paneFrame.contentRect,
                                             .model = context.pending.inspector->Model(),
                                             .fonts = {.body = context.typography.body,
                                                       .panelTitle = context.typography.panelTitle},
                                             .style = BuildInspectorStyle(context.palette),
                                             .input = context.input,
                                             .uiScale = context.uiScale,
                                             .interactionEnabled = context.interactionEnabled}));
        context.pending.inspectorIntents = std::move(result.intents);
        return Result<void>::Ok();
    }
    case EditorPaneKind::AssetBrowser: {
        if (!context.pending.assetBrowser.has_value()) {
            return InvalidState("Ready Asset Browser has no product projection");
        }
        DUCT_TRY_ASSIGN(
            auto result,
            DrawEditorAssetBrowser(canvas, context.frame.Context(),
                                   {.rect = paneFrame.contentRect,
                                    .model = context.pending.assetBrowser->Model(),
                                    .uiState = context.state.assetBrowser.surface,
                                    .fonts = {.body = context.typography.body,
                                              .annotation = context.typography.annotation},
                                    .style = BuildAssetBrowserStyle(context.palette),
                                    .availability = availability,
                                    .capabilities = context.pending.assetBrowser->Capabilities(),
                                    .input = context.input,
                                    .uiScale = context.uiScale,
                                    .interactionEnabled = context.interactionEnabled}));
        context.pending.assetBrowserIntents = std::move(result.intents);
        return Result<void>::Ok();
    }
    case EditorPaneKind::OutputLog: {
        if (!context.pending.outputLog.has_value()) {
            return InvalidState("Ready Output Log has no product projection");
        }
        DUCT_TRY_ASSIGN(auto result,
                        DrawEditorOutputLog(canvas, context.frame.Context(),
                                            {.rect = paneFrame.contentRect,
                                             .model = context.pending.outputLog->Model(),
                                             .fonts = {.body = context.typography.body,
                                                       .annotation = context.typography.annotation},
                                             .style = BuildWorkTrayStyle(context.palette),
                                             .availability = availability,
                                             .input = context.input,
                                             .uiScale = context.uiScale,
                                             .interactionEnabled = context.interactionEnabled}));
        context.pending.outputLogIntents = std::move(result.intents);
        return Result<void>::Ok();
    }
    case EditorPaneKind::Console: {
        if (!context.state.consoleVisualReview.has_value()) {
            return InvalidState("Ready Console has no visual-review state");
        }
        auto transcript = context.state.consoleVisualReview->BuildTranscriptModel();
        DUCT_TRY_ASSIGN(
            auto result,
            DrawEditorConsole(canvas, context.frame.Context(),
                              {.rect = paneFrame.contentRect,
                               .model = context.state.consoleVisualReview->Model(transcript),
                               .fonts = {.body = context.typography.body,
                                         .annotation = context.typography.annotation},
                               .style = BuildWorkTrayStyle(context.palette),
                               .availability = availability,
                               .input = context.input,
                               .uiScale = context.uiScale,
                               .interactionEnabled = context.interactionEnabled}));
        context.pending.consoleIntents = std::move(result.intents);
        return Result<void>::Ok();
    }
    default:
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Scene dock host received a pane from another workspace",
                                 ErrorSubsystem::Editor);
    }
}

[[nodiscard]] auto DrawDockedScene(const dgui::DguiRect& hostRect, SceneDrawContext& context)
    -> Result<void> {
    const dgui::DguiVec2 authoredExtent{.x = std::max(hostRect.Width() / context.uiScale, 1440.0F),
                                        .y = std::max(hostRect.Height() / context.uiScale, 780.0F)};
    DUCT_TRY(context.docking.EnsurePreset(authoredExtent));
    DUCT_TRY_ASSIGN(const float collapsedHeight,
                    CollapsedDockTabHeight(context.style, context.typography, context.uiScale));
    DUCT_TRY(context.docking.SynchronizeWorkTrayOpen(
        context.state.workTrayOpen, collapsedHeight / context.uiScale, context.uiScale));
    if (!context.docking.State().topology.has_value()) {
        return InvalidState("Scene dock topology was not initialized");
    }
    const auto inputTopology = *context.docking.State().topology;
    DUCT_TRY_ASSIGN(auto dockModel,
                    BuildEditorWorkspaceDockModel({
                        .catalog = &context.docking.Catalog(),
                        .topology = &inputTopology,
                        .panes = context.docking.PaneState().panes,
                        .workspaceKind = EditorWorkspaceKind::Scene,
                        .uiScale = context.uiScale,
                        .hostExtent = {.x = hostRect.Width(), .y = hostRect.Height()},
                        .collapsedWorkTrayExtent = collapsedHeight / context.uiScale,
                        .workTrayOpen = context.state.workTrayOpen,
                    }));
    DUCT_TRY(dgui::SetCursorScreenPosition(context.frame.Context(), hostRect.min));
    DUCT_TRY_ASSIGN(auto host, context.docking.Runtime().BeginHost(
                                   context.frame.Context(),
                                   {.id = kSceneDockHost,
                                    .stableId = kSceneDockHostStableId,
                                    .size = {.x = hostRect.Width(), .y = hostRect.Height()},
                                    .topology = dockModel,
                                    .tabFont = context.typography.body,
                                    .topologyRevision = context.docking.State().topologyRevision,
                                    .initializeNativeTopology = true,
                                    .captureTopology = true}));

    for (const auto paneRef : context.docking.Panes()) {
        const auto& pane = paneRef.get();
        DUCT_TRY_ASSIGN(auto definitionRef, context.docking.Catalog().Definition(pane.kind));
        const auto& definition = definitionRef.get();
        const auto topologyPane =
            std::ranges::find(dockModel.panes, pane.dockPane, &dgui::DguiDockPaneTopology::id);
        const std::optional<dgui::DguiDockSemanticNodeId> semanticNode =
            topologyPane == dockModel.panes.end() ? std::nullopt : topologyPane->semanticNode;
        const std::string stableWindowId =
            definition.stableName + "." + std::to_string(pane.dockPane.Value());
        DUCT_TRY_ASSIGN(auto paneScope,
                        context.docking.Runtime().BeginPane(
                            context.frame.Context(),
                            {.host = kSceneDockHost,
                             .id = pane.dockPane,
                             .semanticNode = semanticNode,
                             .title = definition.title,
                             .stableWindowId = stableWindowId,
                             .iconRole = definition.icon,
                             .scrollOwner = OwnsPaneContentScrolling(pane.kind)
                                                ? dgui::DguiDockPaneScrollOwner::PaneContent
                                                : dgui::DguiDockPaneScrollOwner::NativeWindow,
                             .iconOnlyWhenDocked = pane.kind == EditorPaneKind::Toolbox &&
                                                   !context.state.sceneControls.contextDeckOpen,
                             .floatingCloseButton = definition.canClose}));
        const bool collapsedWorkTray = semanticNode == std::optional{scene_preset_nodes::Bottom} &&
                                       !context.state.workTrayOpen;
        if (collapsedWorkTray && paneScope.FrameResult().tabPressed && context.interactionEnabled) {
            context.pending.requestedWorkTrayOpen = true;
            context.pending.requestedWorkTrayTab = pane.dockPane;
        }
        if (paneScope.FrameResult().presentation == dgui::DguiDockPanePresentationState::Ready &&
            !collapsedWorkTray) {
            DUCT_TRY_ASSIGN(auto paneCanvas, dgui::DguiCanvas::Create(context.frame));
            DUCT_TRY_ASSIGN(
                auto paneForeground,
                dgui::DguiCanvas::Create(context.frame, dgui::DguiCanvasLayer::Foreground));
            DUCT_TRY(
                DrawScenePane(paneCanvas, paneForeground, pane, paneScope.FrameResult(), context));
        }
        DUCT_TRY_ASSIGN(auto paneResult, paneScope.End());
        if (paneResult.closeRequested) {
            context.pending.closeRequested = pane.id;
        }
    }

    const auto bottom = std::ranges::find(inputTopology.nodes, scene_preset_nodes::Bottom,
                                          &dgui::DguiDockSemanticNode::id);
    if (bottom != inputTopology.nodes.end()) {
        DUCT_TRY_ASSIGN(auto accessory, context.docking.Runtime().SubmitTabWellAccessory(
                                            context.frame.Context(),
                                            {.host = kSceneDockHost,
                                             .semanticNode = scene_preset_nodes::Bottom,
                                             .id = {.value = "editor.scene.work_tray.toggle"},
                                             .width = 22.0F * context.uiScale,
                                             .rightInset = 3.0F * context.uiScale,
                                             .disabled = !context.interactionEnabled}));
        if (accessory.visible) {
            DUCT_TRY_ASSIGN(
                auto accessoryCanvas,
                dgui::DguiCanvas::Create(context.frame, dgui::DguiCanvasLayer::Foreground));
            if (accessory.interaction.hovered) {
                DUCT_TRY(accessoryCanvas.AddRectFilled(
                    accessory.accessoryRect.min, accessory.accessoryRect.max,
                    context.palette.raisedHover, 1.5F * context.uiScale));
            }
            const float centerX =
                (accessory.accessoryRect.min.x + accessory.accessoryRect.max.x) * 0.5F;
            const float centerY =
                (accessory.accessoryRect.min.y + accessory.accessoryRect.max.y) * 0.5F;
            const float tipY =
                centerY + (context.state.workTrayOpen ? 2.5F : -2.5F) * context.uiScale;
            const float edgeY =
                centerY + (context.state.workTrayOpen ? -2.5F : 2.5F) * context.uiScale;
            const auto color =
                accessory.interaction.hovered ? context.palette.text : context.palette.textMuted;
            DUCT_TRY(accessoryCanvas.AddLine({centerX - 4.0F * context.uiScale, edgeY},
                                             {centerX, tipY}, color, 1.5F * context.uiScale));
            DUCT_TRY(accessoryCanvas.AddLine({centerX, tipY},
                                             {centerX + 4.0F * context.uiScale, edgeY}, color,
                                             1.5F * context.uiScale));
        }
        if (accessory.interaction.pressed && context.interactionEnabled) {
            context.pending.requestedWorkTrayOpen = !context.state.workTrayOpen;
        }
    }
    DUCT_TRY(host.End());

    DUCT_TRY_ASSIGN(auto observed, context.docking.Runtime().Topology(kSceneDockHost));
    if (context.pending.requestedWorkTrayTab.has_value()) {
        const auto observedBottom = std::ranges::find(observed.nodes, scene_preset_nodes::Bottom,
                                                      &dgui::DguiDockSemanticNode::id);
        auto* leaf = observedBottom == observed.nodes.end()
                         ? nullptr
                         : std::get_if<dgui::DguiDockLeafNode>(&observedBottom->content);
        if (leaf == nullptr ||
            std::ranges::find(leaf->tabs, *context.pending.requestedWorkTrayTab) ==
                leaf->tabs.end()) {
            return InvalidState("Collapsed Work Tray click did not target one of its tabs");
        }
        leaf->activeTab = *context.pending.requestedWorkTrayTab;
    }
    context.pending.observedTopology = std::move(observed);
    DUCT_TRY_ASSIGN(auto events, context.docking.Runtime().ConsumeTopologyEvents(kSceneDockHost));
    static_cast<void>(events);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawProductStatusBar(dgui::DguiCanvas& canvas, const dgui::DguiRect& rect,
                                        const EditorProductFrameView& frame,
                                        EditorWorkspacePage activePage,
                                        const EditorProductTypography& typography,
                                        const ProductPalette& palette, float uiScale)
    -> Result<void> {
    const std::string selected =
        std::to_string(frame.selectedEntities.size()) +
        (frame.selectedEntities.size() == 1 ? " Object Selected" : " Objects Selected");
    const std::string tool = "Tool: " + std::string(frame.activeToolName);
    std::string workspace = "Workspace: Scene";
    switch (activePage) {
    case EditorWorkspacePage::Scene:
        break;
    case EditorWorkspacePage::Materials:
        workspace = "Workspace: Materials";
        break;
    case EditorWorkspacePage::Animation:
        workspace = "Workspace: Animation";
        break;
    case EditorWorkspacePage::Profiler:
        workspace = "Workspace: Profiler";
        break;
    }
    const std::array left{
        EditorStatusBarSegmentModel{.stableId = "status.selection",
                                    .label = selected,
                                    .tone = EditorStatusBarTextTone::Secondary},
        EditorStatusBarSegmentModel{
            .stableId = "status.tool", .label = tool, .tone = EditorStatusBarTextTone::Muted},
    };
    const std::array right{
        EditorStatusBarSegmentModel{.stableId = "status.document",
                                    .label = frame.activeDocumentName,
                                    .tone = EditorStatusBarTextTone::Standard},
        EditorStatusBarSegmentModel{.stableId = "status.workspace",
                                    .label = workspace,
                                    .tone = EditorStatusBarTextTone::Muted},
    };
    const bool previewReady =
        frame.viewportDiagnostic == EditorViewportPreviewDiagnosticState::Ready;
    const std::string_view readiness =
        previewReady
            ? std::string_view{"Editor Ready"}
            : (frame.viewportDiagnosticMessage.empty() ? std::string_view{"Viewport unavailable"}
                                                       : frame.viewportDiagnosticMessage);
    return DrawEditorStatusBar(
        canvas, {.layout = {.rect = rect, .topBorderY = std::floor(rect.min.y)},
                 .model = {.leftSegments = left,
                           .rightSegments = right,
                           .readinessLabel = readiness,
                           .readinessTone = previewReady ? EditorStatusBarReadinessTone::Ready
                                                         : EditorStatusBarReadinessTone::Error},
                 .fonts = {.body = typography.body, .annotation = typography.annotation},
                 .style = BuildStatusBarStyle(palette),
                 .uiScale = uiScale});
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
    ProductDocking docking;
    std::optional<EditorProjectContentCatalog> assetCatalog{};
    std::string assetUnavailableReason{};
    EditorPaneServiceProjection paneServices{};
    EditorInspectorIntentDispatcher inspectorDispatcher{};
    std::optional<PendingProductFrame> pending{};

    Impl(ProductDocking dockingValue, std::optional<EditorProjectContentCatalog> assetCatalogValue,
         std::string assetUnavailableReasonValue, EditorPaneServiceProjection paneServicesValue)
        : docking(std::move(dockingValue)), assetCatalog(std::move(assetCatalogValue)),
          assetUnavailableReason(std::move(assetUnavailableReasonValue)),
          paneServices(std::move(paneServicesValue)) {}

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
        DUCT_TRY_ASSIGN(auto controls, ProjectEditorSceneControls(desc.frame, state.sceneControls));
        DUCT_TRY_ASSIGN(auto hierarchy,
                        EditorHierarchyProjection::Project({.sceneWorld = desc.engine->sceneWorld,
                                                            .frame = desc.frame,
                                                            .uiState = &state.hierarchy,
                                                            .capabilities = {}}));
        next.hierarchy.emplace(std::move(hierarchy));
        DUCT_TRY_ASSIGN(auto inspector,
                        EditorInspectorProjection::Project({.sceneWorld = desc.engine->sceneWorld,
                                                            .reflection = desc.domain->Reflection(),
                                                            .frame = desc.frame,
                                                            .uiState = &state.inspector}));
        next.inspector.emplace(std::move(inspector));
        if (assetCatalog.has_value()) {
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
    auto validScale = ui_runtime::ResolveUiUserScaleMultiplier(desc.initialUiScale);
    if (validScale.IsErr()) {
        return Result<EditorProductSurface>::Err(std::move(validScale).TakeError());
    }
    DUCT_TRY_ASSIGN(auto document, BuildDefaultProductDocument());
    DUCT_TRY_ASSIGN(
        auto docking,
        ProductDocking::Create(std::move(document), desc.consoleVisualReview
                                                        ? std::optional{EditorPaneKind::Console}
                                                        : std::nullopt));

    std::optional<EditorProjectContentCatalog> assetCatalog;
    std::string assetReason;
    if (desc.project == nullptr) {
        assetReason = "Asset Browser requires an open project.";
    } else {
        auto scanned = EditorProjectContentCatalog::Scan(*desc.project);
        if (scanned.IsErr()) {
            assetReason = "Asset Browser scan failed: " + std::string(scanned.GetError().Message());
        } else {
            assetCatalog.emplace(std::move(scanned).Unwrap());
        }
    }
    DUCT_TRY_ASSIGN(auto services, EditorPaneServiceProjection::Project(
                                       {.assetBrowserReady = assetCatalog.has_value(),
                                        .assetBrowserUnavailableReason = assetReason,
                                        .outputLogReady = true}));
    auto impl = std::make_unique<Impl>(std::move(docking), std::move(assetCatalog),
                                       std::move(assetReason), std::move(services));
    impl->state.uiScale = desc.initialUiScale;
    if (desc.consoleVisualReview) {
        DUCT_TRY_ASSIGN(auto review, EditorConsoleVisualReview::Create());
        impl->state.consoleVisualReview.emplace(std::move(review));
    }
    return Result<EditorProductSurface>::Ok(EditorProductSurface{std::move(impl)});
}

auto EditorProductSurface::PaneFrameInputs() const
    -> Result<std::vector<EditorProductPaneFrameInput>> {
    if (!impl_) {
        return Result<std::vector<EditorProductPaneFrameInput>>::Err(
            ErrorCode::NotInitialized, "Editor product surface is not initialized",
            ErrorSubsystem::Editor);
    }
    std::vector<EditorProductPaneFrameInput> inputs;
    const auto panes = impl_->docking.Panes();
    inputs.reserve(panes.size());
    for (const auto paneRef : panes) {
        const auto& pane = paneRef.get();
        if (pane.kind == EditorPaneKind::Console && impl_->state.consoleVisualReview.has_value()) {
            inputs.push_back({.uiKey = EditorUiKey{pane.id.Value()},
                              .pane = pane.id,
                              .kind = pane.kind,
                              .availability = EditorProductPaneAvailability::Ready});
            continue;
        }
        DUCT_TRY_ASSIGN(auto input,
                        impl_->paneServices.FrameInput(EditorUiKey{pane.id.Value()}, pane.id,
                                                       EditorWorkspaceKind::Scene, pane.kind));
        inputs.push_back(std::move(input));
    }
    return Result<std::vector<EditorProductPaneFrameInput>>::Ok(std::move(inputs));
}

auto EditorProductSurface::Draw(const EditorProductSurfaceDrawDesc& desc) -> Result<void> {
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
        desc.engine->sceneWorld == nullptr || desc.domain == nullptr || desc.chrome == nullptr ||
        desc.dguiFrame == nullptr || desc.style == nullptr || desc.frame.frameSerial == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor product surface requires live frame dependencies",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto logicalSize, desc.engine->window->GetLogicalSize());
    const float width = static_cast<float>(logicalSize.first);
    const float height = static_cast<float>(logicalSize.second);
    const float uiScale = desc.style->scale.userScale;
    if (!std::isfinite(uiScale) || uiScale <= 0.0F || uiScale > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor product surface requires a valid user scale projection",
                                 ErrorSubsystem::Editor);
    }
    const auto& typography = desc.style->typography;
    DUCT_TRY_ASSIGN(auto layout, BuildProductLayout(width, height, uiScale));
    DUCT_TRY_ASSIGN(auto palette, BuildProductPalette(*desc.style));
    DUCT_TRY_ASSIGN(auto frameData, impl_->BuildPendingFrame(desc));
    auto next = std::move(frameData.first);
    auto controls = std::move(frameData.second);
    DUCT_TRY_ASSIGN(auto input, dgui::QueryInputState(desc.dguiFrame->Context()));
    const auto chromeGeometry = BuildChromeGeometry(width, uiScale);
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
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Primary Editor product surface is not visible",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto canvas, dgui::DguiCanvas::Create(*desc.dguiFrame));
    DUCT_TRY(canvas.AddRectFilled({0.0F, 0.0F}, {width, height}, palette.chrome));
    DUCT_TRY_ASSIGN(auto chromeInteractions,
                    ResolveChromeInteractions(canvas, chromeGeometry, desc.interactionEnabled));
    DUCT_TRY_ASSIGN(const bool maximized, desc.engine->window->IsMaximized());
    std::string documentLabel{desc.frame.activeDocumentName};
    if (desc.frame.activeDocumentDirty) {
        documentLabel += "  *";
    }
    const std::string_view projectLabel =
        desc.engine->project != nullptr && !desc.engine->project->name.empty()
            ? std::string_view{desc.engine->project->name}
            : std::string_view{"No Project"};
    DUCT_TRY_ASSIGN(next.windowAction,
                    DrawProductChrome(canvas, chromeGeometry, chromeInteractions, palette,
                                      typography, documentLabel, projectLabel, maximized, uiScale));

    DUCT_TRY_ASSIGN(
        auto global,
        DrawEditorGlobalToolbar(
            *desc.dguiFrame, canvas,
            {.rect = layout.globalToolbar,
             .model = {.activePage = impl_->state.activePage,
                       .buildConfiguration = impl_->state.buildConfiguration,
                       .uiScale = impl_->state.uiScale,
                       .debugSessionActive = false,
                       .saveDocumentAvailable = desc.domain->DocumentController().CanSaveSceneNow(),
                       .undoAvailable = desc.domain->EditContext().commandStack.CanUndo(),
                       .redoAvailable = desc.domain->EditContext().commandStack.CanRedo()},
             .fonts = {.label = typography.panelTitle, .body = typography.body},
             .style = {.background = palette.panel,
                       .raisedHover = palette.raisedHover,
                       .inset = palette.inset,
                       .border = palette.border,
                       .text = palette.text,
                       .secondary = palette.textSecondary,
                       .accent = palette.accent,
                       .surfaceSelected = palette.surfaceSelected,
                       .success = palette.success,
                       .error = palette.error},
             .uiScale = uiScale,
             .interactionEnabled = desc.interactionEnabled}));
    next.globalIntents = std::move(global.intents);
    DUCT_TRY(canvas.AddRectFilled(layout.workspaceBackground.min, layout.workspaceBackground.max,
                                  palette.canvas));

    if (impl_->state.activePage == EditorWorkspacePage::Scene) {
        DUCT_TRY_ASSIGN(auto contextResult, DrawEditorSceneContextToolbar(
                                                canvas, desc.dguiFrame->Context(),
                                                {.rect = layout.contextToolbar,
                                                 .model = controls.contextToolbar,
                                                 .fonts = {.body = typography.body,
                                                           .annotation = typography.annotation},
                                                 .style = BuildContextToolbarStyle(palette),
                                                 .uiScale = uiScale,
                                                 .interactionEnabled = desc.interactionEnabled}));
        next.contextIntents = std::move(contextResult.intents);
        SceneDrawContext sceneContext{
            .engine = *desc.engine,
            .domain = *desc.domain,
            .frame = *desc.dguiFrame,
            .style = *desc.style,
            .typography = typography,
            .palette = palette,
            .services = impl_->paneServices,
            .docking = impl_->docking,
            .state = impl_->state,
            .controls = std::move(controls),
            .pending = next,
            .input = input,
            .uiScale = uiScale,
            .interactionEnabled = desc.interactionEnabled,
        };
        DUCT_TRY(DrawDockedScene(layout.dockHost, sceneContext));
    } else {
        DUCT_TRY(DrawUnavailablePageContext(canvas, layout.contextToolbar, impl_->state.activePage,
                                            typography, palette, uiScale));
        DUCT_TRY_ASSIGN(auto reason, UnavailablePageReason(impl_->state.activePage));
        DUCT_TRY(DrawUnavailable(canvas, layout.dockHost, reason, typography, palette, uiScale));
    }
    DUCT_TRY(DrawProductStatusBar(canvas, layout.statusBar, desc.frame, impl_->state.activePage,
                                  typography, palette, uiScale));
    DUCT_TRY(canvas.AddRect({0.5F, 0.5F}, {width - 0.5F, height - 0.5F},
                            WithAlpha(palette.border, 180), maximized ? 0.0F : 8.0F * uiScale,
                            0.5F * uiScale));
    DUCT_TRY(root.End());
    impl_->pending.emplace(std::move(next));
    return Result<void>::Ok();
}

auto EditorProductSurface::Commit(const EditorProductSurfaceCommitDesc& desc) -> Result<void> {
    if (!impl_ || !impl_->pending.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor product surface has no frame to commit",
                                 ErrorSubsystem::Editor);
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
            auto validScale = ui_runtime::ResolveUiUserScaleMultiplier(scale->scale);
            if (validScale.IsErr()) {
                return Result<void>::Err(std::move(validScale).TakeError());
            }
            desc.settings->SetUiScale(scale->scale);
            next.uiScale = scale->scale;
        }
    }

    DUCT_TRY(DispatchEditorSceneContextToolbarIntents(pending.contextIntents));
    DUCT_TRY(DispatchEditorToolboxIntents(next.sceneControls, pending.toolboxIntents,
                                          desc.domain->Tools()));
    DUCT_TRY(DispatchEditorSceneViewportIntents(next.viewport, pending.viewportIntents, {}));
    if (!pending.hierarchyIntents.empty()) {
        if (!pending.hierarchy.has_value()) {
            return InvalidState("Hierarchy intents lost their owning projection");
        }
        DUCT_TRY(DispatchEditorHierarchyIntents(next.hierarchy, *pending.hierarchy,
                                                pending.hierarchyIntents, *desc.engine->sceneWorld,
                                                desc.domain->EditContext()));
    }
    if (!pending.inspectorIntents.empty()) {
        if (!pending.inspector.has_value()) {
            return InvalidState("Inspector intents lost their owning projection");
        }
        DUCT_TRY(impl_->inspectorDispatcher.Dispatch(
            next.inspector, *pending.inspector, pending.inspectorIntents, *desc.engine->sceneWorld,
            *desc.domain->Reflection(), desc.domain->EditContext()));
    }
    if (!pending.assetBrowserIntents.empty()) {
        if (!pending.assetBrowser.has_value()) {
            return InvalidState("Asset Browser intents lost their owning projection");
        }
        DUCT_TRY(DispatchEditorAssetBrowserIntents(next.assetBrowser, *pending.assetBrowser,
                                                   pending.assetBrowserIntents,
                                                   pending.assetBrowser->Capabilities()));
    }
    if (!pending.outputLogIntents.empty()) {
        if (!pending.outputLog.has_value()) {
            return InvalidState("Output Log intents lost their owning projection");
        }
        DUCT_TRY(DispatchEditorOutputLogIntents(next.outputLog, *pending.outputLog,
                                                pending.outputLogIntents));
    }
    if (!pending.consoleIntents.empty()) {
        if (!next.consoleVisualReview.has_value()) {
            return InvalidState("Console intents have no visual-review owner");
        }
        DUCT_TRY(next.consoleVisualReview->Apply(pending.consoleIntents));
    }
    if (pending.requestedWorkTrayOpen.has_value()) {
        next.workTrayOpen = *pending.requestedWorkTrayOpen;
    }
    if (pending.observedTopology.has_value()) {
        DUCT_TRY(impl_->docking.ObserveTopology(*pending.observedTopology));
        if (pending.closeRequested.has_value()) {
            DUCT_TRY(impl_->docking.ClosePane(*pending.closeRequested, *pending.observedTopology));
        }
    } else if (pending.closeRequested.has_value()) {
        return InvalidState("Pane close request has no observed Scene topology");
    }
    // Apply the semantic fold after consuming the native topology observed by this frame.
    // Otherwise the stale observation overwrites the just-computed toolbox extent and the next
    // click can restore an invalid split, which was the Context Deck collapse/expand crash path.
    DUCT_TRY(impl_->docking.SetToolboxExpanded(next.sceneControls.contextDeckOpen));

    Result<void> windowAction = Result<void>::Ok();
    switch (pending.windowAction) {
    case ProductWindowAction::None:
        break;
    case ProductWindowAction::Minimize:
        windowAction = desc.chrome->Minimize(*desc.engine->window);
        break;
    case ProductWindowAction::MaximizeOrRestore:
        windowAction = desc.chrome->MaximizeOrRestore(*desc.engine->window);
        break;
    case ProductWindowAction::Close:
        windowAction = desc.chrome->RequestClose(*desc.engine->window);
        break;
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

auto EditorProductSurface::UiScale() const -> Result<ui_runtime::UiUserScale> {
    if (!impl_) {
        return Result<ui_runtime::UiUserScale>::Err(ErrorCode::NotInitialized,
                                                    "Editor product surface is not initialized",
                                                    ErrorSubsystem::Editor);
    }
    return Result<ui_runtime::UiUserScale>::Ok(impl_->state.uiScale);
}

auto EditorProductSurface::CaptureLayout() const -> Result<EditorWorkspaceLayoutBundle> {
    if (!impl_ || impl_->pending.has_value()) {
        return Result<EditorWorkspaceLayoutBundle>::Err(
            ErrorCode::InvalidState,
            "Editor product layout capture requires an initialized idle surface",
            ErrorSubsystem::Editor);
    }
    return impl_->docking.CaptureLayout();
}

auto EditorProductSurface::RestoreLayout(const EditorWorkspaceLayoutBundle& bundle)
    -> Result<void> {
    if (!impl_ || impl_->pending.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor product layout restore requires an idle surface",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto plan, PrepareEditorWorkspaceLayoutRestore(bundle));
    DUCT_TRY(ValidateFirstBatchProductDocument(plan.product));
    DUCT_TRY_ASSIGN(auto nextDocking, ProductDocking::Create(plan.product));
    DUCT_TRY(nextDocking.RestoreNativeLayout(plan));
    DUCT_TRY_ASSIGN(auto toolbox, nextDocking.Pane(EditorPaneKind::Toolbox));
    impl_->state.sceneControls.contextDeckOpen = toolbox.get().toolboxContextDeckExpanded;
    impl_->docking = std::move(nextDocking);
    for (const auto& diagnostic : plan.diagnostics) {
        DUCT_LOG_WARN(kLogCategory, "%s", diagnostic.c_str());
    }
    return Result<void>::Ok();
}

auto EditorProductSurface::SaveLayout(const std::filesystem::path& path) const -> Result<void> {
    if (path.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Editor product layout save path is empty",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto bundle, CaptureLayout());
    return SaveEditorWorkspaceLayoutAtomic(bundle, path);
}

} // namespace duct::editor
