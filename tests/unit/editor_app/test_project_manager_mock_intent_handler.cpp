#include "editor-app/app/manager/project_manager/mock/project_manager_mock_intent_handler.h"

#include <gtest/gtest.h>

#include <variant>

namespace {

using namespace duct::editor;

TEST(ProjectManagerMockIntentHandler, RecordsExactIntentAsUnavailable) {
    ProjectManagerMockIntentHandler handler;

    const auto status =
        handler.Handle(ProjectManagerOpenProject{.projectId = "preview.project.fft_ocean"});

    EXPECT_EQ(status, ProjectManagerMockIntentStatus::Unavailable);
    ASSERT_TRUE(handler.LastOutcome().has_value());
    EXPECT_EQ(handler.LastOutcome()->status, ProjectManagerMockIntentStatus::Unavailable);
    ASSERT_TRUE(
        std::holds_alternative<ProjectManagerOpenProject>(handler.LastOutcome()->intent));
    EXPECT_EQ(std::get<ProjectManagerOpenProject>(handler.LastOutcome()->intent).projectId,
              "preview.project.fft_ocean");
}

TEST(ProjectManagerMockIntentHandler, ReplacesThePreviousOutcomeDeterministically) {
    ProjectManagerMockIntentHandler handler;
    static_cast<void>(handler.Handle(ProjectManagerRequestImportProject{}));

    const auto status = handler.Handle(ProjectManagerBrowseProjectLocation{
        .target = ProjectManagerBrowseTarget::NewProjectLocation,
    });

    EXPECT_EQ(status, ProjectManagerMockIntentStatus::Unavailable);
    ASSERT_TRUE(handler.LastOutcome().has_value());
    ASSERT_TRUE(std::holds_alternative<ProjectManagerBrowseProjectLocation>(
        handler.LastOutcome()->intent));
    EXPECT_EQ(
        std::get<ProjectManagerBrowseProjectLocation>(handler.LastOutcome()->intent).target,
        ProjectManagerBrowseTarget::NewProjectLocation);
}

TEST(ProjectManagerMockIntentHandler, RecordsModalCommitAsUnavailable) {
    ProjectManagerMockIntentHandler handler;

    const auto status = handler.Handle(ProjectManagerDeleteTemplate{
        .templateId = "preview.template.custom",
    });

    EXPECT_EQ(status, ProjectManagerMockIntentStatus::Unavailable);
    ASSERT_TRUE(handler.LastOutcome().has_value());
    EXPECT_EQ(handler.LastOutcome()->status, ProjectManagerMockIntentStatus::Unavailable);
    ASSERT_TRUE(
        std::holds_alternative<ProjectManagerDeleteTemplate>(handler.LastOutcome()->intent));
    EXPECT_EQ(
        std::get<ProjectManagerDeleteTemplate>(handler.LastOutcome()->intent).templateId,
        "preview.template.custom");
}

} // namespace
