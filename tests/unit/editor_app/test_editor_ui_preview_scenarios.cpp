#include "editor-app/app/preview/editor_ui_preview_scenarios.h"

#include "editor-app/app/preview/editor_ui_preview_session.h"

#include <gtest/gtest.h>

namespace {

using namespace duct::editor;

TEST(EditorUiPreviewScenario, ParsesAndNamesEverySupportedScenario) {
    constexpr std::string_view kScenarioIds[]{
        "scene-default",     "scene-move",        "scene-rotate",
        "scene-scale",       "scene-transform",   "scene-pivot",
        "scene-create",      "scene-deck-closed", "scene-select-options-collapsed",
        "materials-default", "animation-default", "profiler-default",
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
        std::size_t selectedTool;
        bool contextDeckOpen;
        bool primarySectionExpanded;
    };
    constexpr Case kCases[]{
        {EditorUiPreviewScenario::SceneDefault, EditorUiPreviewWorkspacePage::Scene, 0, true, true},
        {EditorUiPreviewScenario::SceneMove, EditorUiPreviewWorkspacePage::Scene, 1, true, true},
        {EditorUiPreviewScenario::SceneRotate, EditorUiPreviewWorkspacePage::Scene, 2, true, true},
        {EditorUiPreviewScenario::SceneScale, EditorUiPreviewWorkspacePage::Scene, 3, true, true},
        {EditorUiPreviewScenario::SceneTransform, EditorUiPreviewWorkspacePage::Scene, 4, true,
         true},
        {EditorUiPreviewScenario::ScenePivot, EditorUiPreviewWorkspacePage::Scene, 5, true, true},
        {EditorUiPreviewScenario::SceneCreate, EditorUiPreviewWorkspacePage::Scene, 6, true, true},
        {EditorUiPreviewScenario::SceneDeckClosed, EditorUiPreviewWorkspacePage::Scene, 0, false,
         true},
        {EditorUiPreviewScenario::SceneSelectOptionsCollapsed, EditorUiPreviewWorkspacePage::Scene,
         0, true, false},
        {EditorUiPreviewScenario::MaterialsDefault, EditorUiPreviewWorkspacePage::Materials, 0,
         true, true},
        {EditorUiPreviewScenario::AnimationDefault, EditorUiPreviewWorkspacePage::Animation, 0,
         true, true},
        {EditorUiPreviewScenario::ProfilerDefault, EditorUiPreviewWorkspacePage::Profiler, 0, true,
         true},
    };

    for (const Case& testCase : kCases) {
        EditorUiPreviewSession session;
        session.surface.activeWorkspacePage = EditorUiPreviewWorkspacePage::Profiler;
        session.workspace.selectedTool = 5;
        session.workspace.contextDeckOpen = false;
        session.workspace.toolSections[0][0] = false;

        auto initialized = InitializeEditorUiPreviewScenario(testCase.scenario, session);

        ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
        EXPECT_EQ(session.surface.activeWorkspacePage, testCase.page);
        EXPECT_EQ(session.workspace.selectedTool, testCase.selectedTool);
        EXPECT_EQ(session.workspace.contextDeckOpen, testCase.contextDeckOpen);
        EXPECT_EQ(session.workspace.toolSections[testCase.selectedTool][0],
                  testCase.primarySectionExpanded);
    }
}

TEST(EditorUiPreviewScenario, RejectsValuesOutsideTheSupportedDomain) {
    constexpr auto invalid = static_cast<EditorUiPreviewScenario>(255);
    EditorUiPreviewSession session;

    EXPECT_TRUE(EditorUiPreviewScenarioId(invalid).empty());
    EXPECT_TRUE(InitializeEditorUiPreviewScenario(invalid, session).IsErr());
}

} // namespace
