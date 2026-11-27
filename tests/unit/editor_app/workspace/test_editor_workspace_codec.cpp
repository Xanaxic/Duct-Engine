#include "editor-app/app/workspace/editor_workspace_codec.h"

#include "editor_workspace_test_fixture.h"
#include "engine/core/error/error_code.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using duct::ErrorCode;
using namespace duct::editor;
using namespace duct::editor::test;

[[nodiscard]] auto CodecContext(const FrozenPaneRegistry& registry,
                                ::duct::editor::workspace::LogicalRect workspaceRect =
                                    {.x = 0.0F, .y = 0.0F, .width = 1600.0F, .height = 900.0F})
    -> ::duct::editor::workspace::CodecContext {
    return {
        .paneRegistry = registry,
        .workspaceRect = workspaceRect,
        .viewportSizeContract =
            {
                .ideal = {.width = 960.0F, .height = 640.0F},
                .usableMinimum = {.width = 640.0F, .height = 360.0F},
                .emergencyMinimum = {.width = 480.0F, .height = 270.0F},
            },
        .splitterThickness = 4.0F,
        .paneTabHeight = 28.0F,
        .uiScale = duct::test::MakeLayoutScale(),
    };
}

[[nodiscard]] auto ReplaceOnce(std::string source, std::string_view expected,
                               std::string_view replacement) -> std::string {
    const auto position = source.find(expected);
    EXPECT_NE(position, std::string::npos);
    if (position != std::string::npos) {
        source.replace(position, expected.size(), replacement);
    }
    return source;
}

TEST(EditorWorkspaceCodec, CurrentSchemaRoundTripsExplicitProductRootsAndShellState) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    state.anchors.leftSideRememberedWidth = 308.0F;
    state.anchors.rightSideRememberedWidth = 412.0F;
    state.anchors.bottomStrip.rememberedHeight = 236.0F;
    state.anchors.bottomStrip.coverage = BottomStripCoverage::Full;
    ViewportWorkspaceState viewport;
    viewport.layoutMode = scene_viewport::LayoutMode::Three;
    viewport.activeSlot = 2;
    viewport.cameras[1].position = {3.0F, 24.0F, -5.0F};
    viewport.cameras[1].orthographicHeight = 17.0F;
    viewport.cameras[1].focusDistance = 24.0F;
    viewport.cameras[2].projection = ViewportProjection::Right;
    viewport.cameras[2].position = {12.0F, 4.0F, -3.0F};
    viewport.cameras[2].focusDistance = 12.0F;
    viewport.twoColumnsX = 0.3F;
    viewport.twoRowsY = 0.7F;
    viewport.threeRatios = {0.4F, 0.6F};
    viewport.fourRatios = {0.2F, 0.8F};
    viewport.renderModes = {ViewportRenderMode::Wireframe, ViewportRenderMode::Lit,
                            ViewportRenderMode::Lit, ViewportRenderMode::Wireframe};

    const auto encoded = ::duct::editor::workspace::Encode({state, viewport}, registry);

    ASSERT_TRUE(encoded.IsOk()) << encoded.GetError().Message();
    EXPECT_NE(encoded.Unwrap().find("\"version\": 7"), std::string::npos);
    EXPECT_NE(encoded.Unwrap().find("\"mainWorkAreaRoot\""), std::string::npos);
    EXPECT_NE(encoded.Unwrap().find("\"leftSideRoot\""), std::string::npos);
    EXPECT_NE(encoded.Unwrap().find("\"rightSideRoot\""), std::string::npos);
    EXPECT_NE(encoded.Unwrap().find("\"leftSideRememberedWidth\""), std::string::npos);
    EXPECT_NE(encoded.Unwrap().find("\"rightSideRememberedWidth\""), std::string::npos);
    EXPECT_NE(encoded.Unwrap().find("\"bottomStrip\""), std::string::npos);
    EXPECT_NE(encoded.Unwrap().find("\"coverage\": \"full\""), std::string::npos);
    EXPECT_EQ(encoded.Unwrap().find("\"placement\""), std::string::npos);

    const auto decoded =
        ::duct::editor::workspace::Decode(encoded.Unwrap(), CodecContext(registry));

    ASSERT_TRUE(decoded.IsOk()) << decoded.GetError().Message();
    const auto& restored = decoded.Unwrap().acceptedState;
    EXPECT_EQ(restored.anchors.mainWorkAreaRoot, restored.anchors.viewportLeaf);
    EXPECT_TRUE(restored.anchors.rightSideRoot.has_value());
    EXPECT_TRUE(restored.anchors.bottomStrip.root.has_value());
    EXPECT_FLOAT_EQ(restored.anchors.leftSideRememberedWidth, 308.0F);
    EXPECT_FLOAT_EQ(restored.anchors.rightSideRememberedWidth, 412.0F);
    EXPECT_FLOAT_EQ(restored.anchors.bottomStrip.rememberedHeight, 236.0F);
    EXPECT_EQ(restored.anchors.bottomStrip.coverage, BottomStripCoverage::Full);
    EXPECT_EQ(decoded.Unwrap().viewport.layoutMode, scene_viewport::LayoutMode::Three);
    EXPECT_EQ(decoded.Unwrap().viewport.activeSlot, 2U);
    EXPECT_EQ(decoded.Unwrap().viewport.renderModes, viewport.renderModes);
    EXPECT_FLOAT_EQ(decoded.Unwrap().viewport.twoColumnsX, viewport.twoColumnsX);
    EXPECT_FLOAT_EQ(decoded.Unwrap().viewport.twoRowsY, viewport.twoRowsY);
    EXPECT_FLOAT_EQ(decoded.Unwrap().viewport.threeRatios.x, viewport.threeRatios.x);
    EXPECT_FLOAT_EQ(decoded.Unwrap().viewport.threeRatios.y, viewport.threeRatios.y);
    EXPECT_FLOAT_EQ(decoded.Unwrap().viewport.fourRatios.x, viewport.fourRatios.x);
    EXPECT_FLOAT_EQ(decoded.Unwrap().viewport.fourRatios.y, viewport.fourRatios.y);
    for (std::size_t slot = 0; slot < kViewportSlotCount; ++slot) {
        const auto& actual = decoded.Unwrap().viewport.cameras[slot];
        const auto& expected = viewport.cameras[slot];
        EXPECT_EQ(actual.projection, expected.projection);
        EXPECT_EQ(actual.position, expected.position);
        EXPECT_FLOAT_EQ(actual.yawRadians, expected.yawRadians);
        EXPECT_FLOAT_EQ(actual.pitchRadians, expected.pitchRadians);
        EXPECT_FLOAT_EQ(actual.horizontalFovRadians, expected.horizontalFovRadians);
        EXPECT_FLOAT_EQ(actual.nearPlane, expected.nearPlane);
        EXPECT_FLOAT_EQ(actual.farPlane, expected.farPlane);
        EXPECT_FLOAT_EQ(actual.orthographicHeight, expected.orthographicHeight);
        EXPECT_FLOAT_EQ(actual.focusDistance, expected.focusDistance);
    }
}

TEST(EditorWorkspaceCodec, RequiresFourKnownViewportRenderModes) {
    auto registry = MakeScenePaneRegistry();
    const auto encoded = workspace::Encode({BuildDefaultWorkspace(registry), {}}, registry);
    ASSERT_TRUE(encoded.IsOk());
    const auto& document = encoded.Unwrap();
    const auto field = document.find("\"renderModes\"");
    ASSERT_NE(field, std::string::npos);
    const auto start = document.find('[', field);
    const auto end = document.find(']', start);
    ASSERT_NE(start, std::string::npos);
    ASSERT_NE(end, std::string::npos);
    auto missing = document;
    const auto comma = document.find(',', end);
    ASSERT_NE(comma, std::string::npos);
    missing.erase(field, comma + 1 - field);
    auto shortArray = document;
    shortArray.replace(start, end + 1 - start, "[\"Lit\",\"Lit\",\"Lit\"]");
    auto unknown = document;
    unknown.replace(start, end + 1 - start, "[\"Lit\",\"Wireframe\",\"Unlit\",\"Lit\"]");
    for (const auto& invalid : {missing, shortArray, unknown}) {
        const auto decoded = workspace::Decode(invalid, CodecContext(registry));
        ASSERT_TRUE(decoded.IsErr());
        EXPECT_EQ(decoded.GetError().Code(), ErrorCode::InvalidData);
    }
}

TEST(EditorWorkspaceCodec, RejectsInvalidSplitRatiosAtThePersistenceBoundary) {
    auto registry = MakeScenePaneRegistry();
    const auto accepted = BuildDefaultWorkspace(registry);
    for (const float invalid : {std::numeric_limits<float>::quiet_NaN(), 0.0F, -0.2F, 1.0F, 1.2F}) {
        ViewportWorkspaceState viewport;
        for (float* ratio :
             {&viewport.twoColumnsX, &viewport.twoRowsY, &viewport.threeRatios.x,
              &viewport.threeRatios.y, &viewport.fourRatios.x, &viewport.fourRatios.y}) {
            *ratio = invalid;
            EXPECT_TRUE(ValidateViewportWorkspaceState(viewport).IsErr());
            EXPECT_TRUE(workspace::Encode({accepted, viewport}, registry).IsErr());
            *ratio = 0.5F;
        }
    }
    const auto encoded = workspace::Encode({accepted, {}}, registry).Unwrap();
    for (const std::string_view invalid : {"0", "-0.2", "1", "1.2", "\"NaN\"", "1e9999"}) {
        const auto text = ReplaceOnce(encoded, "\"x\": 0.5", "\"x\": " + std::string(invalid));
        EXPECT_TRUE(workspace::Decode(text, CodecContext(registry)).IsErr());
    }
}

TEST(EditorWorkspaceCodec, RoundTripsAllFiveViewportProjectionNames) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const std::array choices{
        std::pair{ViewportProjection::Perspective, "Perspective"},
        std::pair{ViewportProjection::Top, "Top"},
        std::pair{ViewportProjection::Front, "Front"},
        std::pair{ViewportProjection::Left, "Left"},
        std::pair{ViewportProjection::Right, "Right"},
    };
    for (const auto& [projection, name] : choices) {
        SCOPED_TRACE(name);
        ViewportWorkspaceState viewport;
        viewport.cameras[0].projection = projection;
        auto encoded = workspace::Encode({state, viewport}, registry);
        ASSERT_TRUE(encoded.IsOk());
        EXPECT_NE(encoded.Unwrap().find(std::string("\"projection\": \"") + name + "\""),
                  std::string::npos);
        auto decoded = workspace::Decode(encoded.Unwrap(), CodecContext(registry));
        ASSERT_TRUE(decoded.IsOk()) << decoded.GetError().Message();
        EXPECT_EQ(decoded.Unwrap().viewport.cameras[0].projection, projection);
    }
}

TEST(EditorWorkspaceCodec, RejectsSideProjectionName) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    auto encoded = workspace::Encode({state, {}}, registry);
    ASSERT_TRUE(encoded.IsOk());
    auto decoded = workspace::Decode(
        ReplaceOnce(encoded.Unwrap(), "\"projection\": \"Right\"", "\"projection\": \"Side\""),
        CodecContext(registry));
    ASSERT_TRUE(decoded.IsErr());
    EXPECT_EQ(decoded.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceCodec, RequiresFiniteFocusDistanceAndClampsItsLowerBound) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    ViewportWorkspaceState viewport;
    viewport.cameras[0].focusDistance = 8;
    const auto encoded = workspace::Encode({state, viewport}, registry);
    ASSERT_TRUE(encoded.IsOk());
    auto missing = encoded.Unwrap();
    const auto field = missing.find("\"focusDistance\": 8");
    ASSERT_NE(field, std::string::npos);
    const auto begin = missing.rfind(',', field);
    const auto end = missing.find('\n', field);
    ASSERT_NE(begin, std::string::npos);
    ASSERT_NE(end, std::string::npos);
    missing.erase(begin, end - begin);
    EXPECT_TRUE(workspace::Decode(missing, CodecContext(registry)).IsErr());
    const auto clamped = workspace::Decode(
        ReplaceOnce(encoded.Unwrap(), "\"focusDistance\": 8", "\"focusDistance\": -1"),
        CodecContext(registry));
    ASSERT_TRUE(clamped.IsOk()) << clamped.GetError().Message();
    EXPECT_EQ(clamped.Unwrap().viewport.cameras[0].focusDistance, kMinimumViewportFocusDistance);
    for (const float invalid :
         {std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        viewport.cameras[0].focusDistance = invalid;
        EXPECT_TRUE(workspace::Encode({state, viewport}, registry).IsErr());
    }
}

TEST(EditorWorkspaceCodec, FloatingTreeAndPlacementRoundTripWithoutPersistingRuntimeIdentity) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    ASSERT_TRUE(state.anchors.bottomStrip.root.has_value());
    ASSERT_TRUE(::duct::editor::workspace::RemovePaneTab(
                    state.layout, *state.anchors.bottomStrip.root, ScenePaneKeys().output)
                    .IsOk());
    const auto floatingRoot =
        AddNode(state.layout.nodes,
                ::duct::editor::workspace::PaneGroup{.tabs = {ScenePaneKeys().output},
                                                     .activePane = ScenePaneKeys().output});
    const ::duct::editor::workspace::LogicalRect placement{
        .x = 148.0F,
        .y = 172.0F,
        .width = 512.0F,
        .height = 384.0F,
    };
    state.layout.floatingRoots.push_back({
        .windowId = ::duct::editor::workspace::FloatingWindowId{91},
        .root = floatingRoot,
        .logicalRect = placement,
    });

    const auto encoded = ::duct::editor::workspace::Encode({state, {}}, registry);
    ASSERT_TRUE(encoded.IsOk()) << encoded.GetError().Message();
    const auto decoded =
        ::duct::editor::workspace::Decode(encoded.Unwrap(), CodecContext(registry));

    ASSERT_TRUE(decoded.IsOk()) << decoded.GetError().Message();
    ASSERT_EQ(decoded.Unwrap().acceptedState.layout.floatingRoots.size(), 1U);
    const auto& restored = decoded.Unwrap().acceptedState.layout.floatingRoots.front();
    EXPECT_FALSE(restored.windowId.IsValid());
    EXPECT_EQ(restored.logicalRect, placement);
    const auto nodes = decoded.Unwrap().acceptedState.layout.nodes.Nodes();
    const auto node = std::ranges::find(nodes, restored.root, &::duct::editor::workspace::Node::id);
    ASSERT_NE(node, nodes.end());
    const auto* group = std::get_if<::duct::editor::workspace::PaneGroup>(&node->content);
    ASSERT_NE(group, nullptr);
    EXPECT_EQ(group->tabs, std::vector{ScenePaneKeys().output});
}

TEST(EditorWorkspaceCodec, RejectsSchemaV4V5AndV6WithoutReinterpretation) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto encoded = ::duct::editor::workspace::Encode({state, {}}, registry);
    ASSERT_TRUE(encoded.IsOk());
    for (const auto unsupportedVersion : {3, 4, 5, 6, 8}) {
        auto unsupported = ReplaceOnce(encoded.Unwrap(), "\"version\": 7",
                                       "\"version\": " + std::to_string(unsupportedVersion));

        const auto decoded = ::duct::editor::workspace::Decode(unsupported, CodecContext(registry));

        ASSERT_TRUE(decoded.IsErr());
        EXPECT_EQ(decoded.GetError().Code(), ErrorCode::SchemaVersionMismatch);
        EXPECT_EQ(decoded.GetError().Message(), "Editor Workspace schema version is unsupported");
    }
}

TEST(EditorWorkspaceCodec, RejectsNonLeftmostToolStationPlacementInSchemaV7) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto encoded = ::duct::editor::workspace::Encode({state, {}}, registry);
    ASSERT_TRUE(encoded.IsOk());
    const auto withPlacement =
        ReplaceOnce(encoded.Unwrap(), "\"toolStation\": {",
                    "\"toolStation\": {\n      \"placement\": {\"kind\": \"docked\", "
                    "\"side\": \"right\"},");

    const auto decoded = ::duct::editor::workspace::Decode(withPlacement, CodecContext(registry));

    ASSERT_TRUE(decoded.IsErr());
    EXPECT_EQ(decoded.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceCodec, BottomStripStateRoundTripsWithoutAContainer) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    ASSERT_TRUE(state.anchors.bottomStrip.root.has_value());
    state.anchors.leftSideRoot = state.anchors.bottomStrip.root;
    state.anchors.bottomStrip.root.reset();
    state.anchors.bottomStrip.coverage = BottomStripCoverage::MainAndRight;
    state.anchors.bottomStrip.collapsed = true;
    state.anchors.bottomStrip.rememberedHeight = 246.0F;

    const auto encoded = ::duct::editor::workspace::Encode({state, {}}, registry);
    ASSERT_TRUE(encoded.IsOk()) << encoded.GetError().Message();
    const auto decoded =
        ::duct::editor::workspace::Decode(encoded.Unwrap(), CodecContext(registry));

    ASSERT_TRUE(decoded.IsOk()) << decoded.GetError().Message();
    const auto& restored = decoded.Unwrap().acceptedState;
    EXPECT_FALSE(restored.anchors.bottomStrip.root.has_value());
    EXPECT_EQ(restored.anchors.bottomStrip.coverage, BottomStripCoverage::MainAndRight);
    EXPECT_TRUE(restored.anchors.bottomStrip.collapsed);
    EXPECT_FLOAT_EQ(restored.anchors.bottomStrip.rememberedHeight, 246.0F);
    EXPECT_TRUE(restored.anchors.leftSideRoot.has_value());
}

TEST(EditorWorkspaceCodec, RejectsAnyNonCurrentSchemaLiteralWithoutReinterpretation) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    auto encoded = ::duct::editor::workspace::Encode({state, {}}, registry);
    ASSERT_TRUE(encoded.IsOk());
    const auto unsupported =
        ReplaceOnce(std::move(encoded).Unwrap(), "\"duct.editor.workspace.layout\"",
                    "\"duct.editor.workspace.other\"");

    const auto decoded = ::duct::editor::workspace::Decode(unsupported, CodecContext(registry));

    ASSERT_TRUE(decoded.IsErr());
    EXPECT_EQ(decoded.GetError().Code(), ErrorCode::SchemaVersionMismatch);
    EXPECT_EQ(decoded.GetError().Message(), "Editor Workspace schema is unsupported");
}

TEST(EditorWorkspaceCodec, RejectsUnknownPaneStableKey) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    auto encoded = ::duct::editor::workspace::Encode({state, {}}, registry);
    ASSERT_TRUE(encoded.IsOk());
    auto unknown = ReplaceOnce(std::move(encoded).Unwrap(), "\"test.scene.hierarchy\"",
                               "\"test.scene.unknown\"");
    unknown = ReplaceOnce(std::move(unknown), "\"test.scene.hierarchy\"", "\"test.scene.unknown\"");

    const auto decoded = ::duct::editor::workspace::Decode(unknown, CodecContext(registry));

    EXPECT_TRUE(decoded.IsErr());
}

TEST(EditorWorkspaceCodec, RejectsSharedTopology) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    auto encoded = ::duct::editor::workspace::Encode({state, {}}, registry);
    ASSERT_TRUE(encoded.IsOk());
    const auto shared = ReplaceOnce(std::move(encoded).Unwrap(), "\"second\": 3", "\"second\": 2");

    const auto decoded = ::duct::editor::workspace::Decode(shared, CodecContext(registry));

    EXPECT_TRUE(decoded.IsErr());
}

TEST(EditorWorkspaceCodec, RejectsCyclicTopology) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    auto encoded = ::duct::editor::workspace::Encode({state, {}}, registry);
    ASSERT_TRUE(encoded.IsOk());
    const auto cyclic = ReplaceOnce(std::move(encoded).Unwrap(), "\"first\": 2", "\"first\": 1");

    const auto decoded = ::duct::editor::workspace::Decode(cyclic, CodecContext(registry));

    EXPECT_TRUE(decoded.IsErr());
}

TEST(EditorWorkspaceCodec, RejectsOrphanTopology) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    auto encoded = ::duct::editor::workspace::Encode({state, {}}, registry);
    ASSERT_TRUE(encoded.IsOk());
    const auto orphaned =
        ReplaceOnce(std::move(encoded).Unwrap(), "\"rightSideRoot\": 1", "\"rightSideRoot\": null");

    const auto decoded = ::duct::editor::workspace::Decode(orphaned, CodecContext(registry));

    EXPECT_TRUE(decoded.IsErr());
}

TEST(EditorWorkspaceCodec, RejectsTruncatedDocument) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto encoded = ::duct::editor::workspace::Encode({state, {}}, registry);
    ASSERT_TRUE(encoded.IsOk());
    const std::string json = encoded.Unwrap();
    const auto truncated = json.substr(0U, json.size() / 2U);

    const auto decoded = ::duct::editor::workspace::Decode(truncated, CodecContext(registry));

    ASSERT_TRUE(decoded.IsErr());
    EXPECT_EQ(decoded.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceCodec, RejectsNodeReferenceOutsideNodeArray) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto encoded = ::duct::editor::workspace::Encode({state, {}}, registry);
    ASSERT_TRUE(encoded.IsOk());
    const auto outOfRange = ReplaceOnce(encoded.Unwrap(), "\"second\": 3", "\"second\": 99");

    const auto decoded = ::duct::editor::workspace::Decode(outOfRange, CodecContext(registry));

    EXPECT_TRUE(decoded.IsErr());
}

TEST(EditorWorkspaceCodec, RejectsUnknownFieldInAnchors) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    auto encoded = ::duct::editor::workspace::Encode({state, {}}, registry);
    ASSERT_TRUE(encoded.IsOk());
    const auto withExtra = ReplaceOnce(std::move(encoded).Unwrap(), "\"anchors\": {",
                                       "\"anchors\": {\n      \"extra\": true,");

    const auto decoded = ::duct::editor::workspace::Decode(withExtra, CodecContext(registry));

    EXPECT_TRUE(decoded.IsErr());
}

TEST(EditorWorkspaceCodec, RejectsWrongScalarFieldType) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto encoded = ::duct::editor::workspace::Encode({state, {}}, registry);
    ASSERT_TRUE(encoded.IsOk());
    const auto wrongType = ReplaceOnce(encoded.Unwrap(), "\"version\": 7", "\"version\": \"7\"");

    const auto decoded = ::duct::editor::workspace::Decode(wrongType, CodecContext(registry));

    ASSERT_TRUE(decoded.IsErr());
    EXPECT_EQ(decoded.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceCodec, RejectsStateThatCannotFitCurrentGeometry) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto encoded = ::duct::editor::workspace::Encode({state, {}}, registry);
    ASSERT_TRUE(encoded.IsOk());

    const auto decoded = ::duct::editor::workspace::Decode(
        encoded.Unwrap(),
        CodecContext(registry, {.x = 0.0F, .y = 0.0F, .width = 800.0F, .height = 300.0F}));

    ASSERT_TRUE(decoded.IsErr());
    EXPECT_EQ(decoded.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceCodec, AtomicSaveAndLoadPreserveCurrentState) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto path =
        std::filesystem::temp_directory_path() / "duct_editor_workspace_current_schema_test.json";
    std::error_code ignored;
    std::filesystem::remove(path, ignored);

    const auto saved = ::duct::editor::workspace::SaveAtomic({state, {}}, path, registry);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    const auto loaded = ::duct::editor::workspace::Load(path, CodecContext(registry));
    std::filesystem::remove(path, ignored);

    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_EQ(loaded.Unwrap().acceptedState.layout.nodes.Nodes().size(),
              state.layout.nodes.Nodes().size());
    EXPECT_FLOAT_EQ(loaded.Unwrap().acceptedState.anchors.rightSideRememberedWidth,
                    state.anchors.rightSideRememberedWidth);
    EXPECT_FLOAT_EQ(loaded.Unwrap().acceptedState.anchors.bottomStrip.rememberedHeight,
                    state.anchors.bottomStrip.rememberedHeight);
}

TEST(EditorWorkspaceCodec, InvalidStateDoesNotOverwriteExistingFile) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    state.anchors.rightSideRoot = state.anchors.mainWorkAreaRoot;
    const auto path =
        std::filesystem::temp_directory_path() / "duct_editor_workspace_rejected_save_test.json";
    const std::string original = "rejected file must remain byte-for-byte intact\n";
    {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(output.good());
        output << original;
        ASSERT_TRUE(output.good());
    }

    const auto saved = ::duct::editor::workspace::SaveAtomic({state, {}}, path, registry);
    std::ifstream input(path, std::ios::binary);
    ASSERT_TRUE(input.good());
    const std::string retained{std::istreambuf_iterator<char>(input),
                               std::istreambuf_iterator<char>()};
    std::error_code ignored;
    std::filesystem::remove(path, ignored);

    EXPECT_TRUE(saved.IsErr());
    EXPECT_EQ(retained, original);
}

} // namespace
