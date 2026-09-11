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
        auto parsed = project_manager::ParsePreviewScenario(id);
        EXPECT_TRUE(parsed.IsOk()) << id << ": " << parsed.GetError().Message();
    }
    EXPECT_TRUE(project_manager::ParsePreviewScenario("unknown").IsErr());
}

TEST(ProjectManagerVisualTarget, ParsesEverySupportedTarget) {
    constexpr const char* kTargetIds[] = {
        "chrome.minimize",   "chrome.maximize",          "chrome.close",
        "settings.language", "projects.scrollbar.thumb",
    };

    for (const char* id : kTargetIds) {
        auto parsed = project_manager::ParseVisualTarget(id);
        ASSERT_TRUE(parsed.IsOk()) << id << ": " << parsed.GetError().Message();
        EXPECT_EQ(project_manager::VisualTargetId(parsed.Unwrap()), id);
    }
    EXPECT_TRUE(project_manager::ParseVisualTarget("unknown").IsErr());
}

TEST(ProjectManagerPreviewScenario, RecentIndexErrorOpensOperationFeedback) {
    project_manager::SurfaceState state;

    auto initialized = project_manager::InitializePreviewScenario(
        project_manager::PreviewScenario::RecentIndexError, state);

    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    EXPECT_TRUE(state.operationFeedbackOpen);
    EXPECT_FALSE(state.startupErrorOpen);
}

TEST(ProjectManagerPreviewScenario, InitializesDeterministicSurfaceStateOnly) {
    project_manager::SurfaceState state;
    auto initialized = project_manager::InitializePreviewScenario(
        project_manager::PreviewScenario::DeleteTemplateConfirmation, state);

    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    EXPECT_EQ(state.activeTab, 1);
    EXPECT_EQ(state.templateFilter, 2);
    EXPECT_TRUE(state.confirmationOpen);
    EXPECT_EQ(state.pendingConfirmation, project_manager::Confirmation::DeleteCustomTemplate);
}

TEST(ProjectManagerPreviewScenario, ProjectsPreservesApprovedDefaultState) {
    project_manager::SurfaceState state;
    state.activeTab = 1;
    state.settingsOpen = true;
    state.startupErrorOpen = true;

    auto initialized = project_manager::InitializePreviewScenario(
        project_manager::PreviewScenario::Projects, state);

    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    EXPECT_EQ(state.activeTab, 0);
    EXPECT_FALSE(state.settingsOpen);
    EXPECT_FALSE(state.startupErrorOpen);
    EXPECT_FALSE(state.confirmationOpen);
    EXPECT_EQ(state.selectedIndex, 0);
}

} // namespace
