#include "editor_workspace_composition.h"

#include "editor_pane_context.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_surfaces/editor_surface_availability.h"
#include "engine/ui/editor_widgets/duct_dock_tab_style.h"
#include "engine/ui/editor_widgets/duct_tab.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <string>
#include <string_view>

namespace duct::editor {

namespace {

constexpr float kTabLabelReservedWidth = 36.0F;

template <typename T> [[nodiscard]] auto CompositionError(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto ToDguiRect(const EditorWorkspaceLogicalRect& rect) noexcept -> dgui::DguiRect {
    return {
        .min = {.x = rect.x, .y = rect.y},
        .max = {.x = rect.x + rect.width, .y = rect.y + rect.height},
    };
}

[[nodiscard]] auto IsFiniteNonEmptyRect(const EditorWorkspaceLogicalRect& rect) noexcept -> bool {
    return std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.width) &&
           std::isfinite(rect.height) && rect.width > 0.0F && rect.height > 0.0F;
}

[[nodiscard]] auto FindNode(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId nodeId)
    -> const EditorWorkspaceNode* {
    const auto found = std::ranges::find(layout.nodes.Nodes(), nodeId, &EditorWorkspaceNode::id);
    return found == layout.nodes.Nodes().end() ? nullptr : &*found;
}

[[nodiscard]] auto FindNodeGeometry(const EditorWorkspaceGeometry& geometry,
                                    EditorWorkspaceNodeId nodeId)
    -> const EditorWorkspaceNodeGeometry* {
    const auto found =
        std::ranges::find(geometry.tree.nodes, nodeId, &EditorWorkspaceNodeGeometry::nodeId);
    return found == geometry.tree.nodes.end() ? nullptr : &*found;
}

[[nodiscard]] auto ResolveColor(const ui_theme::UiThemeRuntimeStore& theme,
                                ui_theme::UiColorRole role) -> Result<dgui::DguiColor> {
    DUCT_TRY_ASSIGN(auto color, ui_theme::TryColor(theme, role));
    return Result<dgui::DguiColor>::Ok(dgui::PackColor(color));
}

struct CompositionContext {
    const EditorWorkspaceFrameDesc& desc;
    dgui::DguiCanvas& canvas;
    dgui::DguiCanvas& foregroundCanvas;
    const ui_theme::UiThemeRuntimeStore& theme;
    const editor_widgets::DuctDockTabStyle& tabStyle;
    dgui::DguiColor workspaceBackdrop = 0;
};

[[nodiscard]] auto DrawUnavailablePane(const CompositionContext& context,
                                       const EditorWorkspaceLogicalRect& contentRect,
                                       EditorSurfaceAvailability availability) -> Result<void> {
    DUCT_TRY_ASSIGN(auto titleFont,
                    ui_theme::TryFont(context.theme, ui_theme::UiFontRole::PanelTitle));
    DUCT_TRY_ASSIGN(auto bodyFont, ui_theme::TryFont(context.theme, ui_theme::UiFontRole::Body));
    DUCT_TRY_ASSIGN(auto background,
                    ResolveColor(context.theme, ui_theme::UiColorRole::SurfaceInset));
    DUCT_TRY_ASSIGN(auto titleColor,
                    ResolveColor(context.theme, ui_theme::UiColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(auto reasonColor,
                    ResolveColor(context.theme, ui_theme::UiColorRole::TextSecondary));
    return DrawEditorUnavailableSurface(context.canvas, {.rect = ToDguiRect(contentRect),
                                                         .availability = availability,
                                                         .titleFont = titleFont,
                                                         .bodyFont = bodyFont,
                                                         .background = background,
                                                         .titleColor = titleColor,
                                                         .reasonColor = reasonColor,
                                                         .uiScale = context.desc.uiScale});
}

[[nodiscard]] auto DrawPaneContent(const CompositionContext& context,
                                   const EditorPaneDescriptor& descriptor,
                                   const EditorWorkspaceLogicalRect& contentRect,
                                   EditorSurfaceAvailability availability) -> Result<void> {
    if (availability.state == EditorSurfaceAvailabilityState::Unavailable) {
        return DrawUnavailablePane(context, contentRect, availability);
    }

    const auto dguiRect = ToDguiRect(contentRect);
    DUCT_TRY_ASSIGN(auto canvasClip,
                    context.canvas.BeginClipScope({.min = dguiRect.min, .max = dguiRect.max}));
    DUCT_TRY_ASSIGN(auto foregroundClip, context.foregroundCanvas.BeginClipScope(
                                             {.min = dguiRect.min, .max = dguiRect.max}));
    auto drawn = descriptor.provider->Draw({
        .canvas = context.canvas,
        .foregroundCanvas = context.foregroundCanvas,
        .dguiContext = context.desc.frame.Context(),
        .contentRect = contentRect,
        .presentation = {},
        .uiScale = context.desc.uiScale,
        .interactionEnabled = context.desc.interactionEnabled,
    });
    auto foregroundEnded = foregroundClip.End();
    auto canvasEnded = canvasClip.End();
    if (drawn.IsErr()) {
        return Result<void>::Err(std::move(drawn).TakeError());
    }
    if (foregroundEnded.IsErr()) {
        return Result<void>::Err(std::move(foregroundEnded).TakeError());
    }
    if (canvasEnded.IsErr()) {
        return Result<void>::Err(std::move(canvasEnded).TakeError());
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawPaneGroup(const CompositionContext& context, EditorWorkspaceNodeId nodeId,
                                 const EditorWorkspacePaneGroup& group,
                                 const EditorWorkspaceLogicalRect& groupRect) -> Result<void> {
    if (group.tabs.empty() || groupRect.height <= context.tabStyle.tabHeight) {
        return CompositionError<void>(
            "Workspace Pane group requires room for its Tab strip and content");
    }

    const EditorWorkspaceLogicalRect stripRect{
        .x = groupRect.x,
        .y = groupRect.y,
        .width = groupRect.width,
        .height = context.tabStyle.tabHeight,
    };
    const auto dguiStripRect = ToDguiRect(stripRect);
    DUCT_TRY_ASSIGN(auto tabStrip,
                    editor_widgets::BuildDuctDockTabStripLayout(
                        {.stripRect = dguiStripRect, .tabCount = group.tabs.size()}));
    static_cast<void>(tabStrip);

    DUCT_TRY_ASSIGN(auto backdrop, ResolveColor(context.theme, context.tabStyle.backdropRole));
    DUCT_TRY(context.canvas.AddRectFilled(dguiStripRect.min, dguiStripRect.max, backdrop));

    const float tabWidth = stripRect.width / static_cast<float>(group.tabs.size());
    const float labelWidth =
        std::max(0.0F, tabWidth - kTabLabelReservedWidth * context.desc.uiScale);
    EditorSurfaceAvailability activeAvailability{};
    const EditorPaneDescriptor* activeDescriptor = nullptr;
    float tabX = stripRect.x;
    for (std::size_t index = 0; index < group.tabs.size(); ++index) {
        const auto& pane = group.tabs[index];
        DUCT_TRY_ASSIGN(auto descriptorResult, context.desc.paneRegistry.Find(pane));
        const auto& descriptor = descriptorResult.get();
        DUCT_TRY_ASSIGN(auto availability,
                        descriptor.provider->EvaluateAvailability(
                            {.frameSerial = context.desc.frame.HostToken().Serial()}));
        DUCT_TRY(ValidateEditorSurfaceAvailability(availability));

        const bool active = pane == group.activePane;
        if (active) {
            activeDescriptor = &descriptor;
            activeAvailability = availability;
        }
        const float nextTabX =
            index + 1U == group.tabs.size() ? stripRect.x + stripRect.width : tabX + tabWidth;
        DUCT_TRY_ASSIGN(auto label,
                        context.canvas.ElideText(context.tabStyle.font, descriptor.title,
                                                 labelWidth, dgui::DguiTextElideMode::End));
        const std::string_view visibleLabel =
            label.text.empty() ? std::string_view{"…"} : std::string_view{label.text};
        const std::string tabId = "editor.workspace.pane_tab." + std::to_string(nodeId.Value()) +
                                  "." + descriptor.stableKey.value;
        DUCT_TRY_ASSIGN(auto clip,
                        context.canvas.BeginClipScope(
                            {.min = {.x = tabX, .y = stripRect.y},
                             .max = {.x = nextTabX, .y = stripRect.y + stripRect.height}}));
        DUCT_TRY_ASSIGN(
            auto tab,
            editor_widgets::DuctTab(
                context.desc.frame.Context(), context.canvas,
                {.id = {.value = tabId},
                 .rect = {.min = {.x = tabX, .y = stripRect.y},
                          .max = {.x = nextTabX, .y = stripRect.y + stripRect.height}},
                 .label = visibleLabel,
                 .kind = editor_widgets::DuctTabKind::Basic,
                 .fontRole = ui_theme::UiFontRole::Ui,
                 .icon = descriptor.icon,
                 .selected = active,
                 .disabled = availability.state == EditorSurfaceAvailabilityState::Unavailable,
                 .interactionEnabled = false,
                 .scale = context.desc.uiScale}));
        static_cast<void>(tab);
        DUCT_TRY(clip.End());
        tabX = nextTabX;
    }

    if (activeDescriptor == nullptr) {
        return CompositionError<void>("Workspace Pane group has no active Pane descriptor");
    }
    const EditorWorkspaceLogicalRect contentRect{
        .x = groupRect.x,
        .y = groupRect.y + stripRect.height,
        .width = groupRect.width,
        .height = groupRect.height - stripRect.height,
    };
    return DrawPaneContent(context, *activeDescriptor, contentRect, activeAvailability);
}

[[nodiscard]] auto DrawWorkspaceNode(const CompositionContext& context,
                                     EditorWorkspaceNodeId nodeId) -> Result<void> {
    const auto* node = FindNode(context.desc.acceptedState.layout, nodeId);
    const auto* geometry = FindNodeGeometry(context.desc.geometry, nodeId);
    if (node == nullptr || geometry == nullptr || !IsFiniteNonEmptyRect(geometry->rect)) {
        return CompositionError<void>(
            "Workspace composition requires solved geometry for each node");
    }
    if (std::holds_alternative<EditorWorkspaceViewportLeaf>(node->content)) {
        return Result<void>::Ok();
    }
    if (const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node->content)) {
        return DrawPaneGroup(context, nodeId, *group, geometry->rect);
    }
    const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node->content);
    if (split == nullptr) {
        return CompositionError<void>("Workspace node content is invalid");
    }
    DUCT_TRY(DrawWorkspaceNode(context, split->first));
    return DrawWorkspaceNode(context, split->second);
}

[[nodiscard]] auto DrawSplitters(const CompositionContext& context) -> Result<void> {
    for (const auto& splitter : context.desc.geometry.tree.splitters) {
        if (!IsFiniteNonEmptyRect(splitter.rect)) {
            return CompositionError<void>("Workspace splitter geometry is invalid");
        }
        const auto rect = ToDguiRect(splitter.rect);
        DUCT_TRY(context.canvas.AddRectFilled(rect.min, rect.max, context.workspaceBackdrop));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawToolStationBackdrop(const CompositionContext& context) -> Result<void> {
    if (!context.desc.geometry.scopes.toolStation.has_value()) {
        return Result<void>::Ok();
    }
    if (!IsFiniteNonEmptyRect(*context.desc.geometry.scopes.toolStation)) {
        return CompositionError<void>("Workspace Tool Station geometry is invalid");
    }
    const auto rect = ToDguiRect(*context.desc.geometry.scopes.toolStation);
    return context.canvas.AddRectFilled(rect.min, rect.max, context.workspaceBackdrop);
}

} // namespace

auto ComposeEditorWorkspaceFrame(const EditorWorkspaceFrameDesc& desc)
    -> Result<EditorWorkspaceFrameResult> {
    if (!desc.frame.IsActive() || !std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F ||
        desc.uiScale > 8.0F || desc.geometryGeneration == 0 ||
        !IsFiniteNonEmptyRect(desc.geometry.scopes.workspace)) {
        return CompositionError<EditorWorkspaceFrameResult>(
            "Workspace composition requires an active frame, solved geometry, and valid scale");
    }
    DUCT_TRY(ValidateEditorWorkspaceAcceptedState(desc.acceptedState, desc.paneRegistry));
    const auto* ui = desc.frame.Context().Ui();
    if (ui == nullptr || ui->theme == nullptr || ui->theme->Current() == nullptr) {
        return CompositionError<EditorWorkspaceFrameResult>(
            "Workspace composition requires an active UI theme");
    }
    DUCT_TRY_ASSIGN(auto tabStyle, editor_widgets::ResolveDuctDockTabStyle(*ui->theme->Current()));
    DUCT_TRY_ASSIGN(auto workspaceBackdrop,
                    ResolveColor(*ui->theme, ui_theme::UiColorRole::SurfaceCanvas));
    DUCT_TRY_ASSIGN(auto canvas, dgui::DguiCanvas::Create(desc.frame));
    DUCT_TRY_ASSIGN(auto foregroundCanvas,
                    dgui::DguiCanvas::Create(desc.frame, dgui::DguiCanvasLayer::Foreground));
    const CompositionContext context{
        .desc = desc,
        .canvas = canvas,
        .foregroundCanvas = foregroundCanvas,
        .theme = *ui->theme,
        .tabStyle = tabStyle,
        .workspaceBackdrop = workspaceBackdrop,
    };
    DUCT_TRY(DrawToolStationBackdrop(context));
    DUCT_TRY(DrawWorkspaceNode(context, desc.acceptedState.layout.primaryRoot));
    DUCT_TRY(DrawSplitters(context));
    return Result<EditorWorkspaceFrameResult>::Ok({});
}

} // namespace duct::editor
