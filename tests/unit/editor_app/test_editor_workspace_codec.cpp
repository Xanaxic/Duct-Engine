#include "editor-app/app/workspace/editor_workspace_codec.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include "editor-app/app/workspace/editor_pane_registry.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>

namespace {

using duct::Result;
using namespace duct::editor;

class CodecPaneProvider final : public IEditorPaneProvider {
  public:
    [[nodiscard]] auto EvaluateAvailability(const EditorPaneAvailabilityContext&) const
        -> Result<EditorSurfaceAvailability> override {
        return Result<EditorSurfaceAvailability>::Ok(
            {.state = EditorSurfaceAvailabilityState::Ready});
    }

    [[nodiscard]] auto Draw(const EditorPaneDrawContext&) const -> Result<void> override {
        return Result<void>::Ok();
    }
};

[[nodiscard]] auto PaneKey(std::string_view value) -> EditorPaneStableKey {
    return {.value = std::string(value)};
}

[[nodiscard]] auto MakeRegistry() -> FrozenEditorPaneRegistry {
    EditorPaneRegistry registry;
    const auto registerPane = [&](std::string_view key, EditorPaneCategory category) {
        return registry.RegisterPane({
            .stableKey = PaneKey(key),
            .title = std::string(key),
            .icon = duct::ui_theme::EditorIconRole::EditorPanel,
            .category = category,
            .capabilities = EditorPaneCapabilities::Close | EditorPaneCapabilities::Tab |
                            EditorPaneCapabilities::Split | EditorPaneCapabilities::Float,
            .sizeContract =
                {
                    .ideal = {.width = 300.0F, .height = 300.0F},
                    .usableMinimum = {.width = 180.0F, .height = 160.0F},
                    .emergencyMinimum = {.width = 140.0F, .height = 100.0F},
                },
            .provider = std::make_unique<CodecPaneProvider>(),
        });
    };
    EXPECT_TRUE(registerPane("scene.hierarchy", EditorPaneCategory::Panel).IsOk());
    EXPECT_TRUE(registerPane("scene.inspector", EditorPaneCategory::Panel).IsOk());
    EXPECT_TRUE(registerPane("scene.asset_browser", EditorPaneCategory::Utility).IsOk());
    EXPECT_TRUE(registerPane("scene.console", EditorPaneCategory::Utility).IsOk());
    EXPECT_TRUE(registerPane("scene.output_log", EditorPaneCategory::Utility).IsOk());
    EXPECT_TRUE(registerPane("plugin.metrics", EditorPaneCategory::Utility).IsOk());
    return std::move(registry.Freeze()).Unwrap();
}

[[nodiscard]] auto AddNode(EditorWorkspaceNodeArena& nodes, EditorWorkspaceNodeContent content)
    -> EditorWorkspaceNodeId {
    return std::move(nodes.AddNode(std::move(content))).Unwrap();
}

[[nodiscard]] auto MakeAcceptedState() -> EditorWorkspaceAcceptedState {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto hierarchyGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {hierarchy}, .activePane = hierarchy});
    const auto primaryRoot = AddNode(nodes, EditorWorkspaceBinarySplit{
                                                .axis = EditorWorkspaceSplitAxis::LeftRight,
                                                .first = viewport,
                                                .second = hierarchyGroup,
                                                .ratio = 0.68F,
                                            });
    const auto console = PaneKey("scene.console");
    const auto consoleGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {console}, .activePane = console});

    EditorWorkspaceNodeArena recoveryNodes;
    const auto output = PaneKey("scene.output_log");
    const auto recoveryRoot = AddNode(
        recoveryNodes, EditorWorkspacePaneGroup{.tabs = {console, output}, .activePane = console});
    const EditorWorkspaceRecoveryGroupId floatingGroup{1U};

    return {
        .layout =
            {
                .primaryRoot = primaryRoot,
                .floatingRoots = {{.root = consoleGroup,
                                   .logicalRect = {.x = 1120.0F,
                                                   .y = 80.0F,
                                                   .width = 420.0F,
                                                   .height = 360.0F}}},
                .nodes = std::move(nodes),
            },
        .anchors = {.viewportLeaf = viewport, .mainWorkAreaRoot = viewport},
        .toolStation =
            {
                .placement =
                    EditorWorkspaceFloatingToolStationPlacement{
                        .logicalRect = {.x = 40.0F, .y = 60.0F, .width = 300.0F, .height = 500.0F}},
                .visible = true,
                .contextDeckExpanded = true,
            },
        .hidden =
            {
                .panes =
                    {
                        {.pane = PaneKey("scene.inspector"),
                         .recovery =
                             EditorWorkspaceDockedPaneRecovery{
                                 .candidates = {EditorWorkspaceTabRecoveryCandidate{
                                     .paneGroup = hierarchyGroup,
                                     .tabIndex = 1U,
                                 }}}},
                        {.pane = PaneKey("scene.asset_browser"),
                         .recovery = EditorWorkspaceDockedPaneRecovery{}},
                        {.pane = output,
                         .recovery = EditorWorkspaceFloatingPaneRecovery{.group = floatingGroup}},
                        {.pane = PaneKey("plugin.metrics"),
                         .recovery = EditorWorkspaceDockedPaneRecovery{}},
                    },
                .floatingGroups =
                    {{.id = floatingGroup,
                      .blueprint = {.root = recoveryRoot, .nodes = std::move(recoveryNodes)},
                      .placement =
                          EditorWorkspaceVisibleFloatingRecoveryPlacement{.root = consoleGroup}}},
            },
    };
}

[[nodiscard]] auto CodecContext(const FrozenEditorPaneRegistry& registry)
    -> EditorWorkspaceCodecContext {
    return {
        .paneRegistry = registry,
        .workspaceRect = {.x = 0.0F, .y = 0.0F, .width = 1800.0F, .height = 1000.0F},
        .viewportSizeContract =
            {
                .ideal = {.width = 640.0F, .height = 480.0F},
                .usableMinimum = {.width = 320.0F, .height = 240.0F},
                .emergencyMinimum = {.width = 240.0F, .height = 160.0F},
            },
        .splitterThickness = 4.0F,
        .paneTabHeight = 19.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
    };
}

TEST(EditorWorkspaceCodec, RoundTripsAcceptedProductStateDeterministically) {
    auto registry = MakeRegistry();
    auto accepted = MakeAcceptedState();

    auto encoded = EncodeEditorWorkspace(accepted, registry);
    ASSERT_TRUE(encoded.IsOk()) << encoded.GetError().Message();
    EXPECT_NE(encoded.Unwrap().find("\"schema\": \"duct.editor.workspace.layout\""),
              std::string::npos);
    EXPECT_NE(encoded.Unwrap().find("\"version\": 3"), std::string::npos);
    auto decoded = DecodeEditorWorkspace(encoded.Unwrap(), CodecContext(registry));
    ASSERT_TRUE(decoded.IsOk()) << decoded.GetError().Message();
    auto reencoded = EncodeEditorWorkspace(decoded.Unwrap(), registry);
    ASSERT_TRUE(reencoded.IsOk()) << reencoded.GetError().Message();
    EXPECT_EQ(reencoded.Unwrap(), encoded.Unwrap());
}

TEST(EditorWorkspaceCodec, RoundTripsBottomStripRootAndSpanAsOneAnchor) {
    auto registry = MakeRegistry();
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto asset = PaneKey("scene.asset_browser");
    const auto bottom =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {asset}, .activePane = asset});
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::TopBottom,
                                         .first = viewport,
                                         .second = bottom,
                                         .ratio = 0.7F,
                                     });
    const EditorBottomStripSpan span{
        .left = EditorBottomStripLeftBoundary::Viewport,
        .right = EditorBottomStripRightBoundary::Workspace,
    };
    const EditorWorkspaceAcceptedState accepted{
        .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
        .anchors = {.viewportLeaf = viewport,
                    .mainWorkAreaRoot = viewport,
                    .bottomStrip = SceneWorkspaceBottomStrip{.root = bottom,
                                                             .span = span,
                                                             .collapsed = true,
                                                             .rememberedHeight = 240.0F}},
        .toolStation = {.placement = EditorWorkspaceDockedToolStationPlacement{}, .visible = false},
    };

    auto encoded = EncodeEditorWorkspace(accepted, registry);
    ASSERT_TRUE(encoded.IsOk()) << encoded.GetError().Message();
    EXPECT_NE(encoded.Unwrap().find("\"bottomStrip\""), std::string::npos);
    EXPECT_NE(encoded.Unwrap().find("\"left\": \"viewport\""), std::string::npos);
    EXPECT_NE(encoded.Unwrap().find("\"right\": \"workspace\""), std::string::npos);
    EXPECT_NE(encoded.Unwrap().find("\"collapsed\": true"), std::string::npos);
    EXPECT_NE(encoded.Unwrap().find("\"rememberedHeight\": 240"), std::string::npos);
    auto decoded = DecodeEditorWorkspace(encoded.Unwrap(), CodecContext(registry));
    ASSERT_TRUE(decoded.IsOk()) << decoded.GetError().Message();
    ASSERT_TRUE(decoded.Unwrap().anchors.bottomStrip.has_value());
    EXPECT_EQ(decoded.Unwrap().anchors.bottomStrip->span, span);
    EXPECT_TRUE(decoded.Unwrap().anchors.bottomStrip->collapsed);
    EXPECT_FLOAT_EQ(decoded.Unwrap().anchors.bottomStrip->rememberedHeight, 240.0F);
}

TEST(EditorWorkspaceCodec, ReadsVersion2BottomStripSpanWithoutRejectingSavedLayout) {
    auto registry = MakeRegistry();
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto asset = PaneKey("scene.asset_browser");
    const auto bottom =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {asset}, .activePane = asset});
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::TopBottom,
                                         .first = viewport,
                                         .second = bottom,
                                         .ratio = 0.7F,
                                     });
    const EditorBottomStripSpan span{
        .left = EditorBottomStripLeftBoundary::Viewport,
        .right = EditorBottomStripRightBoundary::Workspace,
    };
    const EditorWorkspaceAcceptedState accepted{
        .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
        .anchors = {.viewportLeaf = viewport,
                    .mainWorkAreaRoot = viewport,
                    .bottomStrip = SceneWorkspaceBottomStrip{.root = bottom, .span = span}},
        .toolStation = {.placement = EditorWorkspaceDockedToolStationPlacement{}, .visible = false},
    };

    auto encoded = EncodeEditorWorkspace(accepted, registry);
    ASSERT_TRUE(encoded.IsOk()) << encoded.GetError().Message();
    auto version2 = encoded.Unwrap();
    const auto version = version2.find("\"version\": 3");
    ASSERT_NE(version, std::string::npos);
    version2.replace(version, std::string_view{"\"version\": 3"}.size(), "\"version\": 2");
    const auto collapseField = version2.find("\"collapsed\"");
    ASSERT_NE(collapseField, std::string::npos);
    const auto objectEnd = version2.find('}', version2.find("\"rememberedHeight\""));
    ASSERT_NE(objectEnd, std::string::npos);
    const auto eraseFrom = version2.rfind(',', collapseField);
    ASSERT_NE(eraseFrom, std::string::npos);
    version2.erase(eraseFrom, objectEnd - eraseFrom);
    EXPECT_EQ(version2.find("\"collapsed\""), std::string::npos);
    EXPECT_EQ(version2.find("\"rememberedHeight\""), std::string::npos);

    auto decoded = DecodeEditorWorkspace(version2, CodecContext(registry));
    ASSERT_TRUE(decoded.IsOk()) << decoded.GetError().Message();
    ASSERT_TRUE(decoded.Unwrap().anchors.bottomStrip.has_value());
    EXPECT_EQ(decoded.Unwrap().anchors.bottomStrip->span, span);
    EXPECT_FALSE(decoded.Unwrap().anchors.bottomStrip->collapsed);
    EXPECT_GT(decoded.Unwrap().anchors.bottomStrip->rememberedHeight, 0.0F);

    auto upgraded = EncodeEditorWorkspace(decoded.Unwrap(), registry);
    ASSERT_TRUE(upgraded.IsOk()) << upgraded.GetError().Message();
    EXPECT_NE(upgraded.Unwrap().find("\"version\": 3"), std::string::npos);
    EXPECT_NE(upgraded.Unwrap().find("\"collapsed\""), std::string::npos);
}

TEST(EditorWorkspaceCodec, RejectsUnknownSchemaVersionWithoutPartialState) {
    auto registry = MakeRegistry();
    auto encoded = std::move(EncodeEditorWorkspace(MakeAcceptedState(), registry)).Unwrap();
    const auto version = encoded.find("\"version\": 3");
    ASSERT_NE(version, std::string::npos);
    encoded.replace(version, std::string_view{"\"version\": 3"}.size(), "\"version\": 4");

    auto decoded = DecodeEditorWorkspace(encoded, CodecContext(registry));

    EXPECT_TRUE(decoded.IsErr());
}

TEST(EditorWorkspaceCodec, RejectsUnknownPaneStableKey) {
    auto registry = MakeRegistry();
    auto encoded = std::move(EncodeEditorWorkspace(MakeAcceptedState(), registry)).Unwrap();
    const auto pane = encoded.find("scene.hierarchy");
    ASSERT_NE(pane, std::string::npos);
    encoded.replace(pane, std::string_view{"scene.hierarchy"}.size(), "scene.missing");

    auto decoded = DecodeEditorWorkspace(encoded, CodecContext(registry));

    EXPECT_TRUE(decoded.IsErr());
}

TEST(EditorWorkspaceCodec, RejectsCorruptProductTree) {
    auto registry = MakeRegistry();
    auto encoded = std::move(EncodeEditorWorkspace(MakeAcceptedState(), registry)).Unwrap();
    const auto second = encoded.find("\"second\": 2");
    ASSERT_NE(second, std::string::npos);
    encoded.replace(second, std::string_view{"\"second\": 2"}.size(), "\"second\": 1");

    auto decoded = DecodeEditorWorkspace(encoded, CodecContext(registry));

    EXPECT_TRUE(decoded.IsErr());
}

TEST(EditorWorkspaceCodec, RejectsLayoutThatCannotFitCurrentGeometry) {
    auto registry = MakeRegistry();
    auto encoded = std::move(EncodeEditorWorkspace(MakeAcceptedState(), registry)).Unwrap();
    auto context = CodecContext(registry);
    context.workspaceRect.width = 120.0F;
    context.workspaceRect.height = 100.0F;

    auto decoded = DecodeEditorWorkspace(encoded, context);

    EXPECT_TRUE(decoded.IsErr());
}

TEST(EditorWorkspaceCodec, InvalidStateCannotReplaceExistingFile) {
    auto registry = MakeRegistry();
    auto accepted = MakeAcceptedState();
    accepted.hidden.panes.push_back({
        .pane = PaneKey("scene.hierarchy"),
        .recovery = EditorWorkspaceDockedPaneRecovery{},
    });
    const auto directory =
        std::filesystem::temp_directory_path() / "duct_editor_workspace_invalid_save_test";
    const auto path = directory / "editor_workspace.json";
    std::error_code fileError;
    std::filesystem::create_directories(directory, fileError);
    ASSERT_FALSE(fileError);
    constexpr std::string_view original = "preserve this file";
    {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << original;
    }

    auto saved = SaveEditorWorkspaceAtomic(accepted, path, registry);

    EXPECT_TRUE(saved.IsErr());
    std::ifstream input(path, std::ios::binary);
    const std::string retained{std::istreambuf_iterator<char>(input),
                               std::istreambuf_iterator<char>()};
    EXPECT_EQ(retained, original);
    std::filesystem::remove_all(directory, fileError);
}

TEST(EditorWorkspaceCodec, SavesAndLoadsEditorWorkspaceAtomically) {
    auto registry = MakeRegistry();
    const auto directory =
        std::filesystem::temp_directory_path() / "duct_editor_workspace_codec_test";
    const auto path = directory / "editor_workspace.json";
    std::error_code cleanupError;
    std::filesystem::remove_all(directory, cleanupError);

    auto saved = SaveEditorWorkspaceAtomic(MakeAcceptedState(), path, registry);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    auto loaded = LoadEditorWorkspace(path, CodecContext(registry));
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_TRUE(ValidateEditorWorkspaceAcceptedState(loaded.Unwrap(), registry).IsOk());

    std::filesystem::remove_all(directory, cleanupError);
}

} // namespace
