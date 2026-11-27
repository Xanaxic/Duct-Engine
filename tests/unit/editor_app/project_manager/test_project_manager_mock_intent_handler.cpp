#include "editor-app/app/manager/project_manager/mock/project_manager_mock_intent_handler.h"

#include <gtest/gtest.h>

#include <variant>

namespace {

using namespace duct::editor;

TEST(ProjectManagerMockIntentHandler, RecordsExactIntentAsUnavailable) {
    project_manager::MockIntentHandler handler;

    const auto status =
        handler.Handle(project_manager::OpenProject{.projectId = "preview.project.fft_ocean"});

    EXPECT_EQ(status, project_manager::MockIntentStatus::Unavailable);
    ASSERT_TRUE(handler.LastOutcome().has_value());
    EXPECT_EQ(handler.LastOutcome()->status, project_manager::MockIntentStatus::Unavailable);
    ASSERT_TRUE(
        std::holds_alternative<project_manager::OpenProject>(handler.LastOutcome()->intent));
    EXPECT_EQ(std::get<project_manager::OpenProject>(handler.LastOutcome()->intent).projectId,
              "preview.project.fft_ocean");
}

TEST(ProjectManagerMockIntentHandler, ReplacesThePreviousOutcomeDeterministically) {
    project_manager::MockIntentHandler handler;
    static_cast<void>(handler.Handle(project_manager::RequestImportProject{}));

    const auto status = handler.Handle(project_manager::BrowseProjectLocation{
        .target = project_manager::BrowseTarget::NewProjectLocation,
    });

    EXPECT_EQ(status, project_manager::MockIntentStatus::Unavailable);
    ASSERT_TRUE(handler.LastOutcome().has_value());
    ASSERT_TRUE(std::holds_alternative<project_manager::BrowseProjectLocation>(
        handler.LastOutcome()->intent));
    EXPECT_EQ(
        std::get<project_manager::BrowseProjectLocation>(handler.LastOutcome()->intent).target,
        project_manager::BrowseTarget::NewProjectLocation);
}

TEST(ProjectManagerMockIntentHandler, RecordsModalCommitAsUnavailable) {
    project_manager::MockIntentHandler handler;

    const auto status = handler.Handle(project_manager::DeleteTemplate{
        .templateId = "preview.template.custom",
    });

    EXPECT_EQ(status, project_manager::MockIntentStatus::Unavailable);
    ASSERT_TRUE(handler.LastOutcome().has_value());
    EXPECT_EQ(handler.LastOutcome()->status, project_manager::MockIntentStatus::Unavailable);
    ASSERT_TRUE(
        std::holds_alternative<project_manager::DeleteTemplate>(handler.LastOutcome()->intent));
    EXPECT_EQ(std::get<project_manager::DeleteTemplate>(handler.LastOutcome()->intent).templateId,
              "preview.template.custom");
}

} // namespace
