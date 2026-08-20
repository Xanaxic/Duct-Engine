#include "editor_scene_workspace_defaults.h"

#include "editor_pane_identity.h"
#include "engine/core/error/result_macros.h"

#include <array>
#include <cstdint>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

constexpr EditorWindowHostId kPrimaryWindowHost{1};
constexpr EditorWorkspaceHostId kPrimaryWorkspaceHost{1};
constexpr EditorWorkspaceInstanceId kSceneWorkspace{1};
constexpr dgui::DguiDockHostId kSceneDocumentsHost{101};
constexpr dgui::DguiDockHostId kScenePanelsHost{102};
constexpr dgui::DguiDockHostId kSceneUtilitiesHost{103};

struct DefaultPane {
    std::string_view stableKey{};
    bool open = true;
    bool active = false;
};

constexpr std::array kDefaultPanes{
    DefaultPane{.stableKey = kEditorSceneViewportStableKey, .open = true, .active = true},
    DefaultPane{.stableKey = kEditorHierarchyStableKey},
    DefaultPane{.stableKey = kEditorInspectorStableKey},
    DefaultPane{.stableKey = kEditorAssetBrowserStableKey},
    DefaultPane{.stableKey = kEditorConsoleStableKey},
    DefaultPane{.stableKey = kEditorOutputLogStableKey},
};

[[nodiscard]] constexpr auto RegionHost(EditorDockRegion region) noexcept -> dgui::DguiDockHostId {
    switch (region) {
    case EditorDockRegion::Documents:
        return kSceneDocumentsHost;
    case EditorDockRegion::Panels:
        return kScenePanelsHost;
    case EditorDockRegion::Utilities:
        return kSceneUtilitiesHost;
    }
    return {};
}

} // namespace

auto BuildDefaultEditorSceneWorkspaceDocument(const FrozenEditorPaneRegistry& registry)
    -> Result<EditorWorkspaceLayoutDocument> {
    EditorWorkspaceLayoutDocument document;
    document.hosts.push_back({.id = kPrimaryWindowHost,
                              .kind = EditorWindowHostKind::PrimaryEditor,
                              .stableId = "editor.primary"});
    document.workspaceRuntime.hosts.push_back({.id = kPrimaryWorkspaceHost,
                                               .windowHost = kPrimaryWindowHost,
                                               .orderedTabs = {kSceneWorkspace},
                                               .activeTab = kSceneWorkspace,
                                               .primary = true});
    document.workspaces.push_back({
        .id = kSceneWorkspace,
        .kind = EditorWorkspaceKind::Scene,
        .stableId = "workspace.scene.primary",
        .dockRegions = {{.region = EditorDockRegion::Documents,
                         .dockHost = kSceneDocumentsHost,
                         .dockHostStableId = "duct.editor.workspace.scene.documents",
                         .presetId = "builtin.scene.documents.v2"},
                        {.region = EditorDockRegion::Panels,
                         .dockHost = kScenePanelsHost,
                         .dockHostStableId = "duct.editor.workspace.scene.panels",
                         .presetId = "builtin.scene.panels.v2"},
                        {.region = EditorDockRegion::Utilities,
                         .dockHost = kSceneUtilitiesHost,
                         .dockHostStableId = "duct.editor.workspace.scene.utilities",
                         .presetId = "builtin.scene.utilities.v2"}},
    });
    std::uint64_t id = 1;
    for (const auto& pane : kDefaultPanes) {
        const auto stableKey = MakeEditorPaneStableKey(pane.stableKey);
        DUCT_TRY_ASSIGN(auto contract, ResolveEditorPaneLayoutContract(registry, stableKey));
        const auto host = RegionHost(contract.region);
        document.panes.push_back({
            .stableId = "workspace.scene." + std::string{pane.stableKey},
            .state = {.id = EditorPaneInstanceId{id},
                      .stableKey = stableKey,
                      .workspaceKind = EditorWorkspaceKind::Scene,
                      .workspace = kSceneWorkspace,
                      .dockPane = dgui::DguiDockPaneId{id},
                      .windowHost = pane.open ? std::optional{kPrimaryWindowHost} : std::nullopt,
                      .dockHost = pane.open ? std::optional{host} : std::nullopt,
                      .open = pane.open},
        });
        if (pane.active) {
            document.activePane = EditorPaneInstanceId{id};
        }
        ++id;
    }
    document.activeWorkspace = kSceneWorkspace;
    DUCT_TRY(ValidateEditorWorkspaceLayoutDocument(document));
    return Result<EditorWorkspaceLayoutDocument>::Ok(std::move(document));
}

} // namespace duct::editor
