#include "editor-app/app/workspace/editor_workspace_persistence.h"

#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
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

auto Encode(std::string_view value) -> std::string {
    if (value.empty()) {
        return "-";
    }
    constexpr char kHex[] = "0123456789abcdef";
    std::string result;
    result.reserve(value.size() * 2U);
    for (const unsigned char byte : value) {
        result.push_back(kHex[byte >> 4U]);
        result.push_back(kHex[byte & 0x0FU]);
    }
    return result;
}

auto MakeNativeBlob(std::string stableId, std::uint32_t root)
    -> duct::dgui::DguiScopedDockLayoutBlob {
    const std::uint32_t first = root + 1U;
    const std::uint32_t emptyCentral = root + 2U;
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

auto MakeDocument() -> EditorWorkspaceLayoutDocument {
    EditorWorkspaceLayoutDocument document;
    document.hosts = {{.id = Window(1),
                       .kind = EditorWindowHostKind::PrimaryEditor,
                       .stableId = "duct.editor.primary"}};
    document.workspaceRuntime.hosts = {{.id = WorkspaceHost(11),
                                        .windowHost = Window(1),
                                        .orderedTabs = {Workspace(101)},
                                        .activeTab = Workspace(101),
                                        .primary = true}};
    document.workspaces = {{
        .id = Workspace(101),
        .kind = EditorWorkspaceKind::Scene,
        .stableId = "duct.editor.workspace.scene",
        .dockRegions =
            {
                {.region = EditorDockRegion::Documents,
                 .dockHost = DockHost(401),
                 .dockHostStableId = "duct.editor.workspace.scene.documents",
                 .presetId = "builtin.documents.v2"},
                {.region = EditorDockRegion::Panels,
                 .dockHost = DockHost(402),
                 .dockHostStableId = "duct.editor.workspace.scene.panels",
                 .presetId = "builtin.panels.v2"},
                {.region = EditorDockRegion::Utilities,
                 .dockHost = DockHost(403),
                 .dockHostStableId = "duct.editor.workspace.scene.utilities",
                 .presetId = "builtin.utilities.v2"},
            },
        .shellState = {.contextDeckOpen = false,
                       .utilitiesOpen = true,
                       .panelWidthLogical = 360.0F,
                       .utilityHeightLogical = 440.0F},
    }};
    document.panes = {
        {.stableId = "duct.editor.pane.scene.viewport",
         .state = {.id = Pane(1),
                   .kind = EditorPaneKind::SceneViewport,
                   .workspaceKind = EditorWorkspaceKind::Scene,
                   .workspace = Workspace(101),
                   .dockPane = DockPane(3001),
                   .windowHost = Window(1),
                   .dockHost = DockHost(401),
                   .open = true}},
        {.stableId = "duct.editor.pane.scene.inspector",
         .state = {.id = Pane(2),
                   .kind = EditorPaneKind::Inspector,
                   .workspaceKind = EditorWorkspaceKind::Scene,
                   .workspace = Workspace(101),
                   .dockPane = DockPane(3002),
                   .windowHost = Window(1),
                   .dockHost = DockHost(402),
                   .returnAnchor =
                       EditorDockReturnAnchor{.workspace = Workspace(101),
                                              .region = EditorDockRegion::Panels,
                                              .sibling = Pane(4),
                                              .splitDirection = EditorDockSplitDirection::None,
                                              .placement = EditorDockPlacementRelative::Tab,
                                              .splitRatio = 0.5F,
                                              .tabIndex = 0},
                   .open = true}},
        {.stableId = "duct.editor.pane.scene.console",
         .state = {.id = Pane(3),
                   .kind = EditorPaneKind::Console,
                   .workspaceKind = EditorWorkspaceKind::Scene,
                   .workspace = Workspace(101),
                   .dockPane = DockPane(3003),
                   .windowHost = Window(1),
                   .dockHost = DockHost(403),
                   .open = true}},
        {.stableId = "duct.editor.pane.scene.hierarchy",
         .state = {.id = Pane(4),
                   .kind = EditorPaneKind::Hierarchy,
                   .workspaceKind = EditorWorkspaceKind::Scene,
                   .workspace = Workspace(101),
                   .dockPane = DockPane(3004),
                   .windowHost = Window(1),
                   .dockHost = DockHost(402),
                   .open = true}},
    };
    document.activeWorkspace = Workspace(101);
    document.activePane = Pane(1);
    return document;
}

auto MakeBundle() -> EditorWorkspaceLayoutBundle {
    return {
        .product = MakeDocument(),
        .dockHosts =
            {
                {.dockHost = DockHost(401),
                 .blob = MakeNativeBlob("duct.editor.workspace.scene.documents", 50'000)},
                {.dockHost = DockHost(402), .blob = std::nullopt},
                {.dockHost = DockHost(403), .blob = std::nullopt},
            },
    };
}

auto MakeV2Text(bool keepSibling) -> std::string {
    auto bundle = MakeBundle();
    if (!keepSibling) {
        bundle.product.panes[1].state.returnAnchor->sibling.reset();
    }
    auto serialized = SerializeEditorWorkspaceLayout(bundle);
    EXPECT_TRUE(serialized.IsOk()) << serialized.GetError().Message();

    std::istringstream input(serialized.Unwrap());
    std::ostringstream output;
    std::string line;
    const std::string inspectorPrefix = "pane " + Encode("duct.editor.pane.scene.inspector") + " ";
    while (std::getline(input, line)) {
        if (line == "DUCT_EDITOR_WORKSPACE_LAYOUT 3") {
            output << "DUCT_EDITOR_WORKSPACE_LAYOUT 2\n";
            continue;
        }
        if (!line.starts_with(inspectorPrefix)) {
            output << line << '\n';
            continue;
        }

        std::istringstream record(line);
        std::vector<std::string> tokens;
        for (std::string token; record >> token;) {
            tokens.push_back(std::move(token));
        }
        EXPECT_EQ(tokens.size(), 18U);
        tokens.insert(tokens.begin() + 13, std::to_string(scene_preset_nodes::Panels.Value()));
        for (std::size_t index = 0; index < tokens.size(); ++index) {
            output << (index == 0 ? "" : " ") << tokens[index];
        }
        output << '\n';
    }
    return output.str();
}

auto MakeV1Text(bool toolboxExpanded, bool toolboxActive, bool auxiliaryToolHost) -> std::string {
    const auto workspaceBlob = MakeNativeBlob("duct.editor.dock.scene", 60'000);
    const auto toolBlob = MakeNativeBlob("duct.editor.dock.tool.inspector", 61'000);
    std::ostringstream out;
    out << "DUCT_EDITOR_WORKSPACE_LAYOUT 1\n";
    out << "hosts " << (auxiliaryToolHost ? 2 : 1) << '\n';
    out << "host 1 0 " << Encode("duct.editor.primary") << " 0 - 0\n";
    if (auxiliaryToolHost) {
        out << "host 3 2 " << Encode("duct.editor.tool.inspector") << " 2001 "
            << Encode("duct.editor.dock.tool.inspector") << " 0\n";
    }
    out << "workspace_hosts 1\n";
    out << "workspace_host 11 1 1 101 1 101\n";
    out << "workspaces 1\n";
    out << "workspace 101 0 " << Encode("duct.editor.workspace.scene") << " 1001 "
        << Encode("duct.editor.dock.scene") << ' ' << Encode("duct.editor.preset.scene.v1")
        << " 0 0 -\n";
    out << "panes 3\n";
    out << "pane " << Encode("duct.editor.pane.scene.toolbox") << " 1 0 0 101 3001 1 1001 1 "
        << (toolboxExpanded ? 1 : 0) << " 0\n";
    out << "pane " << Encode("duct.editor.pane.scene.viewport") << " 2 1 0 101 3002 1 1001 1 1 0\n";
    out << "pane " << Encode("duct.editor.pane.scene.inspector") << " 3 3 0 101 3003 "
        << (auxiliaryToolHost ? 3 : 1) << ' ' << (auxiliaryToolHost ? 2001 : 1001)
        << " 1 1 1 101 180 0 0 0 0.5 0\n";
    out << "active 101 " << (toolboxActive ? 1 : 3) << '\n';
    out << "dock_hosts " << (auxiliaryToolHost ? 2 : 1) << '\n';
    out << "dock_host 1001 1 " << Encode(workspaceBlob.hostStableId) << ' '
        << Encode(workspaceBlob.nativePayload) << '\n';
    if (auxiliaryToolHost) {
        out << "dock_host 2001 1 " << Encode(toolBlob.hostStableId) << ' '
            << Encode(toolBlob.nativePayload) << '\n';
    }
    out << "end\n";
    return out.str();
}

auto HasDiagnostic(const std::vector<std::string>& diagnostics, std::string_view needle) -> bool {
    return std::ranges::any_of(diagnostics, [needle](const std::string& diagnostic) {
        return diagnostic.find(needle) != std::string::npos;
    });
}

TEST(EditorWorkspacePersistence, V3RoundTripsProductStateAndHostScopedDockBlobs) {
    auto bundle = MakeBundle();
    ASSERT_TRUE(ValidateEditorWorkspaceLayoutDocument(bundle.product).IsOk());

    auto serialized = SerializeEditorWorkspaceLayout(bundle);
    ASSERT_TRUE(serialized.IsOk()) << serialized.GetError().Message();
    auto loaded = DeserializeEditorWorkspaceLayout(serialized.Unwrap());

    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    const auto& restored = loaded.Unwrap();
    EXPECT_EQ(restored.product.schemaVersion, 3U);
    ASSERT_EQ(restored.product.workspaces.size(), 1U);
    EXPECT_FALSE(restored.product.workspaces[0].shellState.contextDeckOpen);
    EXPECT_FLOAT_EQ(restored.product.workspaces[0].shellState.panelWidthLogical, 360.0F);
    ASSERT_EQ(restored.product.workspaces[0].dockRegions.size(), 3U);
    ASSERT_EQ(restored.product.panes.size(), 4U);
    ASSERT_TRUE(restored.product.panes[1].state.returnAnchor.has_value());
    EXPECT_EQ(restored.product.panes[1].state.returnAnchor->region, EditorDockRegion::Panels);
    EXPECT_EQ(restored.product.activePane, Pane(1));
    ASSERT_EQ(restored.dockHosts.size(), 3U);
    ASSERT_TRUE(restored.dockHosts[0].blob.has_value());
    EXPECT_EQ(restored.dockHosts[0].blob->nativePayload, bundle.dockHosts[0].blob->nativePayload);
    EXPECT_FALSE(restored.dockHosts[1].blob.has_value());
}

TEST(EditorWorkspacePersistence, V3RoundTripsClosedPaneIdentityAndReturnAnchor) {
    auto bundle = MakeBundle();
    auto& pane = bundle.product.panes[1].state;
    const auto instance = pane.id;
    const auto dockPane = pane.dockPane;
    ASSERT_TRUE(pane.returnAnchor.has_value());
    pane.open = false;
    pane.windowHost.reset();
    pane.dockHost.reset();

    auto serialized = SerializeEditorWorkspaceLayout(bundle);
    ASSERT_TRUE(serialized.IsOk()) << serialized.GetError().Message();
    auto loaded = DeserializeEditorWorkspaceLayout(serialized.Unwrap());

    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    const auto& restored = loaded.Unwrap().product.panes[1].state;
    EXPECT_EQ(restored.id, instance);
    EXPECT_EQ(restored.dockPane, dockPane);
    EXPECT_FALSE(restored.open);
    EXPECT_FALSE(restored.windowHost.has_value());
    EXPECT_FALSE(restored.dockHost.has_value());
    ASSERT_TRUE(restored.returnAnchor.has_value());
    EXPECT_EQ(restored.returnAnchor->region, EditorDockRegion::Panels);
}

TEST(EditorWorkspacePersistence, V2MigratesStableSiblingAndPreservesNativeBlobs) {
    const auto expectedPayload = MakeBundle().dockHosts[0].blob->nativePayload;
    auto migrated = DeserializeEditorWorkspaceLayout(MakeV2Text(true));

    ASSERT_TRUE(migrated.IsOk()) << migrated.GetError().Message();
    EXPECT_EQ(migrated.Unwrap().product.schemaVersion, 3U);
    ASSERT_TRUE(migrated.Unwrap().product.panes[1].state.returnAnchor.has_value());
    EXPECT_EQ(migrated.Unwrap().product.panes[1].state.returnAnchor->sibling, Pane(4));
    ASSERT_TRUE(migrated.Unwrap().dockHosts[0].blob.has_value());
    EXPECT_EQ(migrated.Unwrap().dockHosts[0].blob->nativePayload, expectedPayload);
    EXPECT_TRUE(HasDiagnostic(migrated.Unwrap().diagnostics, "schema v2 to schema v3"));
}

TEST(EditorWorkspacePersistence, V2ClearsAnchorWithoutStableSibling) {
    auto migrated = DeserializeEditorWorkspaceLayout(MakeV2Text(false));

    ASSERT_TRUE(migrated.IsOk()) << migrated.GetError().Message();
    EXPECT_FALSE(migrated.Unwrap().product.panes[1].state.returnAnchor.has_value());
    EXPECT_TRUE(
        HasDiagnostic(migrated.Unwrap().diagnostics, "return anchor without a stable sibling"));
}

TEST(EditorWorkspacePersistence, V1MigratesToolboxStateForExpandedAndCollapsedLayouts) {
    for (const bool expanded : {false, true}) {
        auto migrated = DeserializeEditorWorkspaceLayout(MakeV1Text(expanded, false, false));
        ASSERT_TRUE(migrated.IsOk()) << migrated.GetError().Message();
        ASSERT_EQ(migrated.Unwrap().product.workspaces.size(), 1U);
        EXPECT_EQ(migrated.Unwrap().product.workspaces[0].shellState.contextDeckOpen, expanded);
        EXPECT_EQ(migrated.Unwrap().product.workspaces[0].dockRegions.size(), 3U);
        EXPECT_EQ(migrated.Unwrap().product.panes.size(), 2U);
        EXPECT_TRUE(
            std::ranges::none_of(migrated.Unwrap().product.panes, [](const EditorPaneRecord& pane) {
                return pane.stableId.find("toolbox") != std::string::npos;
            }));
        EXPECT_TRUE(HasDiagnostic(migrated.Unwrap().diagnostics, "schema v1 to schema v3"));
        EXPECT_TRUE(HasDiagnostic(migrated.Unwrap().diagnostics, "Discarded schema v1 native"));
        EXPECT_TRUE(HasDiagnostic(migrated.Unwrap().diagnostics, "Cleared schema v1 return"));
    }
}

TEST(EditorWorkspacePersistence, V1ActiveToolboxFallsBackToOpenSceneViewport) {
    auto migrated = DeserializeEditorWorkspaceLayout(MakeV1Text(true, true, false));

    ASSERT_TRUE(migrated.IsOk()) << migrated.GetError().Message();
    EXPECT_EQ(migrated.Unwrap().product.activePane, Pane(2));
}

TEST(EditorWorkspacePersistence, V1AuxiliaryToolHostReturnsPaneToPrimaryRegion) {
    auto migrated = DeserializeEditorWorkspaceLayout(MakeV1Text(true, false, true));

    ASSERT_TRUE(migrated.IsOk()) << migrated.GetError().Message();
    const auto inspector =
        std::ranges::find_if(migrated.Unwrap().product.panes, [](const auto& pane) {
            return pane.state.kind == EditorPaneKind::Inspector;
        });
    ASSERT_NE(inspector, migrated.Unwrap().product.panes.end());
    EXPECT_EQ(inspector->state.windowHost, Window(1));
    EXPECT_EQ(inspector->state.dockHost, DockHost((101U << 2U) | 2U));
    EXPECT_FALSE(inspector->state.returnAnchor.has_value());
    EXPECT_TRUE(HasDiagnostic(migrated.Unwrap().diagnostics, "auxiliary workspace and tool-host"));
    EXPECT_EQ(migrated.Unwrap().dockHosts.size(), 3U);
    EXPECT_TRUE(std::ranges::all_of(migrated.Unwrap().dockHosts,
                                    [](const auto& host) { return !host.blob.has_value(); }));
}

TEST(EditorWorkspacePersistence, MigratedV1CanRoundTripAsV3) {
    auto migrated = DeserializeEditorWorkspaceLayout(MakeV1Text(false, true, true));
    ASSERT_TRUE(migrated.IsOk()) << migrated.GetError().Message();
    auto serialized = SerializeEditorWorkspaceLayout(migrated.Unwrap());
    ASSERT_TRUE(serialized.IsOk()) << serialized.GetError().Message();
    EXPECT_EQ(serialized.Unwrap().find("DUCT_EDITOR_WORKSPACE_LAYOUT 3"), 0U);
    auto loaded = DeserializeEditorWorkspaceLayout(serialized.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_EQ(loaded.Unwrap().product.workspaces[0].dockRegions.size(), 3U);
    EXPECT_EQ(loaded.Unwrap().product.workspaces[0].shellState.contextDeckOpen, false);
    EXPECT_EQ(loaded.Unwrap().product.activePane, Pane(2));
}

TEST(EditorWorkspacePersistence, ValidatorRejectsMissingAndDuplicateRegions) {
    auto missing = MakeDocument();
    missing.workspaces[0].dockRegions.pop_back();
    EXPECT_TRUE(ValidateEditorWorkspaceLayoutDocument(missing).IsErr());

    auto duplicate = MakeDocument();
    duplicate.workspaces[0].dockRegions[2].dockHost = DockHost(402);
    EXPECT_TRUE(ValidateEditorWorkspaceLayoutDocument(duplicate).IsErr());
}

TEST(EditorWorkspacePersistence, ProductOnlyCapturePersistsNoNativeHostBlobs) {
    const std::array sources = {
        EditorDockHostCaptureSource{.dockHost = DockHost(401)},
        EditorDockHostCaptureSource{.dockHost = DockHost(402)},
        EditorDockHostCaptureSource{.dockHost = DockHost(403)},
    };

    auto captured = CaptureEditorWorkspaceLayout(MakeDocument(), sources);

    ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
    ASSERT_EQ(captured.Unwrap().dockHosts.size(), 3U);
    EXPECT_TRUE(std::ranges::none_of(captured.Unwrap().dockHosts,
                                     [](const auto& host) { return host.blob.has_value(); }));
}

TEST(EditorWorkspacePersistence, NativeCaptureRequiresAnExplicitRuntime) {
    std::array sources = {
        EditorDockHostCaptureSource{.dockHost = DockHost(401)},
        EditorDockHostCaptureSource{.dockHost = DockHost(402)},
        EditorDockHostCaptureSource{.dockHost = DockHost(403)},
    };
    sources[0].mode = EditorDockHostCaptureMode::NativeSnapshot;

    auto captured = CaptureEditorWorkspaceLayout(MakeDocument(), sources);

    EXPECT_TRUE(captured.IsErr());
}

TEST(EditorWorkspacePersistence, ProductOnlyRestoreUsesPresetWithoutDiagnostic) {
    auto bundle = MakeBundle();
    for (auto& host : bundle.dockHosts) {
        host.blob.reset();
    }

    auto recovery = PrepareEditorWorkspaceLayoutRestore(bundle);

    ASSERT_TRUE(recovery.IsOk()) << recovery.GetError().Message();
    EXPECT_TRUE(recovery.Unwrap().diagnostics.empty());
    EXPECT_TRUE(std::ranges::all_of(recovery.Unwrap().dockHosts, [](const auto& host) {
        return host.mode == EditorDockHostRestoreMode::DeterministicPreset &&
               !host.blob.has_value() && host.diagnostic.empty();
    }));
}

TEST(EditorWorkspacePersistence, ValidatorRejectsPaneAndAnchorRegionMismatch) {
    auto wrongHost = MakeDocument();
    wrongHost.panes[1].state.dockHost = DockHost(403);
    EXPECT_TRUE(ValidateEditorWorkspaceLayoutDocument(wrongHost).IsErr());

    auto wrongAnchor = MakeDocument();
    wrongAnchor.panes[1].state.returnAnchor->region = EditorDockRegion::Utilities;
    EXPECT_TRUE(ValidateEditorWorkspaceLayoutDocument(wrongAnchor).IsErr());

    auto splitWithoutSibling = MakeDocument();
    auto& anchor = *splitWithoutSibling.panes[1].state.returnAnchor;
    anchor.sibling.reset();
    anchor.splitDirection = EditorDockSplitDirection::Vertical;
    anchor.placement = EditorDockPlacementRelative::After;
    EXPECT_TRUE(ValidateEditorWorkspaceLayoutDocument(splitWithoutSibling).IsErr());
}

TEST(EditorWorkspacePersistence, CorruptNativeBlobOnlyFallsBackItsOwnHost) {
    auto bundle = MakeBundle();
    bundle.dockHosts[1].blob = MakeNativeBlob("duct.editor.workspace.scene.panels", 51'000);
    bundle.dockHosts[2].blob = MakeNativeBlob("duct.editor.workspace.scene.utilities", 52'000);
    bundle.dockHosts[1].blob->nativePayload = "corrupt";

    auto recovery = PrepareEditorWorkspaceLayoutRestore(bundle);

    ASSERT_TRUE(recovery.IsOk()) << recovery.GetError().Message();
    ASSERT_EQ(recovery.Unwrap().dockHosts.size(), 3U);
    EXPECT_EQ(recovery.Unwrap().dockHosts[0].mode, EditorDockHostRestoreMode::NativeBlob);
    EXPECT_EQ(recovery.Unwrap().dockHosts[1].mode, EditorDockHostRestoreMode::DeterministicPreset);
    EXPECT_EQ(recovery.Unwrap().dockHosts[2].mode, EditorDockHostRestoreMode::NativeBlob);
    EXPECT_TRUE(recovery.Unwrap().dockHosts[1].blob == std::nullopt);
    EXPECT_FALSE(recovery.Unwrap().dockHosts[1].diagnostic.empty());
    EXPECT_EQ(recovery.Unwrap().diagnostics.size(), 1U);
}

TEST(EditorWorkspacePersistence, AtomicallySavesAndLoadsV3Bundle) {
    auto temp = duct::tests::TempDir::Create("editor_workspace_persistence").Unwrap();
    const auto path = temp.Path() / "workspace_layout.duct";
    const auto bundle = MakeBundle();

    auto saved = SaveEditorWorkspaceLayoutAtomic(bundle, path);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    auto loaded = LoadEditorWorkspaceLayout(path);

    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_EQ(loaded.Unwrap().product.activePane, Pane(1));
    EXPECT_EQ(loaded.Unwrap().dockHosts.size(), 3U);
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

} // namespace
