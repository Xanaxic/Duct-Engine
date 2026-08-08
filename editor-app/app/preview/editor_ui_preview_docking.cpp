#include "editor_ui_preview_docking.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

constexpr EditorWindowHostId kPrimaryWindowHost{1};
constexpr EditorWorkspaceHostId kPrimaryWorkspaceHost{1};

[[nodiscard]] constexpr auto WorkspaceIndex(EditorWorkspaceKind kind) noexcept -> std::size_t {
    return static_cast<std::size_t>(kind);
}

[[nodiscard]] constexpr auto WorkspaceId(EditorWorkspaceKind kind) noexcept
    -> EditorWorkspaceInstanceId {
    return EditorWorkspaceInstanceId{WorkspaceIndex(kind) + 1};
}

[[nodiscard]] constexpr auto DockHostId(EditorWorkspaceKind kind) noexcept -> dgui::DguiDockHostId {
    return dgui::DguiDockHostId{WorkspaceIndex(kind) + 101};
}

[[nodiscard]] auto PaneKinds(EditorWorkspaceKind kind) -> std::span<const EditorPaneKind> {
    static constexpr std::array kScene{
        EditorPaneKind::Toolbox,   EditorPaneKind::SceneViewport, EditorPaneKind::Hierarchy,
        EditorPaneKind::Inspector, EditorPaneKind::AssetBrowser,  EditorPaneKind::Console,
        EditorPaneKind::OutputLog,
    };
    static constexpr std::array kMaterials{
        EditorPaneKind::Toolbox,
        EditorPaneKind::MaterialGraph,
        EditorPaneKind::MaterialPreview,
        EditorPaneKind::MaterialParameters,
        EditorPaneKind::MaterialNodeInspector,
        EditorPaneKind::MaterialAssetPicker,
    };
    static constexpr std::array kAnimation{
        EditorPaneKind::Toolbox,  EditorPaneKind::RigPreview,  EditorPaneKind::TrackList,
        EditorPaneKind::Timeline, EditorPaneKind::CurveEditor, EditorPaneKind::KeyInspector,
    };
    static constexpr std::array kProfiler{
        EditorPaneKind::Toolbox,  EditorPaneKind::FrameGraph,     EditorPaneKind::ThreadTimeline,
        EditorPaneKind::Hotspots, EditorPaneKind::FrameInspector,
    };
    switch (kind) {
    case EditorWorkspaceKind::Scene:
        return kScene;
    case EditorWorkspaceKind::Materials:
        return kMaterials;
    case EditorWorkspaceKind::Animation:
        return kAnimation;
    case EditorWorkspaceKind::Profiler:
        return kProfiler;
    }
    return {};
}

[[nodiscard]] auto InvalidState(std::string message) -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

} // namespace

auto EditorUiPreviewDocking::Create() -> Result<EditorUiPreviewDocking> {
    DUCT_TRY_ASSIGN(auto catalog, EditorPaneCatalog::CreateBuiltIn());

    std::array<EditorUiPreviewDockWorkspaceState, 4> workspaces{};
    std::vector<EditorPaneInstanceState> panes;
    std::uint64_t nextPaneId = 1;
    std::uint64_t nextDockPaneId = 1;
    for (std::size_t index = 0; index < workspaces.size(); ++index) {
        const auto kind = static_cast<EditorWorkspaceKind>(index);
        workspaces[index] = {
            .kind = kind,
            .workspace = WorkspaceId(kind),
            .dockHost = DockHostId(kind),
        };
        for (const auto paneKind : PaneKinds(kind)) {
            panes.push_back(EditorPaneInstanceState{
                .id = EditorPaneInstanceId{nextPaneId++},
                .kind = paneKind,
                .workspaceKind = kind,
                .workspace = WorkspaceId(kind),
                .dockPane = dgui::DguiDockPaneId{nextDockPaneId++},
                .windowHost = kPrimaryWindowHost,
                .dockHost = DockHostId(kind),
                .open = true,
                .toolboxContextDeckExpanded = true,
            });
        }
    }
    DUCT_TRY_ASSIGN(auto paneRuntime,
                    EditorPaneRuntime::Create(std::move(catalog), {.panes = std::move(panes)}));

    std::vector<EditorWorkspaceInstanceId> tabs;
    tabs.reserve(workspaces.size());
    for (const auto& workspace : workspaces) {
        tabs.push_back(workspace.workspace);
    }
    DUCT_TRY_ASSIGN(auto workspaceRuntime,
                    EditorWorkspaceRuntime::Create(
                        {.hosts = {{.id = kPrimaryWorkspaceHost,
                                    .windowHost = kPrimaryWindowHost,
                                    .orderedTabs = std::move(tabs),
                                    .activeTab = WorkspaceId(EditorWorkspaceKind::Scene),
                                    .primary = true}}}));
    return Result<EditorUiPreviewDocking>::Ok(EditorUiPreviewDocking{
        std::move(workspaceRuntime), std::move(paneRuntime), std::move(workspaces)});
}

auto EditorUiPreviewDocking::Workspace(EditorWorkspaceKind kind)
    -> Result<std::reference_wrapper<EditorUiPreviewDockWorkspaceState>> {
    const std::size_t index = WorkspaceIndex(kind);
    if (index >= workspaces_.size() || workspaces_[index].kind != kind) {
        return Result<std::reference_wrapper<EditorUiPreviewDockWorkspaceState>>::Err(
            ErrorCode::InvalidData, "Preview docking workspace kind is invalid",
            ErrorSubsystem::Editor);
    }
    return Result<std::reference_wrapper<EditorUiPreviewDockWorkspaceState>>::Ok(
        std::ref(workspaces_[index]));
}

auto EditorUiPreviewDocking::Panes(EditorWorkspaceKind kind) const
    -> std::vector<std::reference_wrapper<const EditorPaneInstanceState>> {
    std::vector<std::reference_wrapper<const EditorPaneInstanceState>> result;
    for (const auto& pane : paneRuntime_.State().panes) {
        if (pane.workspaceKind == kind && pane.open && pane.dockHost == DockHostId(kind)) {
            result.emplace_back(std::cref(pane));
        }
    }
    return result;
}

auto EditorUiPreviewDocking::EnsurePreset(EditorWorkspaceKind kind, dgui::DguiVec2 extent)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto workspaceRef, Workspace(kind));
    auto& workspace = workspaceRef.get();
    if (!std::isfinite(extent.x) || !std::isfinite(extent.y) || extent.x <= 0.0F ||
        extent.y <= 0.0F) {
        return InvalidState("Preview docking preset requires a positive host extent");
    }
    if (!workspace.presetDirty && workspace.topology.has_value()) {
        workspace.presetExtent = extent;
        return Result<void>::Ok();
    }

    std::vector<EditorPaneInstanceState> panes;
    for (const auto& pane : paneRuntime_.State().panes) {
        if (pane.workspaceKind == kind) {
            panes.push_back(pane);
        }
    }
    DUCT_TRY_ASSIGN(workspace.topology, BuildEditorWorkspacePreset(paneRuntime_.Catalog(),
                                                                   {.workspaceKind = kind,
                                                                    .dockHost = workspace.dockHost,
                                                                    .hostExtent = extent,
                                                                    .panes = panes}));
    workspace.presetExtent = extent;
    workspace.presetDirty = false;
    workspace.appliedWorkTrayOpen = true;
    ++workspace.topologyRevision;
    return Result<void>::Ok();
}

auto EditorUiPreviewDocking::ActivateWorkspace(EditorWorkspaceKind kind) -> Result<void> {
    DUCT_TRY_ASSIGN(auto mutation,
                    workspaceRuntime_.Activate(kPrimaryWorkspaceHost, WorkspaceId(kind)));
    static_cast<void>(mutation);
    return Result<void>::Ok();
}

auto EditorUiPreviewDocking::SetToolboxExpanded(EditorWorkspaceKind kind, bool expanded)
    -> Result<void> {
    const auto found = std::ranges::find_if(paneRuntime_.State().panes, [kind](const auto& pane) {
        return pane.workspaceKind == kind && pane.kind == EditorPaneKind::Toolbox;
    });
    if (found == paneRuntime_.State().panes.end()) {
        return InvalidState("Preview workspace is missing its Toolbox pane");
    }
    if (found->toolboxContextDeckExpanded == expanded) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto mutation, paneRuntime_.SetToolboxContextDeckExpanded(found->id, expanded));
    static_cast<void>(mutation);
    DUCT_TRY_ASSIGN(auto workspaceRef, Workspace(kind));
    workspaceRef.get().presetDirty = true;
    return Result<void>::Ok();
}

auto EditorUiPreviewDocking::SynchronizeWorkTrayOpen(EditorWorkspaceKind kind, bool open,
                                                     float uiScale, float collapsedExtent)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto workspaceRef, Workspace(kind));
    auto& workspace = workspaceRef.get();
    if (kind != EditorWorkspaceKind::Scene) {
        return open ? Result<void>::Ok()
                    : InvalidState("Only the Scene workspace owns a collapsible Work Tray");
    }
    if (!std::isfinite(collapsedExtent) || collapsedExtent <= 0.0F) {
        return InvalidState("Work Tray collapse requires a positive tab-bar extent");
    }
    if (workspace.appliedWorkTrayOpen == open || !workspace.topology.has_value()) {
        return Result<void>::Ok();
    }

    const auto group = std::ranges::find(workspace.topology->nodes, scene_preset_nodes::Bottom,
                                         &dgui::DguiDockSemanticNode::id);
    if (group == workspace.topology->nodes.end()) {
        return InvalidState("Scene workspace is missing its Work Tray dock group");
    }
    DUCT_TRY_ASSIGN(auto viewportDefinition,
                    paneRuntime_.Catalog().Definition(EditorPaneKind::SceneViewport));
    if (group->rect.Height() <= 0.0F) {
        const auto parent = std::ranges::find_if(workspace.topology->nodes, [&](const auto& node) {
            const auto* split = std::get_if<dgui::DguiDockSplitNode>(&node.content);
            return split != nullptr && (split->firstChild == scene_preset_nodes::Bottom ||
                                        split->secondChild == scene_preset_nodes::Bottom);
        });
        auto* split = parent != workspace.topology->nodes.end()
                          ? std::get_if<dgui::DguiDockSplitNode>(&parent->content)
                          : nullptr;
        const float parentOutputExtent = workspace.presetExtent.y * uiScale;
        const float collapsedOutputExtent = collapsedExtent * uiScale;
        const float siblingMinimumOutput =
            viewportDefinition.get().minimumExtent.height * uiScale;
        if (split == nullptr || split->axis != dgui::DguiDockSplitAxis::Vertical ||
            !std::isfinite(parentOutputExtent) ||
            parentOutputExtent <= collapsedOutputExtent + siblingMinimumOutput) {
            return InvalidState(
                "Work Tray collapse cannot initialize its rebuilt preset geometry");
        }
        const bool groupIsFirst = split->firstChild == scene_preset_nodes::Bottom;
        split->splitRatio = groupIsFirst ? collapsedOutputExtent / parentOutputExtent
                                         : 1.0F - collapsedOutputExtent / parentOutputExtent;
        DUCT_TRY(dgui::ValidateDguiDockTopology(*workspace.topology));
        workspace.appliedWorkTrayOpen = false;
        ++workspace.topologyRevision;
        return Result<void>::Ok();
    }

    DUCT_TRY_ASSIGN(auto resized,
                    ResizeEditorDockGroup(
                        {.topology = *workspace.topology,
                         .groupNode = scene_preset_nodes::Bottom,
                         .expandedExtent = workspace.rememberedWorkTrayHeight,
                         .collapsedExtent = collapsedExtent,
                         .siblingMinimumExtent = viewportDefinition.get().minimumExtent.height,
                         .uiScale = uiScale,
                         .expanded = open}));
    workspace.topology = std::move(resized.topology);
    workspace.rememberedWorkTrayHeight = resized.rememberedExpandedExtent;
    workspace.appliedWorkTrayOpen = open;
    ++workspace.topologyRevision;
    return Result<void>::Ok();
}

auto EditorUiPreviewDocking::SetActiveDocument(EditorWorkspaceKind kind,
                                               dgui::DguiDockSemanticNodeId node,
                                               dgui::DguiDockPaneId pane) -> Result<void> {
    DUCT_TRY_ASSIGN(auto workspaceRef, Workspace(kind));
    auto& workspace = workspaceRef.get();
    if (!workspace.topology.has_value()) {
        return InvalidState("Preview workspace topology is not initialized");
    }
    const auto found =
        std::ranges::find(workspace.topology->nodes, node, &dgui::DguiDockSemanticNode::id);
    if (found == workspace.topology->nodes.end()) {
        return InvalidState("Preview document node is missing from its topology");
    }
    auto* leaf = std::get_if<dgui::DguiDockLeafNode>(&found->content);
    if (leaf == nullptr || std::ranges::find(leaf->tabs, pane) == leaf->tabs.end()) {
        return InvalidState("Preview document pane is not hosted by its requested node");
    }
    if (leaf->activeTab == pane) {
        return Result<void>::Ok();
    }
    leaf->activeTab = pane;
    ++workspace.topologyRevision;
    return Result<void>::Ok();
}

auto EditorUiPreviewDocking::ClosePane(EditorWorkspaceKind kind, EditorPaneInstanceId pane,
                                       const dgui::DguiDockTopologySnapshot& topology)
    -> Result<void> {
    const auto instance =
        std::ranges::find(paneRuntime_.State().panes, pane, &EditorPaneInstanceState::id);
    if (instance == paneRuntime_.State().panes.end() || instance->workspaceKind != kind ||
        instance->dockHost != topology.host) {
        return InvalidState("Preview pane close does not match its workspace dock host");
    }
    DUCT_TRY_ASSIGN(auto mutation,
                    paneRuntime_.ClosePane(pane, EditorWindowHostKind::PrimaryEditor, topology));
    std::optional<dgui::DguiDockTopologySnapshot> nextTopology;
    for (auto& effect : mutation.effects) {
        if (auto* applied = std::get_if<EditorApplyPaneDockTopologyEffect>(&effect)) {
            nextTopology = std::move(applied->topology);
            continue;
        }
        if (std::holds_alternative<EditorPersistPaneLayoutEffect>(effect)) {
            continue;
        }
        return InvalidState("Primary preview pane close produced an unsupported host effect");
    }
    if (!nextTopology.has_value()) {
        return InvalidState("Primary preview pane close did not produce a dock topology");
    }
    DUCT_TRY_ASSIGN(auto workspaceRef, Workspace(kind));
    workspaceRef.get().topology = std::move(nextTopology);
    ++workspaceRef.get().topologyRevision;
    return Result<void>::Ok();
}

auto EditorUiPreviewDocking::ObserveTopology(EditorWorkspaceKind kind,
                                             dgui::DguiDockTopologySnapshot topology)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto workspaceRef, Workspace(kind));
    auto& workspace = workspaceRef.get();
    if (topology.host != workspace.dockHost) {
        return InvalidState("Preview observed topology belongs to another dock host");
    }
    DUCT_TRY(dgui::ValidateDguiDockTopology(topology));
    for (const auto& pane : paneRuntime_.State().panes) {
        if (pane.workspaceKind != kind || !pane.open) {
            continue;
        }
        const auto native =
            std::ranges::find(topology.panes, pane.dockPane, &dgui::DguiDockPaneTopology::id);
        if (native != topology.panes.end() && native->docked && !native->rawFloating) {
            DUCT_TRY(paneRuntime_.RecordStableDockCommit(pane.id, topology));
        }
    }
    workspace.topology = std::move(topology);
    return Result<void>::Ok();
}

} // namespace duct::editor
