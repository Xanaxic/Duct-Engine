#include "editor-app/app/preview/editor_ui_preview_scenarios.h"

#include "editor-app/app/preview/editor_ui_preview_session.h"

#include <gtest/gtest.h>

namespace {

using namespace duct::editor;

TEST(EditorUiPreviewScenario, ParsesAndNamesEverySupportedScenario) {
    constexpr std::string_view kScenarioIds[]{
        "scene-default",
        "materials-default",
        "animation-default",
        "profiler-default",
    };

    for (const std::string_view id : kScenarioIds) {
        auto parsed = ParseEditorUiPreviewScenario(id);
        ASSERT_TRUE(parsed.IsOk()) << id << ": " << parsed.GetError().Message();
        EXPECT_EQ(EditorUiPreviewScenarioId(parsed.Unwrap()), id);
    }
    EXPECT_TRUE(ParseEditorUiPreviewScenario("unknown").IsErr());
}

TEST(EditorUiPreviewScenario, InitializesOnlyTheRequestedWorkspacePageFromDefaults) {
    constexpr std::pair<EditorUiPreviewScenario, EditorUiPreviewWorkspacePage> kCases[]{
        {EditorUiPreviewScenario::SceneDefault, EditorUiPreviewWorkspacePage::Scene},
        {EditorUiPreviewScenario::MaterialsDefault, EditorUiPreviewWorkspacePage::Materials},
        {EditorUiPreviewScenario::AnimationDefault, EditorUiPreviewWorkspacePage::Animation},
        {EditorUiPreviewScenario::ProfilerDefault, EditorUiPreviewWorkspacePage::Profiler},
    };

    for (const auto& [scenario, expectedPage] : kCases) {
        EditorUiPreviewSession session;
        session.surface.activeWorkspacePage = EditorUiPreviewWorkspacePage::Profiler;
        session.workspace.selectedTool = 5;
        session.workspace.contextDeckOpen = false;

        auto initialized = InitializeEditorUiPreviewScenario(scenario, session);

        ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
        EXPECT_EQ(session.surface.activeWorkspacePage, expectedPage);
        EXPECT_EQ(session.workspace.selectedTool, 0U);
        EXPECT_TRUE(session.workspace.contextDeckOpen);
    }
}

TEST(EditorUiPreviewScenario, RejectsValuesOutsideTheSupportedDomain) {
    constexpr auto invalid = static_cast<EditorUiPreviewScenario>(255);
    EditorUiPreviewSession session;

    EXPECT_TRUE(EditorUiPreviewScenarioId(invalid).empty());
    EXPECT_TRUE(InitializeEditorUiPreviewScenario(invalid, session).IsErr());
}

} // namespace
