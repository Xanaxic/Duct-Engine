#include "editor-app/app/workspace/editor_workspace_persistence.h"

#include "engine/core/identity/asset_id.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace duct::editor;

constexpr auto Window(std::uint64_t value) -> EditorWindowHostId {
    return EditorWindowHostId{value};
}

constexpr auto WorkspaceHost(std::uint64_t value) -> EditorWorkspaceHostId {
    return EditorWorkspaceHostId{value};
}

constexpr auto Workspace(std::uint64_t value) -> EditorWorkspaceInstanceId {
    return EditorWorkspaceInstanceId{value};
}

constexpr auto Pane(std::uint64_t value) -> EditorPaneInstanceId {
    return EditorPaneInstanceId{value};
}

constexpr auto DockHost(std::uint64_t value) -> duct::dgui::DguiDockHostId {
    return duct::dgui::DguiDockHostId{value};
}

constexpr auto DockPane(std::uint64_t value) -> duct::dgui::DguiDockPaneId {
    return duct::dgui::DguiDockPaneId{value};
}

auto MakeNativeBlob(std::string stableId, std::uint32_t root)
    -> duct::dgui::DguiScopedDockLayoutBlob {
    const std::uint32_t first = root + 1;
    const std::uint32_t emptyCentral = root + 2;
    std::ostringstream ini;
    ini << "[Docking][Data]\n";
    ini << "DockSpace ID=0x" << std::uppercase << std::hex << std::setw(8) << std::setfill('0')
        << root << " Pos=0,0 Size=800,600 Split=X\n";
    ini << "  DockNode ID=0x" << std::setw(8) << first << " Parent=0x" << std::setw(8) << root
        << " SizeRef=520,600\n";
    ini << "  DockNode ID=0x" << std::setw(8) << emptyCentral << " Parent=0x" << std::setw(8)
        << root << " SizeRef=280,600 CentralNode=1\n\n";

    const std::string nativeIni = ini.str();
    std::ostringstream payload;
    payload << "duct.dgui.scoped-dock-layout\nversion=1\n";
    payload << "root=" << std::dec << root << '\n';
    payload << "node=" << root << '|' << root << '\n';
    payload << "node=" << first << '|' << first << '\n';
    payload << "node=" << emptyCentral << '|' << emptyCentral << '\n';
    payload << "ini_size=" << nativeIni.size() << '\n' << nativeIni;
    return {.hostStableId = std::move(stableId), .nativePayload = payload.str()};
}

auto MakeDocument() -> EditorWorkspaceLayoutDocumentV1 {
    EditorWorkspaceLayoutDocumentV1 document;
    document.hosts = {
        {.id = Window(1),
         .kind = EditorWindowHostKind::PrimaryEditor,
         .stableId = "duct.editor.primary"},
        {.id = Window(2),
         .kind = EditorWindowHostKind::Workspace,
         .stableId = "duct.editor.workspace.materials",
         .placement =
             EditorPersistedWindowPlacement{
                 .logicalPlacement = {.x = 2100, .y = 140, .width = 1200, .height = 800},
                 .sourceUsableBounds = {.x = 1920, .y = 0, .width = 2560, .height = 1400},
                 .sourceDpiScale = 1.5F}},
        {.id = Window(3),
         .kind = EditorWindowHostKind::Tool,
         .stableId = "duct.editor.tool.inspector",
         .dockHost = DockHost(2001),
         .dockHostStableId = "duct.editor.dock.tool.inspector",
         .placement =
             EditorPersistedWindowPlacement{
                 .logicalPlacement = {.x = 2250, .y = 220, .width = 520, .height = 760},
                 .sourceUsableBounds = {.x = 1920, .y = 0, .width = 2560, .height = 1400},
                 .sourceDpiScale = 1.5F}},
    };
    document.workspaceRuntime.hosts = {
        {.id = WorkspaceHost(11),
         .windowHost = Window(1),
         .orderedTabs = {Workspace(101), Workspace(103), Workspace(104)},
         .activeTab = Workspace(101),
         .primary = true},
        {.id = WorkspaceHost(12),
         .windowHost = Window(2),
         .orderedTabs = {Workspace(102)},
         .activeTab = Workspace(102),
         .primary = false},
    };
    document.workspaces = {
        {.id = Workspace(101),
         .kind = EditorWorkspaceKind::Scene,
         .stableId = "duct.editor.workspace.scene",
         .dockHost = DockHost(1001),
         .dockHostStableId = "duct.editor.dock.scene",
         .presetId = "duct.editor.preset.scene.v1",
         .documentBinding = duct::editor_framework::EditorDocumentId::FromRelativePath(
             duct::editor_framework::EditorDocumentType::Scene,
             "Scenes/foundry_blockout.ductscene")},
        {.id = Workspace(102),
         .kind = EditorWorkspaceKind::Materials,
         .stableId = "duct.editor.workspace.materials",
         .dockHost = DockHost(1002),
         .dockHostStableId = "duct.editor.dock.materials",
         .presetId = "duct.editor.preset.materials.v1"},
        {.id = Workspace(103),
         .kind = EditorWorkspaceKind::Animation,
         .stableId = "duct.editor.workspace.animation",
         .dockHost = DockHost(1003),
         .dockHostStableId = "duct.editor.dock.animation",
         .presetId = "duct.editor.preset.animation.v1"},
        {.id = Workspace(104),
         .kind = EditorWorkspaceKind::Profiler,
         .stableId = "duct.editor.workspace.profiler",
         .dockHost = DockHost(1004),
         .dockHostStableId = "duct.editor.dock.profiler",
         .presetId = "duct.editor.preset.profiler.v1"},
    };
    document.panes = {
        {.stableId = "duct.editor.pane.scene.toolbox",
         .state = {.id = Pane(1),
                   .kind = EditorPaneKind::Toolbox,
                   .workspaceKind = EditorWorkspaceKind::Scene,
                   .workspace = Workspace(101),
                   .dockPane = DockPane(3001),
                   .windowHost = Window(1),
                   .dockHost = DockHost(1001),
                   .returnAnchor =
                       EditorDockReturnAnchor{.workspace = Workspace(101),
                                              .parentNode = duct::dgui::DguiDockSemanticNodeId{130},
                                              .splitDirection = EditorDockSplitDirection::None,
                                              .placement = EditorDockPlacementRelative::Tab,
                                              .splitRatio = 0.5F,
                                              .tabIndex = 0},
                   .open = true,
                   .toolboxContextDeckExpanded = false}},
        {.stableId = "duct.editor.pane.scene.inspector",
         .state = {.id = Pane(2),
                   .kind = EditorPaneKind::Inspector,
                   .workspaceKind = EditorWorkspaceKind::Scene,
                   .workspace = Workspace(101),
                   .dockPane = DockPane(3002),
                   .windowHost = Window(3),
                   .dockHost = DockHost(2001),
                   .returnAnchor =
                       EditorDockReturnAnchor{.workspace = Workspace(101),
                                              .parentNode = duct::dgui::DguiDockSemanticNodeId{180},
                                              .splitDirection = EditorDockSplitDirection::None,
                                              .placement = EditorDockPlacementRelative::Tab,
                                              .splitRatio = 0.5F,
                                              .tabIndex = 0}}},
        {.stableId = "duct.editor.pane.material.graph",
         .state = {.id = Pane(3),
                   .kind = EditorPaneKind::MaterialGraph,
                   .workspaceKind = EditorWorkspaceKind::Materials,
                   .workspace = Workspace(102),
                   .dockPane = DockPane(3003),
                   .windowHost = Window(2),
                   .dockHost = DockHost(1002)}},
        {.stableId = "duct.editor.pane.animation.rig",
         .state = {.id = Pane(4),
                   .kind = EditorPaneKind::RigPreview,
                   .workspaceKind = EditorWorkspaceKind::Animation,
                   .workspace = Workspace(103),
                   .dockPane = DockPane(3004),
                   .windowHost = Window(1),
                   .dockHost = DockHost(1003)}},
        {.stableId = "duct.editor.pane.profiler.frame_graph",
         .state = {.id = Pane(5),
                   .kind = EditorPaneKind::FrameGraph,
                   .workspaceKind = EditorWorkspaceKind::Profiler,
                   .workspace = Workspace(104),
                   .dockPane = DockPane(3005),
                   .windowHost = Window(1),
                   .dockHost = DockHost(1004)}},
    };
    document.activeWorkspace = Workspace(101);
    document.activePane = Pane(2);
    return document;
}

auto MakeBundle() -> EditorWorkspaceLayoutBundle {
    EditorWorkspaceLayoutBundle bundle{.product = MakeDocument()};
    const std::array hosts = {
        std::pair{DockHost(1001), std::string{"duct.editor.dock.scene"}},
        std::pair{DockHost(1002), std::string{"duct.editor.dock.materials"}},
        std::pair{DockHost(1003), std::string{"duct.editor.dock.animation"}},
        std::pair{DockHost(1004), std::string{"duct.editor.dock.profiler"}},
        std::pair{DockHost(2001), std::string{"duct.editor.dock.tool.inspector"}},
    };
    std::uint32_t root = 50'000;
    for (const auto& [dockHost, stableId] : hosts) {
        bundle.dockHosts.push_back({.dockHost = dockHost, .blob = MakeNativeBlob(stableId, root)});
        root += 10;
    }
    return bundle;
}

TEST(EditorWorkspacePersistence, RoundTripsProductStateAndHostScopedDockBlobs) {
    auto bundle = MakeBundle();
    ASSERT_TRUE(ValidateEditorWorkspaceLayoutDocument(bundle.product).IsOk());

    auto serialized = SerializeEditorWorkspaceLayout(bundle);
    ASSERT_TRUE(serialized.IsOk()) << serialized.GetError().Message();
    auto loaded = DeserializeEditorWorkspaceLayout(serialized.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    const auto& restored = loaded.Unwrap();

    ASSERT_EQ(restored.product.hosts.size(), 3U);
    EXPECT_EQ(restored.product.hosts[1].placement->logicalPlacement.x, 2100);
    EXPECT_FLOAT_EQ(restored.product.hosts[2].placement->sourceDpiScale, 1.5F);
    ASSERT_EQ(restored.product.workspaceRuntime.hosts.size(), 2U);
    EXPECT_EQ(restored.product.workspaceRuntime.hosts[0].orderedTabs,
              (std::vector{Workspace(101), Workspace(103), Workspace(104)}));
    ASSERT_EQ(restored.product.workspaces.size(), 4U);
    ASSERT_TRUE(restored.product.workspaces[0].documentBinding.has_value());
    EXPECT_EQ(restored.product.workspaces[0].documentBinding->projectRelativeSourcePath,
              "Scenes/foundry_blockout.ductscene");
    ASSERT_EQ(restored.product.panes.size(), 5U);
    EXPECT_FALSE(restored.product.panes[0].state.toolboxContextDeckExpanded);
    ASSERT_TRUE(restored.product.panes[1].state.returnAnchor.has_value());
    EXPECT_EQ(restored.product.panes[1].state.returnAnchor->parentNode.Value(), 180U);
    EXPECT_EQ(restored.product.activeWorkspace, Workspace(101));
    EXPECT_EQ(restored.product.activePane, Pane(2));
    ASSERT_EQ(restored.dockHosts.size(), 5U);
    EXPECT_EQ(restored.dockHosts[0].blob.nativePayload, bundle.dockHosts[0].blob.nativePayload);
}

TEST(EditorWorkspacePersistence, AtomicallySavesAndLoadsVersionedBundle) {
    auto temp = duct::tests::TempDir::Create("editor_workspace_persistence").Unwrap();
    const auto path = temp.Path() / "workspace_layout.duct";
    const auto bundle = MakeBundle();

    auto saved = SaveEditorWorkspaceLayoutAtomic(bundle, path);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    auto loaded = LoadEditorWorkspaceLayout(path);

    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_EQ(loaded.Unwrap().product.activePane, Pane(2));
    EXPECT_EQ(loaded.Unwrap().dockHosts.size(), 5U);
}

TEST(EditorWorkspacePersistence, CorruptNativeBlobFallsBackWithoutLosingProductState) {
    auto bundle = MakeBundle();
    bundle.dockHosts[1].blob.nativePayload = "corrupt";

    auto recovery = PrepareEditorWorkspaceLayoutRestore(bundle);

    ASSERT_TRUE(recovery.IsOk()) << recovery.GetError().Message();
    ASSERT_EQ(recovery.Unwrap().dockHosts.size(), 5U);
    const auto fallback = std::ranges::find_if(recovery.Unwrap().dockHosts, [](const auto& item) {
        return item.dockHost == DockHost(1002);
    });
    ASSERT_NE(fallback, recovery.Unwrap().dockHosts.end());
    EXPECT_EQ(fallback->mode, EditorDockHostRestoreMode::DeterministicPreset);
    EXPECT_FALSE(fallback->blob.has_value());
    EXPECT_FALSE(fallback->diagnostic.empty());
    EXPECT_EQ(recovery.Unwrap().product.workspaceRuntime.hosts[0].orderedTabs,
              bundle.product.workspaceRuntime.hosts[0].orderedTabs);
    EXPECT_EQ(recovery.Unwrap().product.activePane, bundle.product.activePane);
    EXPECT_FALSE(recovery.Unwrap().diagnostics.empty());
}

TEST(EditorWorkspacePersistence, RejectsProductSchemaBeforeConsideringNativeRecovery) {
    auto bundle = MakeBundle();
    bundle.product.schemaVersion = 99;
    bundle.dockHosts[0].blob.nativePayload = "also corrupt";

    auto recovery = PrepareEditorWorkspaceLayoutRestore(bundle);

    ASSERT_TRUE(recovery.IsErr());
    EXPECT_EQ(recovery.GetError().Code(), duct::ErrorCode::SchemaVersionMismatch);
}

TEST(EditorWorkspacePersistence, RejectsOpenPaneWithoutWindowOwnership) {
    auto document = MakeDocument();
    document.panes[0].state.windowHost.reset();

    auto validated = ValidateEditorWorkspaceLayoutDocument(document);

    ASSERT_TRUE(validated.IsErr());
    EXPECT_EQ(validated.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorWorkspacePersistence, RecoversUnavailableMonitorAndClampsLogicalPlacement) {
    const EditorPersistedWindowPlacement persisted{
        .logicalPlacement = {.x = 4100, .y = 900, .width = 1400, .height = 900},
        .sourceUsableBounds = {.x = 3840, .y = 0, .width = 2560, .height = 1400},
        .sourceDpiScale = 1.5F,
    };
    const std::array displays = {
        duct::platform::DisplaySnapshot{
            .id = {.value = 7},
            .bounds = {.x = 0, .y = 0, .width = 1920, .height = 1080},
            .usableBounds = {.x = 0, .y = 0, .width = 1920, .height = 1040},
            .dpiScale = 1.0F,
            .primary = true},
    };

    auto resolved = ResolveEditorPersistedWindowPlacement(persisted, displays);

    ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    EXPECT_EQ(resolved.Unwrap().display.value, 7U);
    EXPECT_EQ(resolved.Unwrap().logicalPlacement.x, 520);
    EXPECT_EQ(resolved.Unwrap().logicalPlacement.y, 140);
    EXPECT_EQ(resolved.Unwrap().logicalPlacement.width, 1400U);
    EXPECT_EQ(resolved.Unwrap().logicalPlacement.height, 900U);
    EXPECT_FLOAT_EQ(resolved.Unwrap().dpiScale, 1.0F);
    EXPECT_TRUE(resolved.Unwrap().recovered);
    EXPECT_FALSE(resolved.Unwrap().diagnostic.empty());
}

TEST(EditorWorkspacePersistence, KeepsLogicalCoordinatesAndSelectsCurrentPerMonitorDpi) {
    const EditorPersistedWindowPlacement persisted{
        .logicalPlacement = {.x = 2000, .y = 100, .width = 1000, .height = 700},
        .sourceUsableBounds = {.x = 1920, .y = 0, .width = 2560, .height = 1400},
        .sourceDpiScale = 1.0F,
    };
    const std::array displays = {
        duct::platform::DisplaySnapshot{
            .id = {.value = 9},
            .bounds = {.x = 1920, .y = 0, .width = 2560, .height = 1440},
            .usableBounds = {.x = 1920, .y = 0, .width = 2560, .height = 1400},
            .dpiScale = 1.5F,
            .primary = false},
    };

    auto resolved = ResolveEditorPersistedWindowPlacement(persisted, displays);

    ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    EXPECT_EQ(resolved.Unwrap().logicalPlacement.x, 2000);
    EXPECT_EQ(resolved.Unwrap().logicalPlacement.y, 100);
    EXPECT_EQ(resolved.Unwrap().logicalPlacement.width, 1000U);
    EXPECT_EQ(resolved.Unwrap().logicalPlacement.height, 700U);
    EXPECT_FLOAT_EQ(resolved.Unwrap().dpiScale, 1.5F);
    EXPECT_TRUE(resolved.Unwrap().recovered);
}

} // namespace
