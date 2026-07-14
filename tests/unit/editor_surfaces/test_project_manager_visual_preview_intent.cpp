#include "engine/ui/editor_surfaces/project_manager_visual_preview_actions_internal.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_intent.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_surface.h"

#include <gtest/gtest.h>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace {

using namespace duct::editor;

using ProjectManagerVisualDrawResult = decltype(DrawProjectManagerVisualPreview(
    std::declval<duct::dgui::DguiFrame&>(), std::declval<const ProjectManagerVisualPreviewFonts&>(),
    std::declval<const ProjectManagerVisualContentView&>(),
    std::declval<ProjectManagerVisualPreviewState&>(),
    std::declval<std::optional<ProjectManagerVisualStartupErrorView>>(), 0.0F));

static_assert(std::is_same_v<ProjectManagerVisualDrawResult,
                             duct::Result<ProjectManagerVisualSurfaceResult>>);

TEST(ProjectManagerVisualStartupError, IsClosedByDefault) {
    ProjectManagerVisualPreviewState state{};

    EXPECT_FALSE(state.startupErrorOpen);
}

constexpr std::array<ProjectManagerVisualProjectView, 2> kModalProjects{{
    ProjectManagerVisualProjectView{.stableId = "preview.project.alpha"},
    ProjectManagerVisualProjectView{.stableId = "preview.project.beta"},
}};

constexpr std::array<ProjectManagerVisualTemplateView, 2> kModalTemplates{{
    ProjectManagerVisualTemplateView{.stableId = "preview.template.empty-3d"},
    ProjectManagerVisualTemplateView{.stableId = "preview.template.custom"},
}};

[[nodiscard]] constexpr auto ModalContent() -> ProjectManagerVisualContentView {
    return ProjectManagerVisualContentView{
        .projects = kModalProjects,
        .templates = kModalTemplates,
    };
}

template <std::size_t Capacity>
void CopyStateText(char (&destination)[Capacity], std::string_view source) {
    const std::size_t count = source.copy(destination, Capacity - 1);
    destination[count] = '\0';
}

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

TEST(ProjectManagerVisualExternalIntent, ConvertsOnlyNonModalControlResultsInDrawOrder) {
    ProjectManagerVisualSurfaceResult result{};
    detail::AppendProjectManagerVisualToolbarIntents(
        ProjectManagerVisualProjectToolbarResult{
            .importProjectClicked = true,
            .scanFolderClicked = true,
        },
        result);
    detail::AppendProjectManagerVisualProjectDetailIntents(
        ProjectManagerVisualProjectDetailResult{
            .openProjectClicked = true,
            .openProjectFolderClicked = true,
            .duplicateProjectClicked = true,
            .renameProjectClicked = true,
        },
        "project.alpha", result);
    detail::AppendProjectManagerVisualTemplateDetailIntents(
        ProjectManagerVisualTemplateDetailResult{.openTemplateFolderClicked = true},
        "template.empty-3d", result);
    detail::AppendProjectManagerVisualStatusBarIntents(
        ProjectManagerVisualStatusBarResult{.updateClicked = true}, result);
    detail::AppendProjectManagerVisualBrowseIntent(
        ProjectManagerVisualPathFieldResult{.browseClicked = true},
        ProjectManagerVisualBrowseTarget::DefaultLocation, result);
    detail::AppendProjectManagerVisualBrowseIntent(
        ProjectManagerVisualPathFieldResult{.browseClicked = true},
        ProjectManagerVisualBrowseTarget::NewProjectLocation, result);

    ASSERT_EQ(result.intents.size(), 10U);
    EXPECT_TRUE(
        std::holds_alternative<ProjectManagerVisualRequestImportProject>(result.intents[0]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerVisualRequestScanFolder>(result.intents[1]));
    EXPECT_EQ(std::get<ProjectManagerVisualOpenProject>(result.intents[2]).projectId,
              "project.alpha");
    EXPECT_EQ(std::get<ProjectManagerVisualOpenProjectFolder>(result.intents[3]).projectId,
              "project.alpha");
    EXPECT_EQ(std::get<ProjectManagerVisualRequestDuplicateProject>(result.intents[4]).projectId,
              "project.alpha");
    EXPECT_EQ(std::get<ProjectManagerVisualRequestRenameProject>(result.intents[5]).projectId,
              "project.alpha");
    EXPECT_EQ(std::get<ProjectManagerVisualOpenTemplateFolder>(result.intents[6]).templateId,
              "template.empty-3d");
    EXPECT_TRUE(std::holds_alternative<ProjectManagerVisualCheckForUpdates>(result.intents[7]));
    EXPECT_EQ(std::get<ProjectManagerVisualBrowseProjectLocation>(result.intents[8]).target,
              ProjectManagerVisualBrowseTarget::DefaultLocation);
    EXPECT_EQ(std::get<ProjectManagerVisualBrowseProjectLocation>(result.intents[9]).target,
              ProjectManagerVisualBrowseTarget::NewProjectLocation);
}

TEST(ProjectManagerVisualExternalIntent, KeepsModalEntryActionsLocal) {
    ProjectManagerVisualSurfaceResult result{};
    detail::AppendProjectManagerVisualToolbarIntents(
        ProjectManagerVisualProjectToolbarResult{.firstActionClicked = true}, result);
    detail::AppendProjectManagerVisualProjectDetailIntents(
        ProjectManagerVisualProjectDetailResult{
            .saveTemplateClicked = true,
            .removeProjectClicked = true,
        },
        "project.alpha", result);
    detail::AppendProjectManagerVisualTemplateDetailIntents(
        ProjectManagerVisualTemplateDetailResult{
            .createProjectClicked = true,
            .deleteTemplateClicked = true,
        },
        "template.empty-3d", result);

    EXPECT_TRUE(result.intents.empty());
}

TEST(ProjectManagerVisualExternalIntent, StoresEveryModalIntentAlternative) {
    ProjectManagerVisualSurfaceResult result{};
    result.intents.emplace_back(ProjectManagerVisualCreateProject{
        .templateId = "preview.template.empty-3d",
        .projectName = "New Project",
        .parentLocation = R"(D:\Projects)",
    });
    result.intents.emplace_back(ProjectManagerVisualSaveProjectAsTemplate{
        .sourceProjectId = "preview.project.alpha",
        .name = "Alpha Template",
        .description = "Reusable setup",
        .includeContent = true,
        .includeConfig = false,
        .includeDefaultScene = true,
    });
    result.intents.emplace_back(
        ProjectManagerVisualRemoveProject{.projectId = "preview.project.alpha"});
    result.intents.emplace_back(
        ProjectManagerVisualDeleteTemplate{.templateId = "preview.template.custom"});

    ASSERT_EQ(result.intents.size(), 4U);
    EXPECT_TRUE(std::holds_alternative<ProjectManagerVisualCreateProject>(result.intents[0]));
    EXPECT_TRUE(
        std::holds_alternative<ProjectManagerVisualSaveProjectAsTemplate>(result.intents[1]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerVisualRemoveProject>(result.intents[2]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerVisualDeleteTemplate>(result.intents[3]));
}

TEST(ProjectManagerVisualExternalIntent, OwnsModalPayloadAfterDraftStorageChanges) {
    std::string projectName = "New Project";
    std::string parentLocation = R"(D:\Projects)";
    std::string templateName = "Alpha Template";
    std::string description = "Reusable setup";

    ProjectManagerVisualExternalIntent create = ProjectManagerVisualCreateProject{
        .templateId = "preview.template.empty-3d",
        .projectName = projectName,
        .parentLocation = parentLocation,
    };
    ProjectManagerVisualExternalIntent save = ProjectManagerVisualSaveProjectAsTemplate{
        .sourceProjectId = "preview.project.alpha",
        .name = templateName,
        .description = description,
        .includeContent = true,
        .includeConfig = true,
        .includeDefaultScene = false,
    };

    projectName.assign("changed");
    parentLocation.assign("changed");
    templateName.assign("changed");
    description.assign("changed");

    const auto& createPayload = std::get<ProjectManagerVisualCreateProject>(create);
    EXPECT_EQ(createPayload.projectName, "New Project");
    EXPECT_EQ(createPayload.parentLocation, R"(D:\Projects)");
    const auto& savePayload = std::get<ProjectManagerVisualSaveProjectAsTemplate>(save);
    EXPECT_EQ(savePayload.name, "Alpha Template");
    EXPECT_EQ(savePayload.description, "Reusable setup");
}

TEST(ProjectManagerVisualExternalIntent, AssemblesCreateAndSaveModalCommits) {
    const auto content = ModalContent();
    ProjectManagerVisualPreviewState state{};
    state.newProjectTemplateIndex = 1;
    CopyStateText(state.newProjectName, "Ocean Project");
    CopyStateText(state.newProjectLocation, R"(E:\Work)");
    state.saveTemplateSourceProjectIndex = 1;
    CopyStateText(state.saveTemplateName, "Ocean Template");
    CopyStateText(state.saveTemplateDescription, "Water defaults");
    state.saveTemplateIncludeContent = false;
    state.saveTemplateIncludeConfig = true;
    state.saveTemplateIncludeDefaultScene = false;
    ProjectManagerVisualSurfaceResult result{};

    auto create =
        detail::AppendProjectManagerVisualCreateProjectIntent(true, content, state, result);
    ASSERT_TRUE(create.IsOk());
    auto save = detail::AppendProjectManagerVisualSaveTemplateIntent(true, content, state, result);
    ASSERT_TRUE(save.IsOk());

    ASSERT_EQ(result.intents.size(), 2U);
    const auto& createPayload = std::get<ProjectManagerVisualCreateProject>(result.intents[0]);
    EXPECT_EQ(createPayload.templateId, "preview.template.custom");
    EXPECT_EQ(createPayload.projectName, "Ocean Project");
    EXPECT_EQ(createPayload.parentLocation, R"(E:\Work)");
    const auto& savePayload =
        std::get<ProjectManagerVisualSaveProjectAsTemplate>(result.intents[1]);
    EXPECT_EQ(savePayload.sourceProjectId, "preview.project.beta");
    EXPECT_EQ(savePayload.name, "Ocean Template");
    EXPECT_EQ(savePayload.description, "Water defaults");
    EXPECT_FALSE(savePayload.includeContent);
    EXPECT_TRUE(savePayload.includeConfig);
    EXPECT_FALSE(savePayload.includeDefaultScene);
}

TEST(ProjectManagerVisualExternalIntent, AssemblesRemoveAndDeleteConfirmations) {
    const auto content = ModalContent();
    ProjectManagerVisualPreviewState state{};
    ProjectManagerVisualSurfaceResult result{};

    state.pendingConfirmation = ProjectManagerVisualConfirmation::RemoveProject;
    state.pendingConfirmationIndex = 1;
    auto remove =
        detail::AppendProjectManagerVisualConfirmationIntent(true, content, state, result);
    ASSERT_TRUE(remove.IsOk());

    state.pendingConfirmation = ProjectManagerVisualConfirmation::DeleteCustomTemplate;
    state.pendingConfirmationIndex = 1;
    auto removeTemplate =
        detail::AppendProjectManagerVisualConfirmationIntent(true, content, state, result);
    ASSERT_TRUE(removeTemplate.IsOk());

    ASSERT_EQ(result.intents.size(), 2U);
    EXPECT_EQ(std::get<ProjectManagerVisualRemoveProject>(result.intents[0]).projectId,
              "preview.project.beta");
    EXPECT_EQ(std::get<ProjectManagerVisualDeleteTemplate>(result.intents[1]).templateId,
              "preview.template.custom");
}

TEST(ProjectManagerVisualExternalIntent, RejectsInvalidModalIdentityWithoutEmittingIntent) {
    const auto content = ModalContent();
    ProjectManagerVisualPreviewState state{};
    ProjectManagerVisualSurfaceResult result{};

    state.newProjectTemplateIndex = -1;
    EXPECT_TRUE(detail::AppendProjectManagerVisualCreateProjectIntent(true, content, state, result)
                    .IsErr());
    state.saveTemplateSourceProjectIndex = static_cast<int>(content.projects.size());
    EXPECT_TRUE(
        detail::AppendProjectManagerVisualSaveTemplateIntent(true, content, state, result).IsErr());
    state.pendingConfirmation = ProjectManagerVisualConfirmation::RemoveProject;
    state.pendingConfirmationIndex = static_cast<int>(content.projects.size());
    EXPECT_TRUE(
        detail::AppendProjectManagerVisualConfirmationIntent(true, content, state, result).IsErr());
    state.pendingConfirmation = ProjectManagerVisualConfirmation::DeleteCustomTemplate;
    state.pendingConfirmationIndex = -1;
    EXPECT_TRUE(
        detail::AppendProjectManagerVisualConfirmationIntent(true, content, state, result).IsErr());
    state.pendingConfirmation = ProjectManagerVisualConfirmation::None;
    state.pendingConfirmationIndex = 0;
    EXPECT_TRUE(
        detail::AppendProjectManagerVisualConfirmationIntent(true, content, state, result).IsErr());

    EXPECT_TRUE(result.intents.empty());
}

TEST(ProjectManagerVisualExternalIntent, IgnoresModalActionsThatWereNotCommitted) {
    const auto content = ModalContent();
    ProjectManagerVisualPreviewState state{};
    state.newProjectTemplateIndex = -1;
    state.saveTemplateSourceProjectIndex = -1;
    state.pendingConfirmation = ProjectManagerVisualConfirmation::None;
    state.pendingConfirmationIndex = -1;
    ProjectManagerVisualSurfaceResult result{};

    EXPECT_TRUE(detail::AppendProjectManagerVisualCreateProjectIntent(false, content, state, result)
                    .IsOk());
    EXPECT_TRUE(
        detail::AppendProjectManagerVisualSaveTemplateIntent(false, content, state, result).IsOk());
    EXPECT_TRUE(
        detail::AppendProjectManagerVisualConfirmationIntent(false, content, state, result).IsOk());

    EXPECT_TRUE(result.intents.empty());
}

} // namespace
