#include "editor-app/app/manager/project_manager/mock/project_manager_visual_mock_intent_handler.h"

#include <gtest/gtest.h>

#include <variant>

namespace {

using namespace duct::editor;

TEST(ProjectManagerVisualMockIntentHandler, RecordsExactIntentAsUnavailable) {
    ProjectManagerVisualMockIntentHandler handler;

    const auto status =
        handler.Handle(ProjectManagerVisualOpenProject{.projectId = "preview.project.fft_ocean"});

    EXPECT_EQ(status, ProjectManagerVisualMockIntentStatus::Unavailable);
    ASSERT_TRUE(handler.LastOutcome().has_value());
    EXPECT_EQ(handler.LastOutcome()->status, ProjectManagerVisualMockIntentStatus::Unavailable);
    ASSERT_TRUE(
        std::holds_alternative<ProjectManagerVisualOpenProject>(handler.LastOutcome()->intent));
    EXPECT_EQ(std::get<ProjectManagerVisualOpenProject>(handler.LastOutcome()->intent).projectId,
              "preview.project.fft_ocean");
}

TEST(ProjectManagerVisualMockIntentHandler, ReplacesThePreviousOutcomeDeterministically) {
    ProjectManagerVisualMockIntentHandler handler;
    static_cast<void>(handler.Handle(ProjectManagerVisualRequestImportProject{}));

    const auto status = handler.Handle(ProjectManagerVisualBrowseProjectLocation{
        .target = ProjectManagerVisualBrowseTarget::NewProjectLocation,
    });

    EXPECT_EQ(status, ProjectManagerVisualMockIntentStatus::Unavailable);
    ASSERT_TRUE(handler.LastOutcome().has_value());
    ASSERT_TRUE(std::holds_alternative<ProjectManagerVisualBrowseProjectLocation>(
        handler.LastOutcome()->intent));
    EXPECT_EQ(
        std::get<ProjectManagerVisualBrowseProjectLocation>(handler.LastOutcome()->intent).target,
        ProjectManagerVisualBrowseTarget::NewProjectLocation);
}

TEST(ProjectManagerVisualMockIntentHandler, RecordsModalCommitAsUnavailable) {
    ProjectManagerVisualMockIntentHandler handler;

    const auto status = handler.Handle(ProjectManagerVisualDeleteTemplate{
        .templateId = "preview.template.custom",
    });

    EXPECT_EQ(status, ProjectManagerVisualMockIntentStatus::Unavailable);
    ASSERT_TRUE(handler.LastOutcome().has_value());
    EXPECT_EQ(handler.LastOutcome()->status, ProjectManagerVisualMockIntentStatus::Unavailable);
    ASSERT_TRUE(
        std::holds_alternative<ProjectManagerVisualDeleteTemplate>(handler.LastOutcome()->intent));
    EXPECT_EQ(
        std::get<ProjectManagerVisualDeleteTemplate>(handler.LastOutcome()->intent).templateId,
        "preview.template.custom");
}

} // namespace
