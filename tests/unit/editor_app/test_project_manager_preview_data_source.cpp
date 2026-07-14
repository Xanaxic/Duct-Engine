#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"

#include <gtest/gtest.h>

namespace {

using namespace duct::editor;

TEST(ProjectManagerVisualPreviewScenario, ParsesEverySupportedScenario) {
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
    };

    for (const char* id : kScenarioIds) {
        auto parsed = ParseProjectManagerVisualPreviewScenario(id);
        EXPECT_TRUE(parsed.IsOk()) << id << ": " << parsed.GetError().Message();
    }
    EXPECT_TRUE(ParseProjectManagerVisualPreviewScenario("unknown").IsErr());
}

TEST(ProjectManagerVisualPreviewScenario, InitializesDeterministicVisualStateOnly) {
    ProjectManagerVisualPreviewState state;
    auto initialized = InitializeProjectManagerVisualPreviewScenario(
        ProjectManagerVisualPreviewScenario::DeleteTemplateConfirmation, state);

    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    EXPECT_EQ(state.activeTab, 1);
    EXPECT_EQ(state.templateFilter, 2);
    EXPECT_TRUE(state.confirmationOpen);
    EXPECT_EQ(state.pendingConfirmation, ProjectManagerVisualConfirmation::DeleteCustomTemplate);
}

TEST(ProjectManagerVisualPreviewScenario, ProjectsPreservesApprovedDefaultState) {
    ProjectManagerVisualPreviewState state;
    state.activeTab = 1;
    state.settingsOpen = true;
    state.startupErrorOpen = true;

    auto initialized = InitializeProjectManagerVisualPreviewScenario(
        ProjectManagerVisualPreviewScenario::Projects, state);

    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    EXPECT_EQ(state.activeTab, 0);
    EXPECT_FALSE(state.settingsOpen);
    EXPECT_FALSE(state.startupErrorOpen);
    EXPECT_FALSE(state.confirmationOpen);
    EXPECT_EQ(state.selectedIndex, 0);
}

} // namespace
