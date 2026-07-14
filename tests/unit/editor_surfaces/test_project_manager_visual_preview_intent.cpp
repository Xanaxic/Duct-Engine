#include "engine/ui/editor_surfaces/project_manager_visual_preview_intent.h"

#include <gtest/gtest.h>

#include <string>
#include <variant>

namespace {

using namespace duct::editor;

TEST(ProjectManagerVisualExternalIntent, StoresEveryNonModalIntentAlternative) {
    ProjectManagerVisualSurfaceResult result{};
    result.intents.emplace_back(ProjectManagerVisualRequestImportProject{});
    result.intents.emplace_back(ProjectManagerVisualRequestScanFolder{});
    result.intents.emplace_back(ProjectManagerVisualOpenProject{.projectId = "project.alpha"});
    result.intents.emplace_back(
        ProjectManagerVisualOpenProjectFolder{.projectId = "project.alpha"});
    result.intents.emplace_back(
        ProjectManagerVisualRequestDuplicateProject{.projectId = "project.alpha"});
    result.intents.emplace_back(
        ProjectManagerVisualRequestRenameProject{.projectId = "project.alpha"});
    result.intents.emplace_back(
        ProjectManagerVisualOpenTemplateFolder{.templateId = "template.empty-3d"});
    result.intents.emplace_back(ProjectManagerVisualCheckForUpdates{});
    result.intents.emplace_back(ProjectManagerVisualBrowseProjectLocation{
        .target = ProjectManagerVisualBrowseTarget::DefaultLocation,
    });
    result.intents.emplace_back(ProjectManagerVisualBrowseProjectLocation{
        .target = ProjectManagerVisualBrowseTarget::NewProjectLocation,
    });

    ASSERT_EQ(result.intents.size(), 10U);
    EXPECT_TRUE(
        std::holds_alternative<ProjectManagerVisualRequestImportProject>(result.intents[0]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerVisualRequestScanFolder>(result.intents[1]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerVisualOpenProject>(result.intents[2]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerVisualOpenProjectFolder>(result.intents[3]));
    EXPECT_TRUE(
        std::holds_alternative<ProjectManagerVisualRequestDuplicateProject>(result.intents[4]));
    EXPECT_TRUE(
        std::holds_alternative<ProjectManagerVisualRequestRenameProject>(result.intents[5]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerVisualOpenTemplateFolder>(result.intents[6]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerVisualCheckForUpdates>(result.intents[7]));
    EXPECT_EQ(std::get<ProjectManagerVisualBrowseProjectLocation>(result.intents[8]).target,
              ProjectManagerVisualBrowseTarget::DefaultLocation);
    EXPECT_EQ(std::get<ProjectManagerVisualBrowseProjectLocation>(result.intents[9]).target,
              ProjectManagerVisualBrowseTarget::NewProjectLocation);
}

TEST(ProjectManagerVisualExternalIntent, OwnsStableIdsAfterSourceStorageChanges) {
    std::string projectId = "project.alpha";
    std::string templateId = "template.empty-3d";
    ProjectManagerVisualExternalIntent projectIntent =
        ProjectManagerVisualOpenProject{.projectId = projectId};
    ProjectManagerVisualExternalIntent templateIntent =
        ProjectManagerVisualOpenTemplateFolder{.templateId = templateId};

    projectId.assign("changed");
    templateId.assign("changed");

    EXPECT_EQ(std::get<ProjectManagerVisualOpenProject>(projectIntent).projectId, "project.alpha");
    EXPECT_EQ(std::get<ProjectManagerVisualOpenTemplateFolder>(templateIntent).templateId,
              "template.empty-3d");
}

} // namespace
