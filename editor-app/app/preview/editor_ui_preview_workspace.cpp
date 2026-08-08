#include "editor_ui_preview_workspace.h"

#include "editor_ui_preview_animation.h"
#include "editor_ui_preview_asset_browser.h"
#include "editor_ui_preview_docking.h"
#include "editor_ui_preview_layout.h"
#include "editor_ui_preview_material.h"
#include "editor_ui_preview_profiler.h"
#include "editor_ui_preview_session.h"
#include "editor_ui_preview_status_bar.h"
#include "editor_ui_preview_typography.h"
#include "editor_ui_preview_viewport.h"
#include "editor_ui_preview_work_tray.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_surfaces/editor_asset_browser_surface.h"
#include "engine/ui/editor_surfaces/editor_console_surface.h"
#include "engine/ui/editor_surfaces/editor_context_toolbar_surface.h"
#include "engine/ui/editor_surfaces/editor_inspector_surface.h"
#include "engine/ui/editor_surfaces/editor_output_log_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_hierarchy_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_workspace_surface.h"
#include "engine/ui/editor_surfaces/editor_status_bar_surface.h"
#include "engine/ui/editor_surfaces/editor_toolbox_pane_surface.h"
#include "engine/ui/editor_surfaces/editor_workspace_surface.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace duct::editor {

namespace {

[[nodiscard]] auto Srgb(std::uint8_t red, std::uint8_t green, std::uint8_t blue,
                        std::uint8_t alpha = 255) noexcept -> dgui::DguiColor {
    return dgui::PackColor(
        ui_theme::MakeLinearColorFromSrgb8(red, green, blue, static_cast<float>(alpha) / 255.0F));
}

[[nodiscard]] auto WithAlpha(dgui::DguiColor color, std::uint8_t alpha) noexcept
    -> dgui::DguiColor {
    return (color & 0x00FFFFFFU) | (static_cast<dgui::DguiColor>(alpha) << 24U);
}

struct WorkspacePalette {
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
};

[[nodiscard]] auto ResolveWorkspacePalette(const dgui::DguiFrame& frame)
    -> Result<WorkspacePalette> {
    const auto* ui = frame.Context().Ui();
    if (ui == nullptr || ui->theme == nullptr) {
        return Result<WorkspacePalette>::Err(ErrorCode::InvalidData,
                                             "Editor workspace preview requires theme tokens",
                                             ErrorSubsystem::Editor);
    }

    WorkspacePalette palette{};
    auto assign = [&](dgui::DguiColor& target, ui_theme::UiColorRole role) -> Result<void> {
        auto color = ui_theme::TryColor(*ui->theme, role);
        if (color.IsErr()) {
            return Result<void>::Err(std::move(color).TakeError());
        }
        target = dgui::PackColor(color.Unwrap());
        return Result<void>::Ok();
    };
    std::array colorResults = {
        assign(palette.chrome, ui_theme::UiColorRole::SurfaceChrome),
        assign(palette.canvas, ui_theme::UiColorRole::SurfaceCanvas),
        assign(palette.browser, ui_theme::UiColorRole::SurfacePreview),
        assign(palette.panel, ui_theme::UiColorRole::SurfacePanel),
        assign(palette.contextToolbar, ui_theme::UiColorRole::SurfaceMetadata),
        assign(palette.toolbar, ui_theme::UiColorRole::SurfaceToolbar),
        assign(palette.raised, ui_theme::UiColorRole::SurfaceRaised),
        assign(palette.raisedHover, ui_theme::UiColorRole::SurfaceRaisedHover),
        assign(palette.control, ui_theme::UiColorRole::SurfaceControl),
        assign(palette.controlHover, ui_theme::UiColorRole::SurfaceControlHover),
        assign(palette.inset, ui_theme::UiColorRole::SurfaceInset),
        assign(palette.thumbnail, ui_theme::UiColorRole::SurfaceThumbnail),
        assign(palette.popup, ui_theme::UiColorRole::SurfacePopup),
        assign(palette.border, ui_theme::UiColorRole::Border),
        assign(palette.borderStrong, ui_theme::UiColorRole::BorderStrong),
        assign(palette.divider, ui_theme::UiColorRole::Divider),
        assign(palette.text, ui_theme::UiColorRole::TextPrimary),
        assign(palette.textSecondary, ui_theme::UiColorRole::TextSecondary),
        assign(palette.textMuted, ui_theme::UiColorRole::TextDisabled),
        assign(palette.textOnAccent, ui_theme::UiColorRole::TextOnAccent),
        assign(palette.accent, ui_theme::UiColorRole::Accent),
        assign(palette.accentHigh, ui_theme::UiColorRole::AccentHovered),
        assign(palette.accentBorder, ui_theme::UiColorRole::AccentActive),
        assign(palette.surfaceActive, ui_theme::UiColorRole::SurfaceActive),
        assign(palette.surfaceSelected, ui_theme::UiColorRole::SurfaceSelected),
        assign(palette.shadow, ui_theme::UiColorRole::NavigationShadow),
        assign(palette.success, ui_theme::UiColorRole::Success),
        assign(palette.warning, ui_theme::UiColorRole::Warning),
        assign(palette.error, ui_theme::UiColorRole::Error),
    };
    for (auto& result : colorResults) {
        if (result.IsErr()) {
            return Result<WorkspacePalette>::Err(std::move(result).TakeError());
        }
    }

    return Result<WorkspacePalette>::Ok(palette);
}

struct DrawContext {
    EditorUiPreviewCoordinateSpace coordinateSpace;
    dgui::DguiCanvas& canvas;
    dgui::DguiCanvas& foregroundCanvas;
    const dgui::DguiContext& dguiContext;
    dgui::DguiInputState inputState;
    const EditorUiPreviewTypography& typography;
    const WorkspacePalette& palette;
    EditorUiPreviewWorkspaceState& state;
    EditorUiPreviewWorkspacePage page = EditorUiPreviewWorkspacePage::Scene;
    bool interactionEnabled = true;
};

constexpr float kFontPanelTitle = 12.0F;
constexpr float kFontBody = 11.0F;
constexpr float kFontAnnotation = 10.0F;

[[nodiscard]] auto ToOutputRect(const EditorUiPreviewCoordinateSpace& coordinateSpace,
                                const EditorUiPreviewRect& rect) noexcept -> dgui::DguiRect {
    const auto output = coordinateSpace.ToOutput(rect);
    return {
        .min = {.x = output.x, .y = output.y},
        .max = {.x = output.x + output.width, .y = output.y + output.height},
    };
}

[[nodiscard]] constexpr auto ToWorkspaceKind(EditorUiPreviewWorkspacePage page) noexcept
    -> EditorWorkspaceKind {
    switch (page) {
    case EditorUiPreviewWorkspacePage::Scene:
        return EditorWorkspaceKind::Scene;
    case EditorUiPreviewWorkspacePage::Materials:
        return EditorWorkspaceKind::Materials;
    case EditorUiPreviewWorkspacePage::Animation:
        return EditorWorkspaceKind::Animation;
    case EditorUiPreviewWorkspacePage::Profiler:
        return EditorWorkspaceKind::Profiler;
    }
    return EditorWorkspaceKind::Scene;
}

[[nodiscard]] auto StableDockHostId(EditorWorkspaceKind kind) noexcept -> std::string_view {
    switch (kind) {
    case EditorWorkspaceKind::Scene:
        return "duct.preview.workspace.scene";
    case EditorWorkspaceKind::Materials:
        return "duct.preview.workspace.materials";
    case EditorWorkspaceKind::Animation:
        return "duct.preview.workspace.animation";
    case EditorWorkspaceKind::Profiler:
        return "duct.preview.workspace.profiler";
    }
    return "duct.preview.workspace.invalid";
}

[[nodiscard]] auto FindPreviewPane(const EditorUiPreviewDocking& docking,
                                   EditorWorkspaceKind workspace, EditorPaneKind kind)
    -> Result<std::reference_wrapper<const EditorPaneInstanceState>> {
    const auto panes = docking.Panes(workspace);
    const auto found =
        std::ranges::find_if(panes, [kind](const auto& pane) { return pane.get().kind == kind; });
    if (found == panes.end()) {
        return Result<std::reference_wrapper<const EditorPaneInstanceState>>::Err(
            ErrorCode::InvalidState, "Preview workspace is missing a required pane",
            ErrorSubsystem::Editor);
    }
    return Result<std::reference_wrapper<const EditorPaneInstanceState>>::Ok(*found);
}

[[nodiscard]] auto FindTopologyNode(const dgui::DguiDockTopologySnapshot& topology,
                                    dgui::DguiDockSemanticNodeId id) noexcept
    -> const dgui::DguiDockSemanticNode* {
    const auto found = std::ranges::find(topology.nodes, id, &dgui::DguiDockSemanticNode::id);
    return found == topology.nodes.end() ? nullptr : &*found;
}

template <typename ChildIntent>
void AppendSurfaceIntents(EditorWorkspaceSurfaceResult& result, std::vector<ChildIntent>& intents) {
    for (auto& intent : intents) {
        result.intents.emplace_back(std::move(intent));
    }
}

template <typename ChildIntent>
void AppendSceneIntents(EditorWorkspaceSurfaceResult& result, std::vector<ChildIntent>& intents) {
    for (auto& intent : intents) {
        result.intents.emplace_back(EditorSceneWorkspaceIntent{std::move(intent)});
    }
}

template <typename ChildIntent>
void AppendWorkTrayIntents(EditorWorkspaceSurfaceResult& result,
                           std::vector<ChildIntent>& intents) {
    for (auto& intent : intents) {
        result.intents.emplace_back(EditorWorkTrayRegionIntent{std::move(intent)});
    }
}

[[nodiscard]] auto BuildContextToolbarStyle(const DrawContext& context) noexcept
    -> EditorContextToolbarStyle {
    return {
        .background = context.palette.contextToolbar,
        .dividerBase = context.palette.toolbar,
        .raised = context.palette.raised,
        .raisedHover = context.palette.raisedHover,
        .inset = context.palette.inset,
        .border = context.palette.border,
        .text = context.palette.text,
        .textSecondary = context.palette.textSecondary,
        .textMuted = context.palette.textMuted,
        .accent = context.palette.accent,
        .surfaceSelected = context.palette.surfaceSelected,
    };
}

[[nodiscard]] auto BuildSceneContextToolbarModel(const EditorUiPreviewWorkspaceState& state)
    -> EditorSceneContextToolbarModel {
    return {
        .selectedTool = state.selectedTool,
        .coordinateSpace =
            state.spaceLocal ? EditorCoordinateSpace::Local : EditorCoordinateSpace::World,
        .pivotMode = state.pivotCenter ? EditorPivotMode::Center : EditorPivotMode::Pivot,
        .gridSizeIndex = state.gridSize,
        .angleStepIndex = state.angleStep,
        .objectModeActive = state.mode == 0,
        .gridSnap = state.gridSnap,
        .angleSnap = state.angleSnap,
        .vertexSnap = state.vertexSnap,
        .surfaceSnap = state.surfaceSnap,
        .lockSelection = state.lockSelection,
    };
}

[[nodiscard]] auto ApplySceneContextToolbarResult(EditorUiPreviewWorkspaceState& state,
                                                  const EditorContextToolbarResult& result)
    -> Result<void> {
    for (const EditorContextToolbarIntent& intent : result.intents) {
        if (std::holds_alternative<EditorActivateObjectModeIntent>(intent)) {
            state.mode = 0;
        } else if (const auto* space = std::get_if<EditorSelectCoordinateSpaceIntent>(&intent)) {
            state.spaceLocal = space->space == EditorCoordinateSpace::Local;
        } else if (const auto* pivot = std::get_if<EditorSelectPivotModeIntent>(&intent)) {
            state.pivotCenter = pivot->mode == EditorPivotMode::Center;
        } else if (const auto* grid = std::get_if<EditorSetGridSizeIntent>(&intent)) {
            state.gridSize = grid->index;
        } else if (const auto* angle = std::get_if<EditorSetAngleStepIntent>(&intent)) {
            state.angleStep = angle->index;
        } else if (const auto* toggle =
                       std::get_if<EditorToggleSceneContextOptionIntent>(&intent)) {
            switch (toggle->option) {
            case EditorSceneContextOption::GridSnap:
                state.gridSnap = !state.gridSnap;
                break;
            case EditorSceneContextOption::AngleSnap:
                state.angleSnap = !state.angleSnap;
                break;
            case EditorSceneContextOption::VertexSnap:
                state.vertexSnap = !state.vertexSnap;
                break;
            case EditorSceneContextOption::SurfaceSnap:
                state.surfaceSnap = !state.surfaceSnap;
                break;
            case EditorSceneContextOption::LockSelection:
                state.lockSelection = !state.lockSelection;
                break;
            }
        } else if (std::holds_alternative<EditorSelectPageModeIntent>(intent)) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Scene context toolbar returned a page-mode intent",
                                     ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto BuildSceneContextDeckModel(const EditorUiPreviewWorkspaceState& state,
                                              EditorSceneTool selectedTool)
    -> Result<EditorSceneContextDeckModel> {
    const std::size_t toolIndex = EditorSceneToolIndex(selectedTool);
    if (toolIndex >= state.toolSections.size() || toolIndex >= state.deckScroll.size()) {
        return Result<EditorSceneContextDeckModel>::Err(
            ErrorCode::InvalidState, "Scene context deck tool state is out of range",
            ErrorSubsystem::Editor);
    }

    EditorSceneContextDeckContent content{};
    switch (selectedTool) {
    case EditorSceneTool::Select:
        content = EditorSceneSelectDeckModel{.selectionScope = state.selectionScope,
                                             .marqueeContain = state.marqueeContain,
                                             .selectThrough = state.selectThrough,
                                             .ignoreLocked = state.ignoreLocked,
                                             .selectionFilters = state.selectionFilters};
        break;
    case EditorSceneTool::Move:
    case EditorSceneTool::Rotate:
    case EditorSceneTool::Scale:
    case EditorSceneTool::Transform:
    case EditorSceneTool::Pivot:
        content = EditorSceneTransformDeckModel{
            .tool = selectedTool,
            .constraint =
                state.scaleUniform && selectedTool == EditorSceneTool::Scale ? 3 : state.constraint,
            .inputMode = state.inputMode,
            .angleStep = state.angleStep,
            .surfaceAlign = state.surfaceAlign,
            .duplicateOnDrag = state.duplicateOnDrag,
            .uniformScale = state.scaleUniform,
            .preserveTransform = state.preserveTransform,
            .linkAxes = state.linkAxes,
            .gridSnap = state.gridSnap,
            .angleSnap = state.angleSnap,
            .scaleSnap = state.scaleSnap,
            .vertexSnap = state.vertexSnap,
            .surfaceSnap = state.surfaceSnap,
            .preserveOffset = state.preserveOffset,
        };
        break;
    case EditorSceneTool::Create:
        if (state.createCategory >= 5) {
            return Result<EditorSceneContextDeckModel>::Err(
                ErrorCode::InvalidState, "Scene create category state is out of range",
                ErrorSubsystem::Editor);
        }
        content = EditorSceneCreateDeckModel{
            .category = static_cast<EditorSceneCreateCategory>(state.createCategory),
            .type = state.createType,
            .placement = state.createPlacement,
            .origin = state.createOrigin,
            .parent = state.createParent,
            .volumeShape = state.volumeShape,
            .surfaceAlign = state.surfaceAlign,
            .autoSelectCreated = state.autoSelectCreated,
            .gridSnap = state.gridSnap,
            .vertexSnap = state.vertexSnap,
            .surfaceSnap = state.surfaceSnap,
        };
        break;
    }

    EditorSceneContextDeckModel model{.content = std::move(content),
                                      .sections = state.toolSections[toolIndex],
                                      .scrollOffset = state.deckScroll[toolIndex]};
    auto valid = ValidateEditorSceneContextDeckModel(model);
    if (valid.IsErr()) {
        return Result<EditorSceneContextDeckModel>::Err(std::move(valid).TakeError());
    }
    return Result<EditorSceneContextDeckModel>::Ok(std::move(model));
}

[[nodiscard]] auto BuildSceneContextDeckModels(const EditorUiPreviewWorkspaceState& state)
    -> Result<std::array<EditorSceneContextDeckModel, kEditorSceneToolCount>> {
    std::array<EditorSceneContextDeckModel, kEditorSceneToolCount> models{};
    for (std::size_t index = 0; index < models.size(); ++index) {
        const auto tool = EditorSceneToolFromIndex(index);
        if (!tool.has_value()) {
            return Result<decltype(models)>::Err(ErrorCode::InvalidState,
                                                 "Scene tool catalog is incomplete",
                                                 ErrorSubsystem::Editor);
        }
        auto model = BuildSceneContextDeckModel(state, *tool);
        if (model.IsErr()) {
            return Result<decltype(models)>::Err(std::move(model).TakeError());
        }
        models[index] = std::move(model).Unwrap();
    }
    return Result<decltype(models)>::Ok(std::move(models));
}

[[nodiscard]] constexpr auto
IsSceneContextDeckOptionAllowed(EditorSceneTool tool, EditorSceneContextDeckOption option) noexcept
    -> bool {
    switch (option) {
    case EditorSceneContextDeckOption::MarqueeContain:
    case EditorSceneContextDeckOption::SelectThrough:
    case EditorSceneContextDeckOption::IgnoreLocked:
        return tool == EditorSceneTool::Select;
    case EditorSceneContextDeckOption::SurfaceAlign:
        return tool == EditorSceneTool::Move || tool == EditorSceneTool::Transform ||
               tool == EditorSceneTool::Create;
    case EditorSceneContextDeckOption::DuplicateOnDrag:
    case EditorSceneContextDeckOption::PreserveOffset:
        return tool == EditorSceneTool::Move || tool == EditorSceneTool::Transform;
    case EditorSceneContextDeckOption::UniformScale:
    case EditorSceneContextDeckOption::LinkAxes:
    case EditorSceneContextDeckOption::ScaleSnap:
        return tool == EditorSceneTool::Scale;
    case EditorSceneContextDeckOption::PreserveTransform:
        return tool == EditorSceneTool::Pivot;
    case EditorSceneContextDeckOption::GridSnap:
        return tool == EditorSceneTool::Move || tool == EditorSceneTool::Transform ||
               tool == EditorSceneTool::Pivot || tool == EditorSceneTool::Create;
    case EditorSceneContextDeckOption::AngleSnap:
        return tool == EditorSceneTool::Rotate || tool == EditorSceneTool::Transform ||
               tool == EditorSceneTool::Pivot;
    case EditorSceneContextDeckOption::VertexSnap:
    case EditorSceneContextDeckOption::SurfaceSnap:
        return tool == EditorSceneTool::Move || tool == EditorSceneTool::Transform ||
               tool == EditorSceneTool::Pivot || tool == EditorSceneTool::Create;
    case EditorSceneContextDeckOption::AutoSelectCreated:
        return tool == EditorSceneTool::Create;
    }
    return false;
}

[[nodiscard]] auto ApplySceneContextDeckResult(EditorUiPreviewWorkspaceState& state,
                                               const EditorSceneContextDeckResult& result)
    -> Result<void> {
    const std::size_t toolIndex = EditorSceneToolIndex(state.selectedTool);
    for (const EditorSceneContextDeckIntent& intent : result.intents) {
        if (std::holds_alternative<EditorCollapseSceneContextDeckIntent>(intent)) {
            state.contextDeckOpen = false;
        } else if (const auto* toggle =
                       std::get_if<EditorToggleSceneContextDeckSectionIntent>(&intent)) {
            const std::size_t section = static_cast<std::size_t>(toggle->section);
            if (section >= state.toolSections[toolIndex].size()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Scene context deck returned an invalid section",
                                         ErrorSubsystem::Editor);
            }
            state.toolSections[toolIndex][section] = !state.toolSections[toolIndex][section];
        } else if (const auto* scroll =
                       std::get_if<EditorSetSceneContextDeckScrollIntent>(&intent)) {
            if (!std::isfinite(scroll->offset) || scroll->offset < 0.0F) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Scene context deck returned an invalid scroll offset",
                                         ErrorSubsystem::Editor);
            }
            state.deckScroll[toolIndex] = scroll->offset;
        } else if (const auto* choice =
                       std::get_if<EditorActivateSceneContextDeckChoiceIntent>(&intent)) {
            switch (choice->choice) {
            case EditorSceneContextDeckChoice::SelectionScope:
                if (state.selectedTool != EditorSceneTool::Select) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Selection scope intent requires the Select tool",
                                             ErrorSubsystem::Editor);
                }
                state.selectionScope = (state.selectionScope + 1) % 3;
                break;
            case EditorSceneContextDeckChoice::Constraint:
                if (state.selectedTool != EditorSceneTool::Move &&
                    state.selectedTool != EditorSceneTool::Transform &&
                    state.selectedTool != EditorSceneTool::Scale) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Constraint intent requires a transform tool",
                                             ErrorSubsystem::Editor);
                }
                state.constraint = (state.constraint + 1) % 4;
                break;
            case EditorSceneContextDeckChoice::InputMode:
                if (state.selectedTool < EditorSceneTool::Move ||
                    state.selectedTool > EditorSceneTool::Scale) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Input mode intent requires Move, Rotate, or Scale",
                                             ErrorSubsystem::Editor);
                }
                state.inputMode = (state.inputMode + 1) % 2;
                break;
            case EditorSceneContextDeckChoice::AngleStep:
                if (state.selectedTool != EditorSceneTool::Rotate) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Angle-step intent requires the Rotate tool",
                                             ErrorSubsystem::Editor);
                }
                state.angleStep = (state.angleStep + 1) % 7;
                break;
            case EditorSceneContextDeckChoice::CreatePlacement:
                if (state.selectedTool != EditorSceneTool::Create) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Placement intent requires the Create tool",
                                             ErrorSubsystem::Editor);
                }
                state.createPlacement = (state.createPlacement + 1) % 2;
                break;
            case EditorSceneContextDeckChoice::CreateOrigin:
                if (state.selectedTool != EditorSceneTool::Create) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Origin intent requires the Create tool",
                                             ErrorSubsystem::Editor);
                }
                state.createOrigin = (state.createOrigin + 1) % 3;
                break;
            case EditorSceneContextDeckChoice::CreateParent:
                if (state.selectedTool != EditorSceneTool::Create) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Parent intent requires the Create tool",
                                             ErrorSubsystem::Editor);
                }
                state.createParent = (state.createParent + 1) % 3;
                break;
            case EditorSceneContextDeckChoice::VolumeShape:
                if (state.selectedTool != EditorSceneTool::Create || state.createCategory != 3 ||
                    state.createType != 0) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Volume-shape intent requires Create Volume",
                                             ErrorSubsystem::Editor);
                }
                state.volumeShape = (state.volumeShape + 1) % 3;
                break;
            }
        } else if (const auto* option =
                       std::get_if<EditorSetSceneContextDeckOptionIntent>(&intent)) {
            if (!IsSceneContextDeckOptionAllowed(state.selectedTool, option->option)) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Scene context deck option intent is invalid for the active tool",
                    ErrorSubsystem::Editor);
            }
            switch (option->option) {
            case EditorSceneContextDeckOption::MarqueeContain:
                state.marqueeContain = option->enabled;
                break;
            case EditorSceneContextDeckOption::SelectThrough:
                state.selectThrough = option->enabled;
                break;
            case EditorSceneContextDeckOption::IgnoreLocked:
                state.ignoreLocked = option->enabled;
                break;
            case EditorSceneContextDeckOption::SurfaceAlign:
                state.surfaceAlign = option->enabled;
                break;
            case EditorSceneContextDeckOption::DuplicateOnDrag:
                state.duplicateOnDrag = option->enabled;
                break;
            case EditorSceneContextDeckOption::UniformScale:
                state.scaleUniform = option->enabled;
                if (option->enabled) {
                    state.constraint = 3;
                }
                break;
            case EditorSceneContextDeckOption::PreserveTransform:
                state.preserveTransform = option->enabled;
                break;
            case EditorSceneContextDeckOption::LinkAxes:
                state.linkAxes = option->enabled;
                break;
            case EditorSceneContextDeckOption::GridSnap:
                state.gridSnap = option->enabled;
                break;
            case EditorSceneContextDeckOption::AngleSnap:
                state.angleSnap = option->enabled;
                break;
            case EditorSceneContextDeckOption::ScaleSnap:
                state.scaleSnap = option->enabled;
                break;
            case EditorSceneContextDeckOption::VertexSnap:
                state.vertexSnap = option->enabled;
                break;
            case EditorSceneContextDeckOption::SurfaceSnap:
                state.surfaceSnap = option->enabled;
                break;
            case EditorSceneContextDeckOption::PreserveOffset:
                state.preserveOffset = option->enabled;
                break;
            case EditorSceneContextDeckOption::AutoSelectCreated:
                state.autoSelectCreated = option->enabled;
                break;
            }
        } else if (const auto* filter = std::get_if<EditorSetSceneSelectionFilterIntent>(&intent)) {
            const std::size_t index = static_cast<std::size_t>(filter->filter);
            if (state.selectedTool != EditorSceneTool::Select ||
                index >= state.selectionFilters.size()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Selection-filter intent is invalid for the active tool",
                                         ErrorSubsystem::Editor);
            }
            state.selectionFilters[index] = filter->enabled;
        } else if (const auto* category =
                       std::get_if<EditorSelectSceneCreateCategoryIntent>(&intent)) {
            if (state.selectedTool != EditorSceneTool::Create) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Create-category intent requires the Create tool",
                                         ErrorSubsystem::Editor);
            }
            state.createCategory = static_cast<std::size_t>(category->category);
            state.createType = 0;
        } else if (const auto* type = std::get_if<EditorSelectSceneCreateTypeIntent>(&intent)) {
            constexpr std::array<std::size_t, 5> kTypeCounts{4, 2, 4, 2, 2};
            if (state.selectedTool != EditorSceneTool::Create || state.createCategory >= 5 ||
                type->type >= kTypeCounts[state.createCategory]) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Create-type intent is outside the active category",
                                         ErrorSubsystem::Editor);
            }
            state.createType = type->type;
        } else if (const auto* action = std::get_if<EditorExecuteScenePivotActionIntent>(&intent)) {
            if (state.selectedTool != EditorSceneTool::Pivot) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Pivot action intent requires the Pivot tool",
                                         ErrorSubsystem::Editor);
            }
            state.lastPivotAction = action->action;
        }
    }
    return Result<void>::Ok();
}

struct PreviewHierarchyRow {
    std::string_view stableId;
    std::string_view label;
    std::size_t depth;
    EditorSceneHierarchyRowKind kind;
    bool expandable;
};

constexpr std::array kPreviewSceneRows{
    PreviewHierarchyRow{"foundry-blockout", "Foundry Blockout", 0,
                        EditorSceneHierarchyRowKind::SceneRoot, true},
    PreviewHierarchyRow{"architecture", "Architecture", 1, EditorSceneHierarchyRowKind::Collection,
                        true},
    PreviewHierarchyRow{"main-hall", "Main Hall", 2, EditorSceneHierarchyRowKind::Object, false},
    PreviewHierarchyRow{"loading-platform", "Loading Platform", 2,
                        EditorSceneHierarchyRowKind::Geometry, false},
    PreviewHierarchyRow{"catwalk-a", "Catwalk_A", 2, EditorSceneHierarchyRowKind::Geometry, false},
    PreviewHierarchyRow{"props", "Props", 1, EditorSceneHierarchyRowKind::Collection, true},
    PreviewHierarchyRow{"cooling-tank-02", "Cooling Tank 02", 2,
                        EditorSceneHierarchyRowKind::Prefab, false},
    PreviewHierarchyRow{"crate-stack-a", "Crate Stack A", 2, EditorSceneHierarchyRowKind::Prefab,
                        false},
    PreviewHierarchyRow{"lighting", "Lighting", 1, EditorSceneHierarchyRowKind::Collection, true},
    PreviewHierarchyRow{"sun-key", "Sun_Key", 2, EditorSceneHierarchyRowKind::Light, false},
    PreviewHierarchyRow{"area-warm-01", "Area_Warm_01", 2, EditorSceneHierarchyRowKind::Light,
                        false},
    PreviewHierarchyRow{"gameplay", "Gameplay", 1, EditorSceneHierarchyRowKind::Collection, true},
};

constexpr std::array kPreviewLayerRows{
    PreviewHierarchyRow{"default", "Default · 9", 0, EditorSceneHierarchyRowKind::Layer, false},
    PreviewHierarchyRow{"architecture", "Architecture · 18", 0, EditorSceneHierarchyRowKind::Layer,
                        false},
    PreviewHierarchyRow{"props", "Props · 27", 0, EditorSceneHierarchyRowKind::Layer, false},
    PreviewHierarchyRow{"lighting", "Lighting · 5", 0, EditorSceneHierarchyRowKind::Layer, false},
    PreviewHierarchyRow{"gameplay", "Gameplay · 12", 0, EditorSceneHierarchyRowKind::Layer, false},
    PreviewHierarchyRow{"blockout-notes", "Blockout Notes · 4", 0,
                        EditorSceneHierarchyRowKind::Layer, false},
};

constexpr std::array kPreviewSetRows{
    PreviewHierarchyRow{"last-selection", "Last Selection · 8", 0,
                        EditorSceneHierarchyRowKind::SelectionSet, false},
    PreviewHierarchyRow{"review-queue", "Review Queue · 3", 0,
                        EditorSceneHierarchyRowKind::SelectionSet, false},
    PreviewHierarchyRow{"trim-pass", "Trim Pass · 12", 0, EditorSceneHierarchyRowKind::SelectionSet,
                        false},
    PreviewHierarchyRow{"lightmap-recook", "Lightmap Recook · 6", 0,
                        EditorSceneHierarchyRowKind::SelectionSet, false},
};

[[nodiscard]] auto PreviewHierarchyRows(std::size_t tab)
    -> Result<std::span<const PreviewHierarchyRow>> {
    switch (tab) {
    case 0:
        return Result<std::span<const PreviewHierarchyRow>>::Ok(kPreviewSceneRows);
    case 1:
        return Result<std::span<const PreviewHierarchyRow>>::Ok(kPreviewLayerRows);
    case 2:
        return Result<std::span<const PreviewHierarchyRow>>::Ok(kPreviewSetRows);
    default:
        return Result<std::span<const PreviewHierarchyRow>>::Err(
            ErrorCode::InvalidState, "Editor preview hierarchy tab is outside the supported domain",
            ErrorSubsystem::Editor);
    }
}

[[nodiscard]] auto BuildPreviewHierarchyModel(const EditorUiPreviewWorkspaceState& state)
    -> Result<std::vector<EditorSceneHierarchyRowModel>> {
    auto catalog = PreviewHierarchyRows(state.sceneTab);
    if (catalog.IsErr()) {
        return Result<std::vector<EditorSceneHierarchyRowModel>>::Err(
            std::move(catalog).TakeError());
    }
    std::vector<EditorSceneHierarchyRowModel> rows;
    rows.reserve(catalog.Unwrap().size());
    for (std::size_t index = 0; index < catalog.Unwrap().size(); ++index) {
        const auto& source = catalog.Unwrap()[index];
        rows.push_back({
            .key = EditorUiKey{1000U + state.sceneTab * 100U + index + 1U},
            .label = source.label,
            .depth = source.depth,
            .kind = source.kind,
            .expandable = source.expandable,
            .expanded = source.expandable && state.sceneTreeExpanded[index],
            .selected = state.sceneTreeSelection[state.sceneTab] == index,
            .visible = state.sceneTreeVisible[state.sceneTab][index],
            .locked = state.sceneTreeLocked[state.sceneTab][index],
        });
    }
    return Result<std::vector<EditorSceneHierarchyRowModel>>::Ok(std::move(rows));
}

[[nodiscard]] auto
ApplyPreviewHierarchyResult(EditorUiPreviewWorkspaceState& state, std::size_t renderedTab,
                            std::span<const EditorSceneHierarchyRowModel> renderedRows,
                            const EditorSceneHierarchyResult& result) -> Result<void> {
    const auto rowIndexForKey = [&](EditorUiKey key) -> std::optional<std::size_t> {
        const auto row = std::ranges::find(renderedRows, key, &EditorSceneHierarchyRowModel::key);
        if (row == renderedRows.end()) {
            return std::nullopt;
        }
        return static_cast<std::size_t>(std::distance(renderedRows.begin(), row));
    };
    for (const EditorSceneHierarchyIntent& intent : result.intents) {
        if (const auto* tab = std::get_if<EditorSelectSceneHierarchyTabIntent>(&intent)) {
            const std::size_t tabIndex = static_cast<std::size_t>(tab->tab);
            if (tabIndex >= state.sceneTreeVisible.size()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Scene hierarchy returned an invalid tab intent",
                                         ErrorSubsystem::Editor);
            }
            state.sceneTab = tabIndex;
        } else if (const auto* filter = std::get_if<EditorSetSceneHierarchyFilterIntent>(&intent)) {
            state.sceneTreeFilters[renderedTab] = filter->filter;
            state.sceneTreeScrollOffsets[renderedTab] = 0.0F;
        } else if (const auto* selected =
                       std::get_if<EditorSelectSceneHierarchyRowIntent>(&intent)) {
            const auto rowIndex = rowIndexForKey(selected->key);
            if (!rowIndex.has_value()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Scene hierarchy returned an invalid selection intent",
                                         ErrorSubsystem::Editor);
            }
            state.sceneTreeSelection[renderedTab] = *rowIndex;
        } else if (const auto* expanded =
                       std::get_if<EditorSetSceneHierarchyRowExpandedIntent>(&intent)) {
            const auto rowIndex = rowIndexForKey(expanded->key);
            if (renderedTab != 0 || !rowIndex.has_value() || !renderedRows[*rowIndex].expandable) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Scene hierarchy returned an invalid expansion intent",
                                         ErrorSubsystem::Editor);
            }
            state.sceneTreeExpanded[*rowIndex] = expanded->expanded;
        } else if (const auto* visible =
                       std::get_if<EditorSetSceneHierarchyRowVisibleIntent>(&intent)) {
            const auto rowIndex = rowIndexForKey(visible->key);
            if (!rowIndex.has_value()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Scene hierarchy returned an invalid visibility intent",
                                         ErrorSubsystem::Editor);
            }
            state.sceneTreeVisible[renderedTab][*rowIndex] = visible->visible;
        } else if (const auto* locked =
                       std::get_if<EditorSetSceneHierarchyRowLockedIntent>(&intent)) {
            const auto rowIndex = rowIndexForKey(locked->key);
            if (!rowIndex.has_value()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Scene hierarchy returned an invalid lock intent",
                                         ErrorSubsystem::Editor);
            }
            state.sceneTreeLocked[renderedTab][*rowIndex] = locked->locked;
        } else if (const auto* scroll = std::get_if<EditorSetSceneHierarchyScrollIntent>(&intent)) {
            if (!std::isfinite(scroll->offset) || scroll->offset < 0.0F) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Scene hierarchy returned an invalid scroll intent",
                                         ErrorSubsystem::Editor);
            }
            state.sceneTreeScrollOffsets[renderedTab] = scroll->offset;
        }
    }
    return Result<void>::Ok();
}

constexpr std::array<EditorUiKey, kEditorUiPreviewInspectorSectionCount> kInspectorSectionKeys{
    EditorUiKey{2001}, EditorUiKey{2002}, EditorUiKey{2003},
    EditorUiKey{2004}, EditorUiKey{2005}, EditorUiKey{2006}};

[[nodiscard]] auto ApplyPreviewInspectorResult(EditorUiPreviewWorkspaceState& state,
                                               const EditorInspectorResult& result)
    -> Result<void> {
    for (const EditorInspectorIntent& intent : result.intents) {
        if (const auto* expanded = std::get_if<EditorSetInspectorSectionExpandedIntent>(&intent)) {
            const auto found = std::find(kInspectorSectionKeys.begin(), kInspectorSectionKeys.end(),
                                         expanded->key);
            if (found == kInspectorSectionKeys.end()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Editor Inspector returned an unknown section expansion intent",
                    ErrorSubsystem::Editor);
            }
            state.inspectorSections[static_cast<std::size_t>(
                std::distance(kInspectorSectionKeys.begin(), found))] = expanded->expanded;
            continue;
        }
        if (const auto* scroll = std::get_if<EditorSetInspectorScrollIntent>(&intent)) {
            state.inspectorScroll = scroll->offset;
            continue;
        }
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Presentation-only Preview Inspector returned a property edit intent",
            ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

constexpr std::array<std::string_view, 2> kMeshUtilityGlyphs{"↻", "▧"};
constexpr std::array<std::string_view, 3> kMaterialUtilityGlyphs{"↻", "▧", "↗"};
constexpr std::array<std::string_view, 3> kMobilityOptions{"Static", "Stationary", "Movable"};
constexpr std::array<EditorInspectorTagModel, 2> kInspectorTags{
    EditorInspectorTagModel{.label = "Environment", .width = 80.0F},
    EditorInspectorTagModel{.label = "Industrial", .width = 70.0F},
};

const std::array<EditorInspectorRowModel, 3> kTransformRows{
    EditorInspectorAxisRowModel{.label = "Location", .values = {"-1240.0", "320.0", "180.0"}},
    EditorInspectorAxisRowModel{.label = "Rotation", .values = {"0.0°", "90.0°", "0.0°"}},
    EditorInspectorAxisRowModel{
        .label = "Scale", .values = {"1.00", "1.00", "1.00"}, .advance = 29.0F},
};
const std::array<EditorInspectorRowModel, 1> kStaticMeshRows{
    EditorInspectorAssetRowModel{.label = "Mesh",
                                 .value = "SM_Duct_Module_A",
                                 .thumbnail = EditorInspectorThumbnailKind::Mesh,
                                 .utilityGlyphs = kMeshUtilityGlyphs},
};
const std::array<EditorInspectorRowModel, 1> kMaterialRows{
    EditorInspectorAssetRowModel{.label = "Element 0",
                                 .value = "M_Metal_Worn",
                                 .thumbnail = EditorInspectorThumbnailKind::Material,
                                 .utilityGlyphs = kMaterialUtilityGlyphs},
};
const std::array<EditorInspectorRowModel, 5> kLightingRows{
    EditorInspectorSegmentedRowModel{
        .label = "Mobility", .options = kMobilityOptions, .selectedIndex = 2},
    EditorInspectorBoolRowModel{.label = "Cast Shadows", .checked = true},
    EditorInspectorBoolRowModel{.label = "Receive Shadows", .checked = true},
    EditorInspectorTextRowModel{.label = "Lightmap Resolution", .value = "256", .advance = 23.0F},
    EditorInspectorTextRowModel{.label = "Emissive Boost", .value = "1.0", .advance = 27.0F},
};
const std::array<EditorInspectorRowModel, 4> kRenderingRows{
    EditorInspectorBoolRowModel{.label = "Visible", .checked = true},
    EditorInspectorBoolRowModel{.label = "Hidden in Game"},
    EditorInspectorBoolRowModel{.label = "Custom Depth", .indeterminate = true},
    EditorInspectorTextRowModel{.label = "Custom Depth Stencil", .value = "0", .advance = 27.0F},
};
const std::array<EditorInspectorRowModel, 1> kTagRows{
    EditorInspectorTagsRowModel{.label = "Tags", .tags = kInspectorTags},
};

[[nodiscard]] auto BuildPreviewInspectorSections(const EditorUiPreviewWorkspaceState& state)
    -> std::array<EditorInspectorSectionModel, kEditorUiPreviewInspectorSectionCount> {
    return {
        EditorInspectorSectionModel{.key = kInspectorSectionKeys[0],
                                    .title = "TRANSFORM",
                                    .expanded = state.inspectorSections[0],
                                    .bodySurfaceHeight = 83.0F,
                                    .rows = kTransformRows},
        EditorInspectorSectionModel{.key = kInspectorSectionKeys[1],
                                    .title = "STATIC MESH",
                                    .expanded = state.inspectorSections[1],
                                    .bodySurfaceHeight = 82.0F,
                                    .rows = kStaticMeshRows},
        EditorInspectorSectionModel{.key = kInspectorSectionKeys[2],
                                    .title = "MATERIALS",
                                    .expanded = state.inspectorSections[2],
                                    .bodySurfaceHeight = 82.0F,
                                    .rows = kMaterialRows},
        EditorInspectorSectionModel{.key = kInspectorSectionKeys[3],
                                    .title = "LIGHTING",
                                    .expanded = state.inspectorSections[3],
                                    .bodySurfaceHeight = 119.0F,
                                    .rows = kLightingRows},
        EditorInspectorSectionModel{.key = kInspectorSectionKeys[4],
                                    .title = "RENDERING",
                                    .expanded = state.inspectorSections[4],
                                    .bodySurfaceHeight = 96.0F,
                                    .rows = kRenderingRows},
        EditorInspectorSectionModel{.key = kInspectorSectionKeys[5],
                                    .title = "TAGS",
                                    .expanded = state.inspectorSections[5],
                                    .bodySurfaceHeight = 52.0F,
                                    .rows = kTagRows},
    };
}

struct EditorUiPreviewScenePageFrame {
    std::array<EditorSceneContextDeckModel, kEditorSceneToolCount> contextDecks{};
    std::vector<EditorSceneHierarchyRowModel> hierarchyRows;
    EditorSceneViewportModel viewport{};
    std::array<EditorInspectorSectionModel, kEditorUiPreviewInspectorSectionCount>
        inspectorSections{};
    std::size_t renderedHierarchyTab = 0;
};

using EditorUiPreviewWorkspacePageFrame =
    std::variant<EditorUiPreviewScenePageFrame, EditorWorkspaceMaterialPage,
                 EditorWorkspaceAnimationPage, EditorWorkspaceProfilerPage>;

struct EditorUiPreviewWorkspaceFrameModel {
    EditorUiPreviewWorkspacePageFrame page{};
    EditorUiPreviewWorkTrayFrameModel workTray{};
    EditorUiPreviewStatusBarFrameModel statusBar{};
};

[[nodiscard]] auto
ApplySceneWorkspaceResult(EditorUiPreviewWorkspaceState& state, std::size_t renderedHierarchyTab,
                          std::span<const EditorSceneHierarchyRowModel> renderedHierarchyRows,
                          const EditorSceneWorkspaceResult& result) -> Result<void> {
    auto next = state;
    for (const EditorSceneWorkspaceIntent& intent : result.intents) {
        if (const auto* tool = std::get_if<EditorSelectSceneToolIntent>(&intent)) {
            if (!IsValidEditorSceneTool(tool->tool)) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Scene Workspace returned an invalid tool intent",
                                         ErrorSubsystem::Editor);
            }
            next.selectedTool = tool->tool;
        } else if (const auto* deck = std::get_if<EditorSetSceneContextDeckOpenIntent>(&intent)) {
            next.contextDeckOpen = deck->open;
        } else if (const auto* toolbar = std::get_if<EditorContextToolbarIntent>(&intent)) {
            DUCT_TRY(ApplySceneContextToolbarResult(next, {.intents = {*toolbar}}));
        } else if (const auto* contextDeck = std::get_if<EditorSceneContextDeckIntent>(&intent)) {
            DUCT_TRY(ApplySceneContextDeckResult(next, {.intents = {*contextDeck}}));
        } else if (const auto* viewport = std::get_if<EditorSceneViewportIntent>(&intent)) {
            DUCT_TRY(ApplyEditorUiPreviewSceneViewportResult(next, {.intents = {*viewport}}));
        } else if (const auto* hierarchy = std::get_if<EditorSceneHierarchyIntent>(&intent)) {
            DUCT_TRY(ApplyPreviewHierarchyResult(next, renderedHierarchyTab, renderedHierarchyRows,
                                                 {.intents = {*hierarchy}}));
        } else if (const auto* inspector = std::get_if<EditorInspectorIntent>(&intent)) {
            DUCT_TRY(ApplyPreviewInspectorResult(next, {.intents = {*inspector}}));
        }
    }
    state = std::move(next);
    return Result<void>::Ok();
}

[[nodiscard]] auto BuildScenePageFrame(const EditorUiPreviewWorkspaceState& state)
    -> Result<EditorUiPreviewScenePageFrame> {
    EditorUiPreviewScenePageFrame frame;
    DUCT_TRY_ASSIGN(frame.contextDecks, BuildSceneContextDeckModels(state));
    DUCT_TRY_ASSIGN(frame.hierarchyRows, BuildPreviewHierarchyModel(state));
    DUCT_TRY_ASSIGN(frame.viewport, BuildEditorUiPreviewSceneViewportModel(state));
    frame.inspectorSections = BuildPreviewInspectorSections(state);
    frame.renderedHierarchyTab = state.sceneTab;
    return Result<EditorUiPreviewScenePageFrame>::Ok(std::move(frame));
}

[[nodiscard]] auto BuildScenePageContent(const DrawContext& context,
                                         const EditorUiPreviewScenePageFrame& frame)
    -> EditorWorkspaceScenePage {
    return {
        .model =
            {.selectedTool = context.state.selectedTool,
             .contextDeckOpen = context.state.contextDeckOpen,
             .contextToolbar = BuildSceneContextToolbarModel(context.state),
             .contextDecks = frame.contextDecks,
             .viewport = frame.viewport,
             .hierarchy = {.activeTab =
                               static_cast<EditorSceneHierarchyTab>(frame.renderedHierarchyTab),
                           .rows = frame.hierarchyRows,
                           .filter = context.state.sceneTreeFilters[frame.renderedHierarchyTab],
                           .scrollOffset =
                               context.state.sceneTreeScrollOffsets[frame.renderedHierarchyTab]},
             .inspector = {.identity = {.name = "PR_Duct_Module_01",
                                        .typeLabel = "Static Mesh Actor",
                                        .status = "Static",
                                        .icon = ui_theme::EditorIconRole::EditorMesh,
                                        .locked = true},
                           .sections = frame.inspectorSections,
                           .scrollOffset = context.state.inspectorScroll}},
        .fonts = {.panelTitle = context.typography.panelTitleBinding,
                  .deckSectionTitle = context.typography.deckSectionTitleBinding,
                  .body = context.typography.bodyBinding,
                  .annotation = context.typography.annotationBinding},
        .style = {.contextToolbar = BuildContextToolbarStyle(context),
                  .toolRail = {.surface = context.palette.toolbar,
                               .selectedSurface = context.palette.surfaceSelected,
                               .hoverSurface = context.palette.raisedHover,
                               .pressedSurface = context.palette.inset,
                               .pressedBorder = WithAlpha(context.palette.border, 96),
                               .accent = context.palette.accent,
                               .primaryText = context.palette.text,
                               .secondaryText = context.palette.textSecondary,
                               .mutedText = context.palette.textMuted,
                               .tooltipSurface = WithAlpha(context.palette.popup, 248),
                               .tooltipBorder = WithAlpha(context.palette.borderStrong, 210),
                               .tooltipShortcut = context.palette.accentHigh},
                  .contextDeck = {.panel = context.palette.panel,
                                  .header = context.palette.toolbar,
                                  .headerShadow = context.palette.shadow,
                                  .raised = context.palette.raised,
                                  .raisedHover = context.palette.raisedHover,
                                  .surfaceSelected = context.palette.surfaceSelected,
                                  .control = context.palette.control,
                                  .controlHover = context.palette.controlHover,
                                  .inset = context.palette.inset,
                                  .border = context.palette.border,
                                  .borderStrong = context.palette.borderStrong,
                                  .accent = context.palette.accent,
                                  .accentHigh = context.palette.accentHigh,
                                  .accentBorder = context.palette.accentBorder,
                                  .axisText = {Srgb(186, 96, 96), Srgb(104, 160, 108),
                                               Srgb(98, 130, 186)},
                                  .text = context.palette.text,
                                  .textSecondary = context.palette.textSecondary,
                                  .textMuted = context.palette.textMuted,
                                  .textOnAccent = context.palette.textOnAccent},
                  .viewport = {.canvas = context.palette.canvas,
                               .borderStrong = context.palette.borderStrong,
                               .text = context.palette.text,
                               .textSecondary = context.palette.textSecondary,
                               .textMuted = context.palette.textMuted,
                               .accent = context.palette.accent,
                               .accentHigh = context.palette.accentHigh,
                               .shadow = context.palette.shadow,
                               .success = context.palette.success,
                               .warning = context.palette.warning,
                               .error = context.palette.error},
                  .hierarchy = {.panel = context.palette.browser,
                                .header = context.palette.toolbar,
                                .headerShadow = context.palette.shadow,
                                .inset = context.palette.inset,
                                .border = context.palette.border,
                                .raisedHover = context.palette.raisedHover,
                                .tabSelected = context.palette.surfaceActive,
                                .surfaceSelected = context.palette.surfaceSelected,
                                .accent = context.palette.accent,
                                .text = context.palette.text,
                                .textSecondary = context.palette.textSecondary,
                                .textMuted = context.palette.textMuted},
                  .inspector = {.panel = context.palette.panel,
                                .toolbar = context.palette.toolbar,
                                .inset = context.palette.inset,
                                .border = context.palette.border,
                                .borderStrong = context.palette.borderStrong,
                                .surfaceActive = context.palette.surfaceActive,
                                .raised = context.palette.raised,
                                .headerShadow = context.palette.shadow,
                                .sectionShadow = Srgb(0, 0, 0),
                                .accent = context.palette.accent,
                                .accentHigh = context.palette.accentHigh,
                                .text = context.palette.text,
                                .textSecondary = context.palette.textSecondary,
                                .textMuted = context.palette.textMuted,
                                .axisColors = {Srgb(186, 96, 96), Srgb(104, 160, 108),
                                               Srgb(98, 130, 186)},
                                .meshGradient = {Srgb(101, 112, 113), Srgb(48, 55, 56),
                                                 Srgb(25, 29, 30), Srgb(62, 70, 71)},
                                .materialBase = Srgb(53, 51, 47),
                                .materialMid = Srgb(91, 87, 78),
                                .materialHighlight = Srgb(145, 140, 125),
                                .materialOutline = Srgb(118, 115, 105),
                                .scrollTrack = Srgb(12, 12, 12, 150),
                                .scrollThumb = Srgb(70, 70, 70, 200),
                                .scrollThumbHovered = Srgb(92, 92, 92, 220)}},
    };
}

[[nodiscard]] auto BuildMaterialPageContent(const DrawContext& context)
    -> Result<EditorWorkspaceMaterialPage> {
    auto model = BuildEditorUiPreviewMaterialWorkspaceModel(context.state);
    if (model.IsErr()) {
        return Result<EditorWorkspaceMaterialPage>::Err(std::move(model).TakeError());
    }

    return Result<EditorWorkspaceMaterialPage>::Ok(
        {.model = model.Unwrap(),
         .fonts = {.panelTitle = context.typography.panelTitleBinding,
                   .body = context.typography.bodyBinding,
                   .annotation = context.typography.annotationBinding},
         .style = {.canvas = context.palette.canvas,
                   .panel = context.palette.panel,
                   .toolbar = context.palette.toolbar,
                   .contextToolbar = context.palette.contextToolbar,
                   .raised = context.palette.raised,
                   .raisedHover = context.palette.raisedHover,
                   .inset = context.palette.inset,
                   .popup = context.palette.popup,
                   .border = context.palette.border,
                   .borderStrong = context.palette.borderStrong,
                   .divider = context.palette.divider,
                   .text = context.palette.text,
                   .textSecondary = context.palette.textSecondary,
                   .textMuted = context.palette.textMuted,
                   .accent = context.palette.accent,
                   .accentHigh = context.palette.accentHigh,
                   .accentBorder = context.palette.accentBorder,
                   .surfaceSelected = context.palette.surfaceSelected,
                   .shadow = context.palette.shadow,
                   .success = context.palette.success,
                   .warning = context.palette.warning,
                   .graphCanvas = Srgb(7, 10, 11),
                   .graphLink = Srgb(222, 104, 31),
                   .graphPin = Srgb(231, 117, 39),
                   .previewShadow = Srgb(1, 2, 2, 225),
                   .previewSphereOuter = Srgb(31, 37, 39),
                   .previewSphereMid = Srgb(53, 62, 65),
                   .previewSphereInner = Srgb(77, 89, 92),
                   .previewSphereHighlight = Srgb(151, 163, 165, 145)}});
}

[[nodiscard]] auto BuildAnimationPageContent(const DrawContext& context)
    -> Result<EditorWorkspaceAnimationPage> {
    auto model = BuildEditorUiPreviewAnimationWorkspaceModel(context.state);
    if (model.IsErr()) {
        return Result<EditorWorkspaceAnimationPage>::Err(std::move(model).TakeError());
    }

    return Result<EditorWorkspaceAnimationPage>::Ok(
        {.model = model.Unwrap(),
         .fonts = {.panelTitle = context.typography.panelTitleBinding,
                   .body = context.typography.bodyBinding,
                   .annotation = context.typography.annotationBinding},
         .style = {.canvas = context.palette.canvas,
                   .panel = context.palette.panel,
                   .chrome = context.palette.chrome,
                   .toolbar = context.palette.toolbar,
                   .contextToolbar = context.palette.contextToolbar,
                   .raised = context.palette.raised,
                   .raisedHover = context.palette.raisedHover,
                   .inset = context.palette.inset,
                   .popup = context.palette.popup,
                   .border = context.palette.border,
                   .borderStrong = context.palette.borderStrong,
                   .divider = context.palette.divider,
                   .text = context.palette.text,
                   .textSecondary = context.palette.textSecondary,
                   .textMuted = context.palette.textMuted,
                   .accent = context.palette.accent,
                   .accentHigh = context.palette.accentHigh,
                   .accentBorder = context.palette.accentBorder,
                   .surfaceSelected = context.palette.surfaceSelected,
                   .shadow = context.palette.shadow,
                   .success = context.palette.success,
                   .warning = context.palette.warning,
                   .error = context.palette.error,
                   .previewCanvas = Srgb(7, 10, 11),
                   .rigBoneOuter = Srgb(132, 153, 154),
                   .rigBoneInner = Srgb(78, 93, 95),
                   .curveX = Srgb(226, 91, 91),
                   .curveY = Srgb(103, 201, 110),
                   .curveZ = Srgb(91, 145, 225)}});
}

[[nodiscard]] auto BuildProfilerPageContent(const DrawContext& context)
    -> Result<EditorWorkspaceProfilerPage> {
    auto model = BuildEditorUiPreviewProfilerWorkspaceModel(context.state);
    if (model.IsErr()) {
        return Result<EditorWorkspaceProfilerPage>::Err(std::move(model).TakeError());
    }

    return Result<EditorWorkspaceProfilerPage>::Ok(
        {.model = model.Unwrap(),
         .fonts = {.panelTitle = context.typography.panelTitleBinding,
                   .body = context.typography.bodyBinding,
                   .annotation = context.typography.annotationBinding},
         .style = {.canvas = context.palette.canvas,
                   .panel = context.palette.panel,
                   .toolbar = context.palette.toolbar,
                   .contextToolbar = context.palette.contextToolbar,
                   .raised = context.palette.raised,
                   .raisedHover = context.palette.raisedHover,
                   .inset = context.palette.inset,
                   .popup = context.palette.popup,
                   .border = context.palette.border,
                   .borderStrong = context.palette.borderStrong,
                   .divider = context.palette.divider,
                   .text = context.palette.text,
                   .textSecondary = context.palette.textSecondary,
                   .textMuted = context.palette.textMuted,
                   .accent = context.palette.accent,
                   .accentHigh = context.palette.accentHigh,
                   .surfaceSelected = context.palette.surfaceSelected,
                   .shadow = context.palette.shadow,
                   .success = context.palette.success,
                   .warning = context.palette.warning,
                   .graphCanvas = Srgb(7, 9, 10),
                   .cpuBar = Srgb(189, 115, 58),
                   .gpuBar = Srgb(88, 156, 112),
                   .memoryBar = Srgb(76, 124, 166),
                   .laneColors = {Srgb(181, 104, 52), Srgb(75, 132, 170), Srgb(92, 141, 102),
                                  Srgb(145, 105, 164), Srgb(191, 155, 71)}}});
}
[[nodiscard]] auto BuildWorkTrayContent(const DrawContext& context,
                                        const EditorUiPreviewWorkTrayFrameModel& frame)
    -> Result<EditorWorkspaceWorkTrayContent> {
    const auto* bodyFont = context.typography.BindingForLogicalSize(kFontBody);
    const auto* annotationFont = context.typography.BindingForLogicalSize(kFontAnnotation);
    if (bodyFont == nullptr || annotationFont == nullptr) {
        return Result<EditorWorkspaceWorkTrayContent>::Err(
            ErrorCode::InvalidData, "Work Tray requires its approved font bindings",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto model, frame.Model(context.state));
    return Result<EditorWorkspaceWorkTrayContent>::Ok(
        {.model = model,
         .fonts = {.body = *bodyFont, .annotation = *annotationFont},
         .style = {.tray = {.canvas = context.palette.canvas,
                            .browser = context.palette.browser,
                            .panel = context.palette.panel,
                            .toolbar = context.palette.toolbar,
                            .raised = context.palette.raised,
                            .raisedHover = context.palette.raisedHover,
                            .inset = context.palette.inset,
                            .border = context.palette.border,
                            .borderStrong = context.palette.borderStrong,
                            .divider = context.palette.divider,
                            .shadow = context.palette.shadow,
                            .text = context.palette.text,
                            .textSecondary = context.palette.textSecondary,
                            .textMuted = context.palette.textMuted,
                            .accent = context.palette.accent,
                            .accentHigh = context.palette.accentHigh,
                            .surfaceSelected = context.palette.surfaceSelected,
                            .warning = context.palette.warning,
                            .error = context.palette.error,
                            .success = context.palette.success},
                   .assetBrowser = {.canvas = context.palette.canvas,
                                    .browser = context.palette.browser,
                                    .toolbar = context.palette.toolbar,
                                    .raised = context.palette.raised,
                                    .raisedHover = context.palette.raisedHover,
                                    .control = context.palette.control,
                                    .inset = context.palette.inset,
                                    .thumbnail = context.palette.thumbnail,
                                    .popup = context.palette.popup,
                                    .border = context.palette.border,
                                    .borderStrong = context.palette.borderStrong,
                                    .divider = context.palette.divider,
                                    .text = context.palette.text,
                                    .textSecondary = context.palette.textSecondary,
                                    .textMuted = context.palette.textMuted,
                                    .accent = context.palette.accent,
                                    .accentHigh = context.palette.accentHigh,
                                    .surfaceSelected = context.palette.surfaceSelected,
                                    .folder = Srgb(201, 164, 73),
                                    .meshStrip = Srgb(91, 132, 172, 200),
                                    .prefabStrip = Srgb(79, 163, 160, 200),
                                    .materialBase = Srgb(25, 25, 23),
                                    .materialMid = Srgb(58, 58, 54),
                                    .materialHighlight = Srgb(112, 112, 105),
                                    .textureNeutral = Srgb(66, 61, 53)}}});
}

[[nodiscard]] auto BuildWorkspaceFrameModel(const DrawContext& context)
    -> Result<EditorUiPreviewWorkspaceFrameModel> {
    EditorUiPreviewWorkspaceFrameModel frame;
    switch (context.page) {
    case EditorUiPreviewWorkspacePage::Scene: {
        DUCT_TRY_ASSIGN(frame.page, BuildScenePageFrame(context.state));
        break;
    }
    case EditorUiPreviewWorkspacePage::Materials: {
        DUCT_TRY_ASSIGN(frame.page, BuildMaterialPageContent(context));
        break;
    }
    case EditorUiPreviewWorkspacePage::Animation: {
        DUCT_TRY_ASSIGN(frame.page, BuildAnimationPageContent(context));
        break;
    }
    case EditorUiPreviewWorkspacePage::Profiler: {
        DUCT_TRY_ASSIGN(frame.page, BuildProfilerPageContent(context));
        break;
    }
    default:
        return Result<EditorUiPreviewWorkspaceFrameModel>::Err(
            ErrorCode::InvalidData, "Editor preview workspace page is invalid",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(frame.workTray, BuildEditorUiPreviewWorkTrayFrameModel(context.state));
    return Result<EditorUiPreviewWorkspaceFrameModel>::Ok(std::move(frame));
}

[[nodiscard]] auto BuildPageContent(const DrawContext& context,
                                    const EditorUiPreviewWorkspacePageFrame& frame)
    -> Result<EditorWorkspacePageContent> {
    return std::visit(
        [&](const auto& page) -> Result<EditorWorkspacePageContent> {
            using Page = std::decay_t<decltype(page)>;
            if constexpr (std::is_same_v<Page, EditorUiPreviewScenePageFrame>) {
                return Result<EditorWorkspacePageContent>::Ok(BuildScenePageContent(context, page));
            } else {
                return Result<EditorWorkspacePageContent>::Ok(page);
            }
        },
        frame);
}

[[nodiscard]] auto BuildStatusBarContent(DrawContext& context,
                                         EditorUiPreviewStatusBarFrameModel& frame)
    -> Result<EditorWorkspaceStatusBarContent> {
    DUCT_TRY_ASSIGN(auto selectedToolLabel,
                    EditorSceneWorkspaceToolLabel(context.state.selectedTool));
    DUCT_TRY_ASSIGN(auto model, frame.Model(context.state, context.page, selectedToolLabel));
    return Result<EditorWorkspaceStatusBarContent>::Ok(
        {.model = model,
         .fonts = {.body = context.typography.bodyBinding,
                   .annotation = context.typography.annotationBinding},
         .style = {.chrome = context.palette.chrome,
                   .borderStrong = context.palette.borderStrong,
                   .textSecondary = context.palette.textSecondary,
                   .textMuted = context.palette.textMuted,
                   .textSubdued = Srgb(130, 138, 140),
                   .textStandard = Srgb(170, 177, 179),
                   .textStrong = Srgb(190, 197, 199),
                   .success = context.palette.success,
                   .warning = context.palette.warning,
                   .error = context.palette.error}});
}

[[nodiscard]] auto DrawWorkspaceContextBar(DrawContext& context, const dgui::DguiRect& rect,
                                           const EditorWorkspacePageContent& page,
                                           EditorWorkspaceSurfaceResult& result) -> Result<void> {
    return std::visit(
        [&]<typename Page>(const Page& content) -> Result<void> {
            if constexpr (std::is_same_v<Page, EditorWorkspaceScenePage>) {
                auto model = content.model.contextToolbar;
                model.selectedTool = content.model.selectedTool;
                DUCT_TRY_ASSIGN(
                    auto child,
                    DrawEditorSceneContextToolbar(
                        context.canvas, {.rect = rect,
                                         .model = model,
                                         .fonts = {.body = content.fonts.body,
                                                   .annotation = content.fonts.annotation},
                                         .style = content.style.contextToolbar,
                                         .uiScale = context.coordinateSpace.ToOutput(1.0F),
                                         .interactionEnabled = context.interactionEnabled}));
                AppendSceneIntents(result, child.intents);
            } else if constexpr (std::is_same_v<Page, EditorWorkspaceMaterialPage>) {
                DUCT_TRY_ASSIGN(auto child,
                                DrawEditorMaterialContextBar(
                                    context.canvas, context.dguiContext,
                                    {.contentRect = rect,
                                     .model = content.model,
                                     .fonts = content.fonts,
                                     .style = content.style,
                                     .uiScale = context.coordinateSpace.ToOutput(1.0F),
                                     .interactionEnabled = context.interactionEnabled}));
                AppendSurfaceIntents(result, child.intents);
            } else if constexpr (std::is_same_v<Page, EditorWorkspaceAnimationPage>) {
                DUCT_TRY_ASSIGN(auto child,
                                DrawEditorAnimationContextBar(
                                    context.canvas, context.dguiContext,
                                    {.contentRect = rect,
                                     .model = content.model,
                                     .fonts = content.fonts,
                                     .style = content.style,
                                     .uiScale = context.coordinateSpace.ToOutput(1.0F),
                                     .interactionEnabled = context.interactionEnabled}));
                AppendSurfaceIntents(result, child.intents);
            } else {
                static_assert(std::is_same_v<Page, EditorWorkspaceProfilerPage>);
                DUCT_TRY_ASSIGN(auto child,
                                DrawEditorProfilerContextBar(
                                    context.canvas, context.dguiContext,
                                    {.contentRect = rect,
                                     .model = content.model,
                                     .fonts = content.fonts,
                                     .style = content.style,
                                     .uiScale = context.coordinateSpace.ToOutput(1.0F),
                                     .interactionEnabled = context.interactionEnabled}));
                AppendSurfaceIntents(result, child.intents);
            }
            return Result<void>::Ok();
        },
        page);
}

[[nodiscard]] auto DrawScenePane(dgui::DguiCanvas& canvas, dgui::DguiCanvas& foregroundCanvas,
                                 DrawContext& context, EditorPaneKind kind,
                                 const dgui::DguiRect& rect, const EditorWorkspaceScenePage& page,
                                 EditorWorkspaceSurfaceResult& result) -> Result<void> {
    const float scale = context.coordinateSpace.ToOutput(1.0F);
    switch (kind) {
    case EditorPaneKind::Toolbox: {
        DUCT_TRY_ASSIGN(auto child, DrawEditorToolboxPane(
                                        canvas, foregroundCanvas, context.dguiContext,
                                        {.contentRect = rect,
                                         .model = {.selectedTool = page.model.selectedTool,
                                                   .contextDeckOpen = page.model.contextDeckOpen,
                                                   .contextDecks = page.model.contextDecks},
                                         .fonts = {.panelTitle = page.fonts.panelTitle,
                                                   .deckSectionTitle = page.fonts.deckSectionTitle,
                                                   .body = page.fonts.body,
                                                   .annotation = page.fonts.annotation},
                                         .style = {.toolRail = page.style.toolRail,
                                                   .contextDeck = page.style.contextDeck},
                                         .input = context.inputState,
                                         .uiScale = scale,
                                         .interactionEnabled = context.interactionEnabled}));
        for (auto& intent : child.intents) {
            if (const auto* tool = std::get_if<EditorSelectToolboxToolIntent>(&intent)) {
                result.intents.emplace_back(
                    EditorSceneWorkspaceIntent{EditorSelectSceneToolIntent{tool->tool}});
            } else if (const auto* open =
                           std::get_if<EditorSetToolboxContextDeckOpenIntent>(&intent)) {
                result.intents.emplace_back(
                    EditorSceneWorkspaceIntent{EditorSetSceneContextDeckOpenIntent{open->open}});
            } else if (auto* deck = std::get_if<EditorSceneContextDeckIntent>(&intent)) {
                result.intents.emplace_back(EditorSceneWorkspaceIntent{std::move(*deck)});
            }
        }
        return Result<void>::Ok();
    }
    case EditorPaneKind::SceneViewport: {
        DUCT_TRY_ASSIGN(
            auto child,
            DrawEditorSceneViewportPane(
                canvas, {.contentRect = rect,
                         .metrics = {.quadCellGap = EditorUiPreviewMetrics{}.viewportCellGap},
                         .model = page.model.viewport,
                         .fonts = {.body = page.fonts.body},
                         .style = page.style.viewport,
                         .uiScale = scale,
                         .interactionEnabled = context.interactionEnabled}));
        AppendSceneIntents(result, child.intents);
        return Result<void>::Ok();
    }
    case EditorPaneKind::Hierarchy: {
        DUCT_TRY_ASSIGN(auto child, DrawEditorSceneHierarchy(
                                        canvas, context.dguiContext,
                                        {.rect = rect,
                                         .model = page.model.hierarchy,
                                         .fonts = {.body = page.fonts.body,
                                                   .annotation = page.fonts.annotation},
                                         .style = page.style.hierarchy,
                                         .input = context.inputState,
                                         .uiScale = scale,
                                         .interactionEnabled = context.interactionEnabled}));
        AppendSceneIntents(result, child.intents);
        return Result<void>::Ok();
    }
    case EditorPaneKind::Inspector: {
        DUCT_TRY_ASSIGN(
            auto child,
            DrawEditorInspector(
                canvas, {.rect = rect,
                         .model = page.model.inspector,
                         .fonts = {.body = page.fonts.body, .panelTitle = page.fonts.panelTitle},
                         .style = page.style.inspector,
                         .input = context.inputState,
                         .uiScale = scale,
                         .interactionEnabled = context.interactionEnabled}));
        AppendSceneIntents(result, child.intents);
        return Result<void>::Ok();
    }
    default:
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Scene workspace received a pane from another workspace",
                                 ErrorSubsystem::Editor);
    }
}

[[nodiscard]] auto DrawWorkTrayPane(dgui::DguiCanvas& canvas, DrawContext& context,
                                    EditorPaneKind kind, const dgui::DguiRect& rect,
                                    const EditorWorkspaceWorkTrayContent& workTray,
                                    EditorWorkspaceSurfaceResult& result) -> Result<void> {
    const float scale = context.coordinateSpace.ToOutput(1.0F);
    if (kind == EditorPaneKind::AssetBrowser || kind == EditorPaneKind::MaterialAssetPicker) {
        DUCT_TRY_ASSIGN(auto child,
                        DrawEditorAssetBrowser(canvas, context.dguiContext,
                                               {.rect = rect,
                                                .model = workTray.model.assetBrowser,
                                                .uiState = workTray.model.assetBrowserUiState,
                                                .fonts = {.body = workTray.fonts.body,
                                                          .annotation = workTray.fonts.annotation},
                                                .style = workTray.style.assetBrowser,
                                                .input = context.inputState,
                                                .uiScale = scale,
                                                .interactionEnabled = context.interactionEnabled}));
        AppendWorkTrayIntents(result, child.intents);
        return Result<void>::Ok();
    }
    if (kind == EditorPaneKind::Console) {
        DUCT_TRY_ASSIGN(auto child,
                        DrawEditorConsole(canvas, context.dguiContext,
                                          {.rect = rect,
                                           .model = workTray.model.console,
                                           .fonts = workTray.fonts,
                                           .style = workTray.style.tray,
                                           .input = context.inputState,
                                           .uiScale = scale,
                                           .interactionEnabled = context.interactionEnabled}));
        AppendWorkTrayIntents(result, child.intents);
        return Result<void>::Ok();
    }
    if (kind == EditorPaneKind::OutputLog) {
        DUCT_TRY_ASSIGN(auto child,
                        DrawEditorOutputLog(canvas, context.dguiContext,
                                            {.rect = rect,
                                             .model = workTray.model.outputLog,
                                             .fonts = workTray.fonts,
                                             .style = workTray.style.tray,
                                             .input = context.inputState,
                                             .uiScale = scale,
                                             .interactionEnabled = context.interactionEnabled}));
        AppendWorkTrayIntents(result, child.intents);
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidState,
                             "Work Tray received a pane without a Work Tray surface",
                             ErrorSubsystem::Editor);
}

[[nodiscard]] constexpr auto OwnsPaneContentScrolling(EditorPaneKind kind) noexcept -> bool {
    return kind == EditorPaneKind::Toolbox || kind == EditorPaneKind::Hierarchy ||
           kind == EditorPaneKind::Inspector || kind == EditorPaneKind::AssetBrowser ||
           kind == EditorPaneKind::Console || kind == EditorPaneKind::OutputLog ||
           kind == EditorPaneKind::MaterialAssetPicker;
}

[[nodiscard]] auto CollapsedDockTabLogicalHeight(const DrawContext& context) -> Result<float> {
    const auto* ui = context.dguiContext.Ui();
    const auto* theme = ui != nullptr && ui->theme != nullptr ? ui->theme->Current() : nullptr;
    const float scale = context.coordinateSpace.ToOutput(1.0F);
    if (theme == nullptr || !std::isfinite(scale) || scale <= 0.0F) {
        return Result<float>::Err(ErrorCode::InvalidState,
                                  "Work Tray collapse requires resolved dock chrome metrics",
                                  ErrorSubsystem::Editor);
    }
    const float padding =
        theme->metrics[static_cast<std::size_t>(ui_theme::UiMetricRole::DockTabPadding)];
    const float verticalPadding = std::max(2.0F, padding * 0.5F);
    const float outputHeight = context.typography.bodyBinding.sizePx + verticalPadding * 2.0F;
    if (!std::isfinite(outputHeight) || outputHeight <= 0.0F) {
        return Result<float>::Err(ErrorCode::InvalidState,
                                  "Work Tray dock tab height is invalid",
                                  ErrorSubsystem::Editor);
    }
    return Result<float>::Ok(outputHeight / scale);
}

[[nodiscard]] auto DrawMaterialPane(dgui::DguiCanvas& canvas, dgui::DguiCanvas& foregroundCanvas,
                                    DrawContext& context, EditorPaneKind kind,
                                    const dgui::DguiRect& rect,
                                    const EditorWorkspaceMaterialPage& page,
                                    EditorWorkspaceSurfaceResult& result) -> Result<void> {
    const EditorMaterialPaneSurfaceDesc desc{
        .contentRect = rect,
        .model = page.model,
        .fonts = page.fonts,
        .style = page.style,
        .uiScale = context.coordinateSpace.ToOutput(1.0F),
        .interactionEnabled = context.interactionEnabled,
    };
    switch (kind) {
    case EditorPaneKind::Toolbox: {
        DUCT_TRY_ASSIGN(auto child, DrawEditorMaterialToolboxPane(canvas, foregroundCanvas,
                                                                  context.dguiContext, desc));
        AppendSurfaceIntents(result, child.intents);
        return Result<void>::Ok();
    }
    case EditorPaneKind::MaterialGraph: {
        DUCT_TRY_ASSIGN(auto child, DrawEditorMaterialGraphPane(canvas, context.dguiContext, desc));
        AppendSurfaceIntents(result, child.intents);
        return Result<void>::Ok();
    }
    case EditorPaneKind::MaterialPreview: {
        DUCT_TRY_ASSIGN(auto child,
                        DrawEditorMaterialPreviewPane(canvas, context.dguiContext, desc));
        AppendSurfaceIntents(result, child.intents);
        return Result<void>::Ok();
    }
    case EditorPaneKind::MaterialParameters: {
        DUCT_TRY_ASSIGN(auto child,
                        DrawEditorMaterialParametersPane(canvas, context.dguiContext, desc));
        AppendSurfaceIntents(result, child.intents);
        return Result<void>::Ok();
    }
    case EditorPaneKind::MaterialNodeInspector: {
        DUCT_TRY_ASSIGN(auto child,
                        DrawEditorMaterialNodeInspectorPane(canvas, context.dguiContext, desc));
        AppendSurfaceIntents(result, child.intents);
        return Result<void>::Ok();
    }
    default:
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Materials workspace received a pane from another workspace",
                                 ErrorSubsystem::Editor);
    }
}

[[nodiscard]] auto DrawAnimationPane(dgui::DguiCanvas& canvas, dgui::DguiCanvas& foregroundCanvas,
                                     DrawContext& context, EditorPaneKind kind,
                                     const dgui::DguiRect& rect,
                                     const EditorWorkspaceAnimationPage& page,
                                     EditorWorkspaceSurfaceResult& result) -> Result<void> {
    const EditorAnimationPaneSurfaceDesc desc{
        .contentRect = rect,
        .model = page.model,
        .fonts = page.fonts,
        .style = page.style,
        .uiScale = context.coordinateSpace.ToOutput(1.0F),
        .interactionEnabled = context.interactionEnabled,
    };
    Result<EditorAnimationWorkspaceResult> child = Result<EditorAnimationWorkspaceResult>::Err(
        ErrorCode::InvalidState, "Animation pane kind is invalid", ErrorSubsystem::Editor);
    switch (kind) {
    case EditorPaneKind::Toolbox:
        child = DrawEditorAnimationToolboxPane(canvas, foregroundCanvas, context.dguiContext, desc);
        break;
    case EditorPaneKind::RigPreview:
        child = DrawEditorAnimationRigPreviewPane(canvas, context.dguiContext, desc);
        break;
    case EditorPaneKind::TrackList:
        child = DrawEditorAnimationTrackListPane(canvas, context.dguiContext, desc);
        break;
    case EditorPaneKind::Timeline:
        child = DrawEditorAnimationTimelinePane(canvas, context.dguiContext, desc);
        break;
    case EditorPaneKind::CurveEditor:
        child = DrawEditorAnimationCurveEditorPane(canvas, context.dguiContext, desc);
        break;
    case EditorPaneKind::KeyInspector:
        child = DrawEditorAnimationKeyInspectorPane(canvas, context.dguiContext, desc);
        break;
    default:
        break;
    }
    if (child.IsErr()) {
        return Result<void>::Err(std::move(child).TakeError());
    }
    auto value = std::move(child).Unwrap();
    AppendSurfaceIntents(result, value.intents);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawProfilerPane(dgui::DguiCanvas& canvas, dgui::DguiCanvas& foregroundCanvas,
                                    DrawContext& context, EditorPaneKind kind,
                                    const dgui::DguiRect& rect,
                                    const EditorWorkspaceProfilerPage& page,
                                    EditorWorkspaceSurfaceResult& result) -> Result<void> {
    const EditorProfilerPaneSurfaceDesc desc{
        .contentRect = rect,
        .model = page.model,
        .fonts = page.fonts,
        .style = page.style,
        .uiScale = context.coordinateSpace.ToOutput(1.0F),
        .interactionEnabled = context.interactionEnabled,
    };
    Result<EditorProfilerWorkspaceResult> child = Result<EditorProfilerWorkspaceResult>::Err(
        ErrorCode::InvalidState, "Profiler pane kind is invalid", ErrorSubsystem::Editor);
    switch (kind) {
    case EditorPaneKind::Toolbox:
        child = DrawEditorProfilerToolboxPane(canvas, foregroundCanvas, context.dguiContext, desc);
        break;
    case EditorPaneKind::FrameGraph:
        child = DrawEditorProfilerFrameGraphPane(canvas, context.dguiContext, desc);
        break;
    case EditorPaneKind::ThreadTimeline:
        child = DrawEditorProfilerThreadTimelinePane(canvas, context.dguiContext, desc);
        break;
    case EditorPaneKind::Hotspots:
        child = DrawEditorProfilerHotspotsPane(canvas, context.dguiContext, desc);
        break;
    case EditorPaneKind::FrameInspector:
        child = DrawEditorProfilerFrameInspectorPane(canvas, context.dguiContext, desc);
        break;
    default:
        break;
    }
    if (child.IsErr()) {
        return Result<void>::Err(std::move(child).TakeError());
    }
    auto value = std::move(child).Unwrap();
    AppendSurfaceIntents(result, value.intents);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawPreviewPaneContent(dgui::DguiCanvas& canvas,
                                          dgui::DguiCanvas& foregroundCanvas, DrawContext& context,
                                          EditorPaneKind kind, const dgui::DguiRect& rect,
                                          const EditorWorkspacePageContent& page,
                                          const EditorWorkspaceWorkTrayContent& workTray,
                                          EditorWorkspaceSurfaceResult& result) -> Result<void> {
    if (kind == EditorPaneKind::AssetBrowser || kind == EditorPaneKind::Console ||
        kind == EditorPaneKind::OutputLog || kind == EditorPaneKind::MaterialAssetPicker) {
        return DrawWorkTrayPane(canvas, context, kind, rect, workTray, result);
    }
    return std::visit(
        [&]<typename Page>(const Page& content) -> Result<void> {
            if constexpr (std::is_same_v<Page, EditorWorkspaceScenePage>) {
                return DrawScenePane(canvas, foregroundCanvas, context, kind, rect, content,
                                     result);
            } else if constexpr (std::is_same_v<Page, EditorWorkspaceMaterialPage>) {
                return DrawMaterialPane(canvas, foregroundCanvas, context, kind, rect, content,
                                        result);
            } else if constexpr (std::is_same_v<Page, EditorWorkspaceAnimationPage>) {
                return DrawAnimationPane(canvas, foregroundCanvas, context, kind, rect, content,
                                         result);
            } else {
                static_assert(std::is_same_v<Page, EditorWorkspaceProfilerPage>);
                return DrawProfilerPane(canvas, foregroundCanvas, context, kind, rect, content,
                                        result);
            }
        },
        page);
}

[[nodiscard]] auto PaneForDocumentSelection(const EditorUiPreviewDocking& docking,
                                            EditorWorkspaceKind workspace, EditorPaneKind kind)
    -> Result<dgui::DguiDockPaneId> {
    DUCT_TRY_ASSIGN(auto pane, FindPreviewPane(docking, workspace, kind));
    return Result<dgui::DguiDockPaneId>::Ok(pane.get().dockPane);
}

[[nodiscard]] auto SynchronizeRequestedDocument(EditorUiPreviewDocking& docking,
                                                EditorWorkspaceKind workspace,
                                                const EditorUiPreviewWorkspaceState& state)
    -> Result<void> {
    switch (workspace) {
    case EditorWorkspaceKind::Scene: {
        if (state.trayTab > 2) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Preview Work Tray selection is invalid",
                                     ErrorSubsystem::Editor);
        }
        constexpr std::array kinds{EditorPaneKind::AssetBrowser, EditorPaneKind::Console,
                                   EditorPaneKind::OutputLog};
        DUCT_TRY_ASSIGN(auto pane,
                        PaneForDocumentSelection(docking, workspace, kinds[state.trayTab]));
        return docking.SetActiveDocument(workspace, scene_preset_nodes::Bottom, pane);
    }
    case EditorWorkspaceKind::Materials: {
        const auto kind = state.materialView == 0 ? EditorPaneKind::MaterialGraph
                                                  : EditorPaneKind::MaterialPreview;
        DUCT_TRY_ASSIGN(auto pane, PaneForDocumentSelection(docking, workspace, kind));
        return docking.SetActiveDocument(workspace, materials_preset_nodes::Documents, pane);
    }
    case EditorWorkspaceKind::Animation: {
        const auto kind =
            state.animationView == 0 ? EditorPaneKind::Timeline : EditorPaneKind::CurveEditor;
        DUCT_TRY_ASSIGN(auto pane, PaneForDocumentSelection(docking, workspace, kind));
        return docking.SetActiveDocument(workspace, animation_preset_nodes::TimelineDocuments,
                                         pane);
    }
    case EditorWorkspaceKind::Profiler:
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidState, "Preview workspace kind is invalid",
                             ErrorSubsystem::Editor);
}

[[nodiscard]] auto ActiveTab(const dgui::DguiDockTopologySnapshot& topology,
                             dgui::DguiDockSemanticNodeId node) noexcept
    -> std::optional<dgui::DguiDockPaneId> {
    const auto* found = FindTopologyNode(topology, node);
    if (found == nullptr) {
        return std::nullopt;
    }
    const auto* leaf = std::get_if<dgui::DguiDockLeafNode>(&found->content);
    return leaf == nullptr ? std::nullopt : leaf->activeTab;
}

[[nodiscard]] auto SynchronizeObservedDocument(const EditorUiPreviewDocking& docking,
                                               EditorWorkspaceKind workspace,
                                               const dgui::DguiDockTopologySnapshot& topology,
                                               EditorUiPreviewWorkspaceState& state)
    -> Result<void> {
    std::optional<dgui::DguiDockPaneId> active;
    switch (workspace) {
    case EditorWorkspaceKind::Scene:
        active = ActiveTab(topology, scene_preset_nodes::Bottom);
        break;
    case EditorWorkspaceKind::Materials:
        active = ActiveTab(topology, materials_preset_nodes::Documents);
        break;
    case EditorWorkspaceKind::Animation:
        active = ActiveTab(topology, animation_preset_nodes::TimelineDocuments);
        break;
    case EditorWorkspaceKind::Profiler:
        return Result<void>::Ok();
    }
    if (!active.has_value()) {
        return Result<void>::Ok();
    }

    if (workspace == EditorWorkspaceKind::Scene) {
        constexpr std::array kinds{EditorPaneKind::AssetBrowser, EditorPaneKind::Console,
                                   EditorPaneKind::OutputLog};
        for (std::size_t index = 0; index < kinds.size(); ++index) {
            DUCT_TRY_ASSIGN(auto pane, PaneForDocumentSelection(docking, workspace, kinds[index]));
            if (pane == *active) {
                state.trayTab = index;
                return Result<void>::Ok();
            }
        }
    } else if (workspace == EditorWorkspaceKind::Materials) {
        DUCT_TRY_ASSIGN(auto graph, PaneForDocumentSelection(docking, workspace,
                                                             EditorPaneKind::MaterialGraph));
        DUCT_TRY_ASSIGN(auto preview, PaneForDocumentSelection(docking, workspace,
                                                               EditorPaneKind::MaterialPreview));
        if (*active == graph) {
            state.materialView = static_cast<std::size_t>(EditorMaterialWorkspaceView::Graph);
        } else if (*active == preview) {
            state.materialView = static_cast<std::size_t>(EditorMaterialWorkspaceView::Preview);
        }
    } else if (workspace == EditorWorkspaceKind::Animation) {
        DUCT_TRY_ASSIGN(auto timeline,
                        PaneForDocumentSelection(docking, workspace, EditorPaneKind::Timeline));
        DUCT_TRY_ASSIGN(auto curves,
                        PaneForDocumentSelection(docking, workspace, EditorPaneKind::CurveEditor));
        if (*active == timeline) {
            state.animationView = static_cast<std::size_t>(EditorAnimationWorkspaceView::DopeSheet);
        } else if (*active == curves) {
            state.animationView =
                static_cast<std::size_t>(EditorAnimationWorkspaceView::CurveEditor);
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawDockedWorkspace(dgui::DguiFrame& dguiFrame, DrawContext& context,
                                       EditorUiPreviewDocking& docking,
                                       EditorWorkspaceKind workspaceKind,
                                       const dgui::DguiRect& hostRect,
                                       const EditorWorkspacePageContent& page,
                                       const EditorWorkspaceWorkTrayContent& workTray,
                                       EditorWorkspaceSurfaceResult& result) -> Result<void> {
    const float scale = context.coordinateSpace.ToOutput(1.0F);
    DUCT_TRY(docking.ActivateWorkspace(workspaceKind));
    DUCT_TRY(docking.SetToolboxExpanded(workspaceKind, context.state.contextDeckOpen));
    DUCT_TRY(docking.EnsurePreset(workspaceKind,
                                  {.x = hostRect.Width() / scale, .y = hostRect.Height() / scale}));
    if (workspaceKind == EditorWorkspaceKind::Scene) {
        DUCT_TRY_ASSIGN(auto collapsedTabHeight, CollapsedDockTabLogicalHeight(context));
        DUCT_TRY(docking.SynchronizeWorkTrayOpen(workspaceKind, context.state.trayOpen, scale,
                                                collapsedTabHeight));
    }
    DUCT_TRY(SynchronizeRequestedDocument(docking, workspaceKind, context.state));

    DUCT_TRY_ASSIGN(auto workspaceRef, docking.Workspace(workspaceKind));
    auto& workspace = workspaceRef.get();
    if (!workspace.topology.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Preview workspace preset did not produce a topology",
                                 ErrorSubsystem::Editor);
    }
    const auto inputTopology = *workspace.topology;
    DUCT_TRY(dgui::SetCursorScreenPosition(context.dguiContext, hostRect.min));
    DUCT_TRY_ASSIGN(auto host, docking.DockRuntime().BeginHost(
                                   context.dguiContext,
                                   {.id = workspace.dockHost,
                                    .stableId = StableDockHostId(workspaceKind),
                                    .size = {.x = hostRect.Width(), .y = hostRect.Height()},
                                    .topology = inputTopology,
                                    .tabFont = context.typography.bodyBinding,
                                    .topologyRevision = workspace.topologyRevision,
                                    .initializeNativeTopology = true,
                                    .captureTopology = true}));

    std::optional<dgui::DguiDockPaneId> collapsedWorkTrayTabPressed;
    std::optional<EditorPaneInstanceId> closeRequested;
    for (const auto paneRef : docking.Panes(workspaceKind)) {
        const auto& pane = paneRef.get();
        DUCT_TRY_ASSIGN(auto definitionRef, docking.PaneRuntime().Catalog().Definition(pane.kind));
        const auto& definition = definitionRef.get();
        const auto topologyPane =
            std::ranges::find(inputTopology.panes, pane.dockPane, &dgui::DguiDockPaneTopology::id);
        const std::optional<dgui::DguiDockSemanticNodeId> semanticNode =
            topologyPane == inputTopology.panes.end() ? std::nullopt : topologyPane->semanticNode;
        const std::string stableWindowId =
            definition.stableName + "." + std::to_string(pane.dockPane.Value());
        DUCT_TRY_ASSIGN(auto paneScope,
                        docking.DockRuntime().BeginPane(
                            context.dguiContext,
                            {.host = workspace.dockHost,
                             .id = pane.dockPane,
                             .semanticNode = semanticNode,
                             .title = definition.title,
                             .stableWindowId = stableWindowId,
                             .iconRole = definition.icon,
                             .scrollOwner = OwnsPaneContentScrolling(pane.kind)
                                                ? dgui::DguiDockPaneScrollOwner::PaneContent
                                                : dgui::DguiDockPaneScrollOwner::NativeWindow,
                             .iconOnlyWhenDocked = pane.kind == EditorPaneKind::Toolbox &&
                                                   !context.state.contextDeckOpen,
                             .floatingCloseButton = definition.canClose}));
        const bool collapsedWorkTray = workspaceKind == EditorWorkspaceKind::Scene &&
                                       semanticNode == std::optional{scene_preset_nodes::Bottom} &&
                                       !context.state.trayOpen;
        if (collapsedWorkTray && paneScope.FrameResult().tabPressed) {
            collapsedWorkTrayTabPressed = pane.dockPane;
        }
        if (paneScope.FrameResult().visible && !collapsedWorkTray) {
            DUCT_TRY_ASSIGN(auto paneCanvas, dgui::DguiCanvas::Create(dguiFrame));
            DUCT_TRY_ASSIGN(auto paneForeground,
                            dgui::DguiCanvas::Create(dguiFrame, dgui::DguiCanvasLayer::Foreground));
            DUCT_TRY(DrawPreviewPaneContent(paneCanvas, paneForeground, context, pane.kind,
                                            paneScope.FrameResult().contentRect, page, workTray,
                                            result));
        }
        DUCT_TRY_ASSIGN(auto paneResult, paneScope.End());
        if (paneResult.closeRequested) {
            closeRequested = pane.id;
        }
    }
    if (workspaceKind == EditorWorkspaceKind::Scene) {
        DUCT_TRY_ASSIGN(auto accessory,
                        docking.DockRuntime().SubmitTabWellAccessory(
                            context.dguiContext, {.host = workspace.dockHost,
                                                  .semanticNode = scene_preset_nodes::Bottom,
                                                  .id = {.value = "editor.scene.work_tray.toggle"},
                                                  .width = 22.0F * scale,
                                                  .rightInset = 3.0F * scale,
                                                  .disabled = !context.interactionEnabled}));
        if (accessory.visible) {
            DUCT_TRY_ASSIGN(auto accessoryCanvas,
                            dgui::DguiCanvas::Create(dguiFrame, dgui::DguiCanvasLayer::Foreground));
            if (accessory.interaction.hovered) {
                DUCT_TRY(accessoryCanvas.AddRectFilled(accessory.accessoryRect.min,
                                                       accessory.accessoryRect.max,
                                                       context.palette.raisedHover, 1.5F * scale));
            }
            const float centerX =
                (accessory.accessoryRect.min.x + accessory.accessoryRect.max.x) * 0.5F;
            const float centerY =
                (accessory.accessoryRect.min.y + accessory.accessoryRect.max.y) * 0.5F;
            const float halfWidth = 4.0F * scale;
            const float halfHeight = 2.5F * scale;
            const float tipY = centerY + (context.state.trayOpen ? halfHeight : -halfHeight);
            const float edgeY = centerY + (context.state.trayOpen ? -halfHeight : halfHeight);
            const auto chevron =
                accessory.interaction.hovered ? context.palette.text : context.palette.textMuted;
            DUCT_TRY(accessoryCanvas.AddLine({.x = centerX - halfWidth, .y = edgeY},
                                             {.x = centerX, .y = tipY}, chevron, 1.5F * scale));
            DUCT_TRY(accessoryCanvas.AddLine({.x = centerX, .y = tipY},
                                             {.x = centerX + halfWidth, .y = edgeY}, chevron,
                                             1.5F * scale));
        }
        if (accessory.interaction.pressed && context.interactionEnabled) {
            result.intents.emplace_back(EditorWorkTrayRegionIntent{EditorWorkTrayIntent{
                EditorSetWorkTrayOpenIntent{.open = !context.state.trayOpen}}});
        } else if (collapsedWorkTrayTabPressed.has_value() && context.interactionEnabled) {
            result.intents.emplace_back(EditorWorkTrayRegionIntent{
                EditorWorkTrayIntent{EditorSetWorkTrayOpenIntent{.open = true}}});
        }
    }
    DUCT_TRY(host.End());

    DUCT_TRY_ASSIGN(auto observed, docking.DockRuntime().Topology(workspace.dockHost));
    if (collapsedWorkTrayTabPressed.has_value()) {
        const auto bottom =
            std::ranges::find(observed.nodes, scene_preset_nodes::Bottom,
                              &dgui::DguiDockSemanticNode::id);
        auto* leaf = bottom != observed.nodes.end()
                         ? std::get_if<dgui::DguiDockLeafNode>(&bottom->content)
                         : nullptr;
        if (leaf == nullptr ||
            std::ranges::find(leaf->tabs, *collapsedWorkTrayTabPressed) == leaf->tabs.end()) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Collapsed Work Tray click did not target one of its tabs",
                                     ErrorSubsystem::Editor);
        }
        leaf->activeTab = *collapsedWorkTrayTabPressed;
    }
    DUCT_TRY(SynchronizeObservedDocument(docking, workspaceKind, observed, context.state));
    if (closeRequested.has_value()) {
        DUCT_TRY(docking.ObserveTopology(workspaceKind, observed));
        DUCT_TRY(docking.ClosePane(workspaceKind, *closeRequested, observed));
    } else {
        DUCT_TRY(docking.ObserveTopology(workspaceKind, std::move(observed)));
    }
    DUCT_TRY_ASSIGN(auto events, docking.DockRuntime().ConsumeTopologyEvents(workspace.dockHost));
    static_cast<void>(events);
    return Result<void>::Ok();
}

[[nodiscard]] auto
ApplyWorkspaceSurfaceResult(EditorUiPreviewWorkspaceState& state,
                            const EditorUiPreviewWorkspacePageFrame& renderedPage,
                            const EditorWorkspaceSurfaceResult& result) -> Result<void> {
    auto next = state;
    for (const EditorWorkspaceSurfaceIntent& intent : result.intents) {
        if (const auto* scene = std::get_if<EditorSceneWorkspaceIntent>(&intent)) {
            const auto* frame = std::get_if<EditorUiPreviewScenePageFrame>(&renderedPage);
            if (frame == nullptr) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Editor Workspace returned a Scene intent for another active page",
                    ErrorSubsystem::Editor);
            }
            DUCT_TRY(ApplySceneWorkspaceResult(next, frame->renderedHierarchyTab,
                                               frame->hierarchyRows,
                                               EditorSceneWorkspaceResult{.intents = {*scene}}));
        } else if (const auto* material = std::get_if<EditorMaterialWorkspaceIntent>(&intent)) {
            if (!std::holds_alternative<EditorWorkspaceMaterialPage>(renderedPage)) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Editor Workspace returned a Material intent for another active page",
                    ErrorSubsystem::Editor);
            }
            DUCT_TRY(ApplyEditorUiPreviewMaterialWorkspaceResult(
                next, EditorMaterialWorkspaceResult{.intents = {*material}}));
        } else if (const auto* animation = std::get_if<EditorAnimationWorkspaceIntent>(&intent)) {
            if (!std::holds_alternative<EditorWorkspaceAnimationPage>(renderedPage)) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Editor Workspace returned an Animation intent for another active page",
                    ErrorSubsystem::Editor);
            }
            DUCT_TRY(ApplyEditorUiPreviewAnimationWorkspaceResult(
                next, EditorAnimationWorkspaceResult{.intents = {*animation}}));
        } else if (const auto* profiler = std::get_if<EditorProfilerWorkspaceIntent>(&intent)) {
            if (!std::holds_alternative<EditorWorkspaceProfilerPage>(renderedPage)) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Editor Workspace returned a Profiler intent for another active page",
                    ErrorSubsystem::Editor);
            }
            DUCT_TRY(ApplyEditorUiPreviewProfilerWorkspaceResult(
                next, EditorProfilerWorkspaceResult{.intents = {*profiler}}));
        } else if (const auto* workTray = std::get_if<EditorWorkTrayRegionIntent>(&intent)) {
            DUCT_TRY(ApplyEditorUiPreviewWorkTrayRegionResult(
                next, EditorWorkTrayRegionResult{.intents = {*workTray}}));
        }
    }
    state = std::move(next);
    return Result<void>::Ok();
}

} // namespace

auto DrawEditorUiPreviewWorkspace(dgui::DguiFrame& dguiFrame, const EditorUiPreviewLayout& layout,
                                  EditorUiPreviewWorkspacePage page, float uiScale,
                                  bool interactionEnabled, EditorUiPreviewSession& session)
    -> Result<void> {
    auto& state = session.workspace;
    auto canvasResult = dgui::DguiCanvas::Create(dguiFrame);
    if (canvasResult.IsErr()) {
        return Result<void>::Err(std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto foregroundCanvasResult =
        dgui::DguiCanvas::Create(dguiFrame, dgui::DguiCanvasLayer::Foreground);
    if (foregroundCanvasResult.IsErr()) {
        return Result<void>::Err(std::move(foregroundCanvasResult).TakeError());
    }
    auto foregroundCanvas = std::move(foregroundCanvasResult).Unwrap();
    auto typographyResult = ResolveEditorUiPreviewTypography(dguiFrame.Context());
    if (typographyResult.IsErr()) {
        return Result<void>::Err(std::move(typographyResult).TakeError());
    }
    const auto typography = typographyResult.Unwrap();
    auto paletteResult = ResolveWorkspacePalette(dguiFrame);
    if (paletteResult.IsErr()) {
        return Result<void>::Err(std::move(paletteResult).TakeError());
    }
    const auto palette = paletteResult.Unwrap();
    auto inputStateResult = dgui::QueryInputState(dguiFrame.Context());
    if (inputStateResult.IsErr()) {
        return Result<void>::Err(std::move(inputStateResult).TakeError());
    }
    auto coordinateSpace = EditorUiPreviewCoordinateSpace::Create(uiScale);
    if (coordinateSpace.IsErr()) {
        return Result<void>::Err(std::move(coordinateSpace).TakeError());
    }
    DrawContext context{
        .coordinateSpace = coordinateSpace.Unwrap(),
        .canvas = canvas,
        .foregroundCanvas = foregroundCanvas,
        .dguiContext = dguiFrame.Context(),
        .inputState = inputStateResult.Unwrap(),
        .typography = typography,
        .palette = palette,
        .state = state,
        .page = page,
        .interactionEnabled = interactionEnabled,
    };

    DUCT_TRY_ASSIGN(auto frame, BuildWorkspaceFrameModel(context));
    DUCT_TRY_ASSIGN(auto pageContent, BuildPageContent(context, frame.page));
    DUCT_TRY_ASSIGN(auto workTrayContent, BuildWorkTrayContent(context, frame.workTray));
    DUCT_TRY_ASSIGN(auto statusBarContent, BuildStatusBarContent(context, frame.statusBar));

    if (!session.docking) {
        DUCT_TRY_ASSIGN(auto docking, EditorUiPreviewDocking::Create());
        session.docking = std::make_unique<EditorUiPreviewDocking>(std::move(docking));
    }

    const dgui::DguiRect workspaceBackground =
        ToOutputRect(context.coordinateSpace, layout.workspaceBackground);
    DUCT_TRY(context.canvas.AddRectFilled(workspaceBackground.min, workspaceBackground.max,
                                          context.palette.canvas));

    EditorWorkspaceSurfaceResult drawn;
    DUCT_TRY(DrawWorkspaceContextBar(
        context, ToOutputRect(context.coordinateSpace, layout.contextToolbar), pageContent, drawn));

    const dgui::DguiRect hostRect{
        .min = {.x = workspaceBackground.min.x,
                .y = context.coordinateSpace.ToOutput(layout.toolRail.y)},
        .max = {.x = workspaceBackground.max.x,
                .y = context.coordinateSpace.ToOutput(layout.statusBar.y)},
    };
    DUCT_TRY(DrawDockedWorkspace(dguiFrame, context, *session.docking, ToWorkspaceKind(page),
                                 hostRect, pageContent, workTrayContent, drawn));

    DUCT_TRY(DrawEditorStatusBar(
        context.canvas, {.layout = {.rect = ToOutputRect(context.coordinateSpace, layout.statusBar),
                                    .topBorderY = std::floor(layout.statusBar.y) * uiScale},
                         .model = statusBarContent.model,
                         .fonts = statusBarContent.fonts,
                         .style = statusBarContent.style,
                         .uiScale = uiScale}));
    return ApplyWorkspaceSurfaceResult(context.state, frame.page, drawn);
}

} // namespace duct::editor
