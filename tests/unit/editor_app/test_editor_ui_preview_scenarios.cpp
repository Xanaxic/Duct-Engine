#include "editor-app/app/preview/editor_ui_preview_scenarios.h"

#include "editor-app/app/preview/editor_ui_preview_session.h"

#include <gtest/gtest.h>

namespace {

using namespace duct::editor;

TEST(EditorUiPreviewScenario, ParsesAndNamesEverySupportedScenario) {
    constexpr std::string_view kScenarioIds[]{
        "scene-default",
        "scene-move",
        "scene-rotate",
        "scene-scale",
        "scene-transform",
        "scene-pivot",
        "scene-create",
        "scene-deck-closed",
        "scene-select-options-collapsed",
        "scene-hierarchy-layers",
        "scene-hierarchy-sets",
        "scene-hierarchy-collapsed",
        "scene-hierarchy-visibility-lock",
        "scene-viewport-quad",
        "scene-transport-playing",
        "scene-transport-paused",
        "console-default",
        "output-default",
        "materials-default",
        "materials-preview-paused",
        "animation-default",
        "animation-transport-playing",
        "animation-transport-paused",
        "profiler-default",
        "profiler-capturing",
        "asset-browser-list",
    };

    for (const std::string_view id : kScenarioIds) {
        auto parsed = ParseEditorUiPreviewScenario(id);
        ASSERT_TRUE(parsed.IsOk()) << id << ": " << parsed.GetError().Message();
        EXPECT_EQ(EditorUiPreviewScenarioId(parsed.Unwrap()), id);
    }
    EXPECT_TRUE(ParseEditorUiPreviewScenario("unknown").IsErr());
}

TEST(EditorUiPreviewScenario, InitializesOnlyTheRequestedWorkspacePageFromDefaults) {
    struct Case {
        EditorUiPreviewScenario scenario;
        EditorUiPreviewWorkspacePage page;
        EditorSceneTool selectedTool;
        bool contextDeckOpen;
        bool primarySectionExpanded;
    };
    constexpr Case kCases[]{
        {EditorUiPreviewScenario::SceneDefault, EditorUiPreviewWorkspacePage::Scene,
         EditorSceneTool::Select, true, true},
        {EditorUiPreviewScenario::SceneMove, EditorUiPreviewWorkspacePage::Scene,
         EditorSceneTool::Move, true, true},
        {EditorUiPreviewScenario::SceneRotate, EditorUiPreviewWorkspacePage::Scene,
         EditorSceneTool::Rotate, true, true},
        {EditorUiPreviewScenario::SceneScale, EditorUiPreviewWorkspacePage::Scene,
         EditorSceneTool::Scale, true, true},
        {EditorUiPreviewScenario::SceneTransform, EditorUiPreviewWorkspacePage::Scene,
         EditorSceneTool::Transform, true, true},
        {EditorUiPreviewScenario::ScenePivot, EditorUiPreviewWorkspacePage::Scene,
         EditorSceneTool::Pivot, true, true},
        {EditorUiPreviewScenario::SceneCreate, EditorUiPreviewWorkspacePage::Scene,
         EditorSceneTool::Create, true, true},
        {EditorUiPreviewScenario::SceneDeckClosed, EditorUiPreviewWorkspacePage::Scene,
         EditorSceneTool::Select, false, true},
        {EditorUiPreviewScenario::SceneSelectOptionsCollapsed, EditorUiPreviewWorkspacePage::Scene,
         EditorSceneTool::Select, true, false},
        {EditorUiPreviewScenario::SceneHierarchyLayers, EditorUiPreviewWorkspacePage::Scene,
         EditorSceneTool::Select, true, true},
        {EditorUiPreviewScenario::SceneHierarchySets, EditorUiPreviewWorkspacePage::Scene,
         EditorSceneTool::Select, true, true},
        {EditorUiPreviewScenario::SceneHierarchyCollapsed, EditorUiPreviewWorkspacePage::Scene,
         EditorSceneTool::Select, true, true},
        {EditorUiPreviewScenario::SceneHierarchyVisibilityLock, EditorUiPreviewWorkspacePage::Scene,
         EditorSceneTool::Select, true, true},
        {EditorUiPreviewScenario::SceneViewportQuad, EditorUiPreviewWorkspacePage::Scene,
         EditorSceneTool::Select, true, true},
        {EditorUiPreviewScenario::SceneTransportPlaying, EditorUiPreviewWorkspacePage::Scene,
         EditorSceneTool::Select, true, true},
        {EditorUiPreviewScenario::SceneTransportPaused, EditorUiPreviewWorkspacePage::Scene,
         EditorSceneTool::Select, true, true},
        {EditorUiPreviewScenario::ConsoleDefault, EditorUiPreviewWorkspacePage::Scene,
         EditorSceneTool::Select, true, true},
        {EditorUiPreviewScenario::OutputDefault, EditorUiPreviewWorkspacePage::Scene,
         EditorSceneTool::Select, true, true},
        {EditorUiPreviewScenario::MaterialsDefault, EditorUiPreviewWorkspacePage::Materials,
         EditorSceneTool::Select, true, true},
        {EditorUiPreviewScenario::MaterialsPreviewPaused, EditorUiPreviewWorkspacePage::Materials,
         EditorSceneTool::Select, true, true},
        {EditorUiPreviewScenario::AnimationDefault, EditorUiPreviewWorkspacePage::Animation,
         EditorSceneTool::Select, true, true},
        {EditorUiPreviewScenario::AnimationTransportPlaying,
         EditorUiPreviewWorkspacePage::Animation, EditorSceneTool::Select, true, true},
        {EditorUiPreviewScenario::AnimationTransportPaused, EditorUiPreviewWorkspacePage::Animation,
         EditorSceneTool::Select, true, true},
        {EditorUiPreviewScenario::ProfilerDefault, EditorUiPreviewWorkspacePage::Profiler,
         EditorSceneTool::Select, true, true},
        {EditorUiPreviewScenario::ProfilerCapturing, EditorUiPreviewWorkspacePage::Profiler,
         EditorSceneTool::Select, true, true},
        {EditorUiPreviewScenario::AssetBrowserList, EditorUiPreviewWorkspacePage::Scene,
         EditorSceneTool::Select, true, true},
    };

    for (const Case& testCase : kCases) {
        EditorUiPreviewSession session;
        session.surface.activeWorkspacePage = EditorUiPreviewWorkspacePage::Profiler;
        session.workspace.selectedTool = EditorSceneTool::Pivot;
        session.workspace.contextDeckOpen = false;
        session.workspace.toolSections[0][0] = false;

        auto initialized = InitializeEditorUiPreviewScenario(testCase.scenario, session);

        ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
        EXPECT_EQ(session.surface.activeWorkspacePage, testCase.page);
        EXPECT_EQ(session.workspace.selectedTool, testCase.selectedTool);
        EXPECT_EQ(session.workspace.contextDeckOpen, testCase.contextDeckOpen);
        EXPECT_EQ(session.workspace.toolSections[EditorSceneToolIndex(testCase.selectedTool)][0],
                  testCase.primarySectionExpanded);
    }
}

TEST(EditorUiPreviewScenario, InitializesViewportStatesFromCleanDefaults) {
    struct Case {
        EditorUiPreviewScenario scenario;
        bool viewportQuad;
        EditorUiPreviewTransportState transport;
    };
    constexpr Case kCases[]{
        {EditorUiPreviewScenario::SceneViewportQuad, true, EditorUiPreviewTransportState::Stopped},
        {EditorUiPreviewScenario::SceneTransportPlaying, false,
         EditorUiPreviewTransportState::Playing},
        {EditorUiPreviewScenario::SceneTransportPaused, false,
         EditorUiPreviewTransportState::Paused},
    };

    for (const Case& testCase : kCases) {
        EditorUiPreviewSession session;
        session.workspace.viewportQuad = !testCase.viewportQuad;
        session.workspace.transport = EditorUiPreviewTransportState::Playing;

        auto initialized = InitializeEditorUiPreviewScenario(testCase.scenario, session);

        ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
        EXPECT_EQ(session.workspace.viewportQuad, testCase.viewportQuad);
        EXPECT_EQ(session.workspace.transport, testCase.transport);
    }
}

TEST(EditorUiPreviewScenario, InitializesRequestedWorkTrayTabFromCleanDefaults) {
    struct Case {
        EditorUiPreviewScenario scenario;
        std::size_t trayTab;
    };
    constexpr Case kCases[]{
        {EditorUiPreviewScenario::SceneDefault, 0},
        {EditorUiPreviewScenario::ConsoleDefault, 1},
        {EditorUiPreviewScenario::OutputDefault, 2},
        {EditorUiPreviewScenario::AssetBrowserList, 0},
    };

    for (const Case& testCase : kCases) {
        EditorUiPreviewSession session;
        session.workspace.trayTab = 2;

        auto initialized = InitializeEditorUiPreviewScenario(testCase.scenario, session);

        ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
        EXPECT_EQ(session.workspace.trayTab, testCase.trayTab);
    }
}

TEST(EditorUiPreviewScenario, InitializesAssetBrowserViewFromCleanDefaults) {
    EditorUiPreviewSession session;
    session.workspace.assetBrowser.viewMode = EditorUiPreviewAssetViewMode::Grid;

    auto initialized =
        InitializeEditorUiPreviewScenario(EditorUiPreviewScenario::AssetBrowserList, session);

    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    EXPECT_EQ(session.workspace.assetBrowser.viewMode, EditorUiPreviewAssetViewMode::List);
}

TEST(EditorUiPreviewScenario, InitializesStatusSpecificStatesFromCleanDefaults) {
    struct Case {
        EditorUiPreviewScenario scenario;
        bool materialLivePreview;
        bool profilerCapturing;
        EditorUiPreviewTransportState transport;
    };
    constexpr Case kCases[]{
        {EditorUiPreviewScenario::MaterialsPreviewPaused, false, false,
         EditorUiPreviewTransportState::Stopped},
        {EditorUiPreviewScenario::AnimationTransportPlaying, true, false,
         EditorUiPreviewTransportState::Playing},
        {EditorUiPreviewScenario::AnimationTransportPaused, true, false,
         EditorUiPreviewTransportState::Paused},
        {EditorUiPreviewScenario::ProfilerCapturing, true, true,
         EditorUiPreviewTransportState::Stopped},
    };

    for (const Case& testCase : kCases) {
        EditorUiPreviewSession session;
        session.workspace.materialLivePreview = !testCase.materialLivePreview;
        session.workspace.profilerCapturing = !testCase.profilerCapturing;
        session.workspace.transport = EditorUiPreviewTransportState::Playing;

        auto initialized = InitializeEditorUiPreviewScenario(testCase.scenario, session);

        ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
        EXPECT_EQ(session.workspace.materialLivePreview, testCase.materialLivePreview);
        EXPECT_EQ(session.workspace.profilerCapturing, testCase.profilerCapturing);
        EXPECT_EQ(session.workspace.transport, testCase.transport);
    }
}

TEST(EditorUiPreviewScenario, InitializesHierarchyProtectionStatesFromCleanDefaults) {
    struct Case {
        EditorUiPreviewScenario scenario;
        std::size_t tab;
        bool architectureExpanded;
        bool selectedVisible;
        bool selectedLocked;
    };
    constexpr Case kCases[]{
        {EditorUiPreviewScenario::SceneHierarchyLayers, 1, true, true, false},
        {EditorUiPreviewScenario::SceneHierarchySets, 2, true, true, false},
        {EditorUiPreviewScenario::SceneHierarchyCollapsed, 0, false, true, false},
        {EditorUiPreviewScenario::SceneHierarchyVisibilityLock, 0, true, false, true},
    };

    for (const Case& testCase : kCases) {
        EditorUiPreviewSession session;
        session.workspace.sceneTab = 2;
        session.workspace.sceneTreeExpanded[1] = false;
        session.workspace.sceneTreeVisible[0][6] = false;
        session.workspace.sceneTreeLocked[0][6] = true;

        auto initialized = InitializeEditorUiPreviewScenario(testCase.scenario, session);

        ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
        EXPECT_EQ(session.workspace.sceneTab, testCase.tab);
        EXPECT_EQ(session.workspace.sceneTreeExpanded[1], testCase.architectureExpanded);
        EXPECT_EQ(session.workspace.sceneTreeVisible[0][6], testCase.selectedVisible);
        EXPECT_EQ(session.workspace.sceneTreeLocked[0][6], testCase.selectedLocked);
    }
}

TEST(EditorUiPreviewScenario, RejectsValuesOutsideTheSupportedDomain) {
    constexpr auto invalid = static_cast<EditorUiPreviewScenario>(255);
    EditorUiPreviewSession session;

    EXPECT_TRUE(EditorUiPreviewScenarioId(invalid).empty());
    EXPECT_TRUE(InitializeEditorUiPreviewScenario(invalid, session).IsErr());
}

} // namespace
