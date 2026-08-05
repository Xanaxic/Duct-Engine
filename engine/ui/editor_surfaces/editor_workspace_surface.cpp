#include "engine/ui/editor_surfaces/editor_workspace_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/editor_surfaces/editor_work_tray_layout.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>

namespace duct::editor {

namespace {

struct EditorWorkspaceResolvedGeometry {
    EditorWorkspaceLayout logical{};
    EditorWorkTrayLayout workTray{};
    std::array<EditorWorkspaceShellDivider, 4> shellDividers{};
    std::size_t shellDividerCount = 0;
    std::optional<dgui::DguiRect> sceneRightStack{};
};

[[nodiscard]] auto ToOutputRect(const EditorWorkspaceRect& rect, float uiScale) noexcept
    -> dgui::DguiRect {
    return {.min = {.x = rect.x * uiScale, .y = rect.y * uiScale},
            .max = {.x = (rect.x + rect.width) * uiScale, .y = (rect.y + rect.height) * uiScale}};
}

[[nodiscard]] auto SceneContextDeckOpen(const EditorWorkspacePageContent& content) noexcept
    -> bool {
    if (const auto* scene = std::get_if<EditorWorkspaceScenePage>(&content)) {
        return scene->model.contextDeckOpen;
    }
    return false;
}

[[nodiscard]] auto ResolveGeometry(const EditorWorkspaceSurfaceDesc& desc)
    -> Result<EditorWorkspaceResolvedGeometry> {
    if (!std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F ||
        !std::isfinite(desc.metrics.viewportCellGap) || desc.metrics.viewportCellGap < 0.0F ||
        !std::isfinite(desc.metrics.sceneRightStackRounding) ||
        desc.metrics.sceneRightStackRounding < 0.0F) {
        return Result<EditorWorkspaceResolvedGeometry>::Err(
            ErrorCode::InvalidData,
            "Editor Workspace Surface requires finite non-negative metrics and a positive scale",
            ErrorSubsystem::Editor);
    }

    const EditorWorkspacePage page = EditorWorkspacePageOf(desc.page);
    DUCT_TRY_ASSIGN(auto logical,
                    ResolveEditorWorkspaceLayout(desc.layout, page, SceneContextDeckOpen(desc.page),
                                                 desc.metrics.viewportCellGap));
    DUCT_TRY_ASSIGN(auto workTray,
                    ComputeEditorWorkTrayLayout(
                        {.viewport = ToOutputRect(logical.viewport, desc.uiScale),
                         .strip = ToOutputRect(logical.workTray, desc.uiScale),
                         .preferredDrawerHeight = desc.workTray.model.tray.preferredDrawerHeight,
                         .uiScale = desc.uiScale,
                         .open = desc.workTray.model.tray.open}));

    EditorWorkspaceResolvedGeometry geometry{
        .logical = logical,
        .workTray = workTray,
    };
    const float workspaceTop = logical.toolRail.y;
    const float workspaceBottom = logical.toolRail.y + logical.toolRail.height;
    const auto addVerticalDivider = [&](float logicalX) {
        geometry.shellDividers[geometry.shellDividerCount++] = {
            .orientation = EditorWorkspaceShellDividerOrientation::Vertical,
            .position = logicalX * desc.uiScale,
            .start = workspaceTop * desc.uiScale,
            .end = workspaceBottom * desc.uiScale,
        };
    };
    addVerticalDivider(logical.toolRail.x + logical.toolRail.width + 1.0F);
    if (logical.contextDeck.width > 0.0F) {
        addVerticalDivider(logical.contextDeck.x + logical.contextDeck.width + 1.0F);
    }
    addVerticalDivider(logical.viewport.x + logical.viewport.width + 1.0F);
    geometry.shellDividers[geometry.shellDividerCount++] = {
        .orientation = EditorWorkspaceShellDividerOrientation::Horizontal,
        .position = (logical.sidePanelSplitter.y + 1.0F) * desc.uiScale,
        .start = logical.sidePanelSplitter.x * desc.uiScale,
        .end = (logical.sidePanelSplitter.x + logical.sidePanelSplitter.width) * desc.uiScale,
    };

    if (page == EditorWorkspacePage::Scene) {
        geometry.sceneRightStack =
            ToOutputRect({.x = logical.primarySidePanel.x,
                          .y = logical.primarySidePanel.y,
                          .width = logical.primarySidePanel.width,
                          .height = logical.secondarySidePanel.y +
                                    logical.secondarySidePanel.height - logical.primarySidePanel.y},
                         desc.uiScale);
    }
    return Result<EditorWorkspaceResolvedGeometry>::Ok(std::move(geometry));
}

[[nodiscard]] auto BuildShellDesc(const EditorWorkspaceSurfaceDesc& desc,
                                  const EditorWorkspaceResolvedGeometry& geometry)
    -> EditorWorkspaceShellDesc {
    return {
        .layout = {.workspaceBackground =
                       ToOutputRect(geometry.logical.workspaceBackground, desc.uiScale),
                   .sceneRightStack = geometry.sceneRightStack,
                   .structuralDividers = std::span<const EditorWorkspaceShellDivider>(
                       geometry.shellDividers.data(), geometry.shellDividerCount),
                   .sceneRightStackRounding = desc.metrics.sceneRightStackRounding * desc.uiScale},
        .style = desc.shellStyle,
    };
}

[[nodiscard]] auto BuildSceneDesc(const EditorWorkspaceSurfaceDesc& desc,
                                  const EditorWorkspaceResolvedGeometry& geometry,
                                  const EditorWorkspaceScenePage& page)
    -> EditorSceneWorkspaceDesc {
    const float occludedBottom =
        geometry.workTray.open
            ? geometry.workTray.drawer.min.y
            : (geometry.logical.viewport.y + geometry.logical.viewport.height) * desc.uiScale;
    EditorSceneViewportLayout viewport{
        .viewport = ToOutputRect(geometry.logical.viewport, desc.uiScale),
        .occludedBottom = occludedBottom,
    };
    for (std::size_t index = 0; index < viewport.cells.size(); ++index) {
        viewport.cells[index] = ToOutputRect(geometry.logical.viewportCells[index], desc.uiScale);
    }
    return {
        .layout = {.contextToolbar = ToOutputRect(geometry.logical.contextToolbar, desc.uiScale),
                   .toolRail = ToOutputRect(geometry.logical.toolRail, desc.uiScale),
                   .contextDeck = ToOutputRect(geometry.logical.contextDeck, desc.uiScale),
                   .viewport = viewport,
                   .hierarchy = ToOutputRect(geometry.logical.primarySidePanel, desc.uiScale),
                   .inspector = ToOutputRect(geometry.logical.secondarySidePanel, desc.uiScale),
                   .contextDeckHeaderHeight =
                       geometry.logical.viewportToolbar.height * desc.uiScale},
        .model = page.model,
        .fonts = page.fonts,
        .style = page.style,
        .input = desc.input,
        .uiScale = desc.uiScale,
        .interactionEnabled = desc.interactionEnabled,
    };
}

[[nodiscard]] auto BuildMaterialDesc(const EditorWorkspaceSurfaceDesc& desc,
                                     const EditorWorkspaceResolvedGeometry& geometry,
                                     const EditorWorkspaceMaterialPage& page)
    -> EditorMaterialWorkspaceDesc {
    return {
        .layout = {.contextToolbar = ToOutputRect(geometry.logical.contextToolbar, desc.uiScale),
                   .toolRail = ToOutputRect(geometry.logical.toolRail, desc.uiScale),
                   .contextDeck = ToOutputRect(geometry.logical.contextDeck, desc.uiScale),
                   .viewport = ToOutputRect(geometry.logical.viewport, desc.uiScale),
                   .viewportToolbar = ToOutputRect(geometry.logical.viewportToolbar, desc.uiScale),
                   .parameters = ToOutputRect(geometry.logical.primarySidePanel, desc.uiScale),
                   .inspector = ToOutputRect(geometry.logical.secondarySidePanel, desc.uiScale)},
        .model = page.model,
        .fonts = page.fonts,
        .style = page.style,
        .uiScale = desc.uiScale,
        .interactionEnabled = desc.interactionEnabled,
    };
}

[[nodiscard]] auto BuildAnimationDesc(const EditorWorkspaceSurfaceDesc& desc,
                                      const EditorWorkspaceResolvedGeometry& geometry,
                                      const EditorWorkspaceAnimationPage& page)
    -> EditorAnimationWorkspaceDesc {
    return {
        .layout = {.contextToolbar = ToOutputRect(geometry.logical.contextToolbar, desc.uiScale),
                   .toolRail = ToOutputRect(geometry.logical.toolRail, desc.uiScale),
                   .contextDeck = ToOutputRect(geometry.logical.contextDeck, desc.uiScale),
                   .viewport = ToOutputRect(geometry.logical.viewport, desc.uiScale),
                   .viewportToolbar = ToOutputRect(geometry.logical.viewportToolbar, desc.uiScale),
                   .tracks = ToOutputRect(geometry.logical.primarySidePanel, desc.uiScale),
                   .inspector = ToOutputRect(geometry.logical.secondarySidePanel, desc.uiScale)},
        .model = page.model,
        .fonts = page.fonts,
        .style = page.style,
        .uiScale = desc.uiScale,
        .interactionEnabled = desc.interactionEnabled,
    };
}

[[nodiscard]] auto BuildProfilerDesc(const EditorWorkspaceSurfaceDesc& desc,
                                     const EditorWorkspaceResolvedGeometry& geometry,
                                     const EditorWorkspaceProfilerPage& page)
    -> EditorProfilerWorkspaceDesc {
    return {
        .layout = {.contextToolbar = ToOutputRect(geometry.logical.contextToolbar, desc.uiScale),
                   .toolRail = ToOutputRect(geometry.logical.toolRail, desc.uiScale),
                   .contextDeck = ToOutputRect(geometry.logical.contextDeck, desc.uiScale),
                   .viewport = ToOutputRect(geometry.logical.viewport, desc.uiScale),
                   .viewportToolbar = ToOutputRect(geometry.logical.viewportToolbar, desc.uiScale),
                   .hotspots = ToOutputRect(geometry.logical.primarySidePanel, desc.uiScale),
                   .inspector = ToOutputRect(geometry.logical.secondarySidePanel, desc.uiScale)},
        .model = page.model,
        .fonts = page.fonts,
        .style = page.style,
        .uiScale = desc.uiScale,
        .interactionEnabled = desc.interactionEnabled,
    };
}

template <typename ChildIntent>
void AppendIntents(EditorWorkspaceSurfaceResult& result, std::vector<ChildIntent>& intents) {
    for (ChildIntent& intent : intents) {
        result.intents.emplace_back(std::move(intent));
    }
}

} // namespace

auto EditorWorkspacePageOf(const EditorWorkspacePageContent& content) noexcept
    -> EditorWorkspacePage {
    return std::visit(
        []<typename Page>(const Page&) noexcept {
            if constexpr (std::is_same_v<Page, EditorWorkspaceScenePage>) {
                return EditorWorkspacePage::Scene;
            } else if constexpr (std::is_same_v<Page, EditorWorkspaceMaterialPage>) {
                return EditorWorkspacePage::Materials;
            } else if constexpr (std::is_same_v<Page, EditorWorkspaceAnimationPage>) {
                return EditorWorkspacePage::Animation;
            } else {
                static_assert(std::is_same_v<Page, EditorWorkspaceProfilerPage>);
                return EditorWorkspacePage::Profiler;
            }
        },
        content);
}

auto ValidateEditorWorkspaceSurface(const EditorWorkspaceSurfaceDesc& desc) -> Result<void> {
    DUCT_TRY_ASSIGN(auto geometry, ResolveGeometry(desc));
    DUCT_TRY(ValidateEditorWorkspaceShell(BuildShellDesc(desc, geometry)));
    DUCT_TRY(ValidateEditorWorkTrayRegion({.layout = geometry.workTray,
                                           .model = desc.workTray.model,
                                           .fonts = desc.workTray.fonts,
                                           .style = desc.workTray.style,
                                           .input = desc.input,
                                           .uiScale = desc.uiScale,
                                           .interactionEnabled = desc.interactionEnabled}));
    DUCT_TRY(ValidateEditorStatusBarModel(desc.statusBar.model));

    return std::visit(
        [&]<typename Page>(const Page& page) -> Result<void> {
            if constexpr (std::is_same_v<Page, EditorWorkspaceScenePage>) {
                return ValidateEditorSceneWorkspace(BuildSceneDesc(desc, geometry, page));
            } else if constexpr (std::is_same_v<Page, EditorWorkspaceMaterialPage>) {
                return ValidateEditorMaterialWorkspaceModel(page.model);
            } else if constexpr (std::is_same_v<Page, EditorWorkspaceAnimationPage>) {
                return ValidateEditorAnimationWorkspaceModel(page.model);
            } else {
                static_assert(std::is_same_v<Page, EditorWorkspaceProfilerPage>);
                return ValidateEditorProfilerWorkspaceModel(page.model);
            }
        },
        desc.page);
}

auto DrawEditorWorkspaceSurface(dgui::DguiCanvas& canvas, dgui::DguiCanvas& foregroundCanvas,
                                const dgui::DguiContext& dguiContext,
                                const EditorWorkspaceSurfaceDesc& desc)
    -> Result<EditorWorkspaceSurfaceResult> {
    DUCT_TRY(ValidateEditorWorkspaceSurface(desc));
    DUCT_TRY_ASSIGN(auto geometry, ResolveGeometry(desc));
    const EditorWorkspaceShellDesc shell = BuildShellDesc(desc, geometry);
    DUCT_TRY(DrawEditorWorkspaceShellBackgrounds(canvas, shell));

    EditorWorkspaceSurfaceResult result;
    DUCT_TRY(std::visit(
        [&]<typename Page>(const Page& page) -> Result<void> {
            if constexpr (std::is_same_v<Page, EditorWorkspaceScenePage>) {
                DUCT_TRY_ASSIGN(auto child,
                                DrawEditorSceneWorkspace(canvas, foregroundCanvas, dguiContext,
                                                         BuildSceneDesc(desc, geometry, page)));
                AppendIntents(result, child.intents);
            } else if constexpr (std::is_same_v<Page, EditorWorkspaceMaterialPage>) {
                DUCT_TRY_ASSIGN(auto child, DrawEditorMaterialWorkspace(
                                                canvas, foregroundCanvas, dguiContext,
                                                BuildMaterialDesc(desc, geometry, page)));
                AppendIntents(result, child.intents);
            } else if constexpr (std::is_same_v<Page, EditorWorkspaceAnimationPage>) {
                DUCT_TRY_ASSIGN(auto child, DrawEditorAnimationWorkspace(
                                                canvas, foregroundCanvas, dguiContext,
                                                BuildAnimationDesc(desc, geometry, page)));
                AppendIntents(result, child.intents);
            } else {
                static_assert(std::is_same_v<Page, EditorWorkspaceProfilerPage>);
                DUCT_TRY_ASSIGN(auto child, DrawEditorProfilerWorkspace(
                                                canvas, foregroundCanvas, dguiContext,
                                                BuildProfilerDesc(desc, geometry, page)));
                AppendIntents(result, child.intents);
            }
            return Result<void>::Ok();
        },
        desc.page));

    DUCT_TRY_ASSIGN(auto workTray,
                    DrawEditorWorkTrayRegion(canvas, dguiContext,
                                             {.layout = geometry.workTray,
                                              .model = desc.workTray.model,
                                              .fonts = desc.workTray.fonts,
                                              .style = desc.workTray.style,
                                              .input = desc.input,
                                              .uiScale = desc.uiScale,
                                              .interactionEnabled = desc.interactionEnabled}));
    AppendIntents(result, workTray.intents);

    DUCT_TRY(DrawEditorWorkspaceShellDividers(foregroundCanvas, shell));
    DUCT_TRY(DrawEditorStatusBar(
        canvas, {.layout = {.rect = ToOutputRect(geometry.logical.statusBar, desc.uiScale),
                            .topBorderY = std::floor(geometry.logical.statusBar.y) * desc.uiScale},
                 .model = desc.statusBar.model,
                 .fonts = desc.statusBar.fonts,
                 .style = desc.statusBar.style,
                 .uiScale = desc.uiScale}));
    return Result<EditorWorkspaceSurfaceResult>::Ok(std::move(result));
}

} // namespace duct::editor
