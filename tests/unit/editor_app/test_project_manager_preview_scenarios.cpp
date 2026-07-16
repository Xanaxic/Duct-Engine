#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"

#include <gtest/gtest.h>

namespace {

using namespace duct::editor;

TEST(ProjectManagerPreviewScenario, ParsesEverySupportedScenario) {
    constexpr const char* kScenarioIds[] = {
        "projects",
        "templates-all",
        "templates-built-in",
        "templates-custom",
        "settings",
        "new-project",
        "save-template",
        "remove-project-confirmation",
        "delete-template-confirmation",
        "projects-empty",
        "recent-index-error",
    };

    for (const char* id : kScenarioIds) {
        auto parsed = ParseProjectManagerPreviewScenario(id);
        EXPECT_TRUE(parsed.IsOk()) << id << ": " << parsed.GetError().Message();
    }
    EXPECT_TRUE(ParseProjectManagerPreviewScenario("unknown").IsErr());
}

TEST(ProjectManagerVisualTarget, ParsesEverySupportedTarget) {
    constexpr const char* kTargetIds[] = {
        "chrome.minimize",   "chrome.maximize",          "chrome.close",
        "settings.language", "projects.scrollbar.thumb",
    };

    for (const char* id : kTargetIds) {
        auto parsed = ParseProjectManagerVisualTarget(id);
        ASSERT_TRUE(parsed.IsOk()) << id << ": " << parsed.GetError().Message();
        EXPECT_EQ(ProjectManagerVisualTargetId(parsed.Unwrap()), id);
    }
    EXPECT_TRUE(ParseProjectManagerVisualTarget("unknown").IsErr());
}

TEST(ProjectManagerPreviewScenario, RecentIndexErrorOpensOperationFeedback) {
    ProjectManagerSurfaceState state;

    auto initialized = InitializeProjectManagerPreviewScenario(
        ProjectManagerPreviewScenario::RecentIndexError, state);

    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    EXPECT_TRUE(state.operationFeedbackOpen);
    EXPECT_FALSE(state.startupErrorOpen);
}

TEST(ProjectManagerPreviewScenario, InitializesDeterministicSurfaceStateOnly) {
    ProjectManagerSurfaceState state;
    auto initialized = InitializeProjectManagerPreviewScenario(
        ProjectManagerPreviewScenario::DeleteTemplateConfirmation, state);

    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    EXPECT_EQ(state.activeTab, 1);
    EXPECT_EQ(state.templateFilter, 2);
    EXPECT_TRUE(state.confirmationOpen);
    EXPECT_EQ(state.pendingConfirmation, ProjectManagerConfirmation::DeleteCustomTemplate);
}

TEST(ProjectManagerPreviewScenario, ProjectsPreservesApprovedDefaultState) {
    ProjectManagerSurfaceState state;
    state.activeTab = 1;
    state.settingsOpen = true;
    state.startupErrorOpen = true;

    auto initialized =
        InitializeProjectManagerPreviewScenario(ProjectManagerPreviewScenario::Projects, state);

    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    EXPECT_EQ(state.activeTab, 0);
    EXPECT_FALSE(state.settingsOpen);
    EXPECT_FALSE(state.startupErrorOpen);
    EXPECT_FALSE(state.confirmationOpen);
    EXPECT_EQ(state.selectedIndex, 0);
}

} // namespace
