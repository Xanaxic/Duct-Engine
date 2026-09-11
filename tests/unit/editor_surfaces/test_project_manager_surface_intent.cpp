#include "engine/ui/editor_surfaces/project_manager_surface.h"
#include "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"
#include "engine/ui/editor_surfaces/project_manager_surface_intent.h"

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

using ProjectManagerDrawResult = decltype(project_manager::DrawSurface(
    std::declval<duct::dgui::Frame&>(), std::declval<const project_manager::SurfaceFonts&>(),
    std::declval<const project_manager::ContentView&>(),
    std::declval<project_manager::SurfaceState&>(),
    std::declval<std::optional<project_manager::StartupErrorView>>(), 0.0F));

static_assert(
    std::is_same_v<ProjectManagerDrawResult, duct::Result<project_manager::SurfaceResult>>);

TEST(ProjectManagerStartupError, IsClosedByDefault) {
    project_manager::SurfaceState state{};

    EXPECT_FALSE(state.startupErrorOpen);
}

constexpr std::array<project_manager::ProjectView, 2> kModalProjects{{
    project_manager::ProjectView{.stableId = "preview.project.alpha"},
    project_manager::ProjectView{.stableId = "preview.project.beta"},
}};

constexpr std::array<project_manager::TemplateView, 2> kModalTemplates{{
    project_manager::TemplateView{.stableId = "preview.template.empty-3d"},
    project_manager::TemplateView{.stableId = "preview.template.custom"},
}};

[[nodiscard]] constexpr auto ModalContent() -> project_manager::ContentView {
    return project_manager::ContentView{
        .projects = kModalProjects,
        .templates = kModalTemplates,
    };
}

template <std::size_t Capacity>
void CopyStateText(char (&destination)[Capacity], std::string_view source) {
    const std::size_t count = source.copy(destination, Capacity - 1);
    destination[count] = '\0';
}

TEST(ProjectManagerExternalIntent, StoresEveryNonModalIntentAlternative) {
    project_manager::SurfaceResult result{};
    result.intents.emplace_back(project_manager::RequestImportProject{});
    result.intents.emplace_back(project_manager::RequestScanFolder{});
    result.intents.emplace_back(project_manager::RequestCancelScan{});
    result.intents.emplace_back(project_manager::OpenProject{.projectId = "project.alpha"});
    result.intents.emplace_back(project_manager::OpenProjectFolder{.projectId = "project.alpha"});
    result.intents.emplace_back(
        project_manager::RequestDuplicateProject{.projectId = "project.alpha"});
    result.intents.emplace_back(
        project_manager::RequestRenameProject{.projectId = "project.alpha"});
    result.intents.emplace_back(
        project_manager::OpenTemplateFolder{.templateId = "template.empty-3d"});
    result.intents.emplace_back(project_manager::CheckForUpdates{});
    result.intents.emplace_back(project_manager::BrowseProjectLocation{
        .target = project_manager::BrowseTarget::DefaultLocation,
    });
    result.intents.emplace_back(project_manager::BrowseProjectLocation{
        .target = project_manager::BrowseTarget::NewProjectLocation,
    });
    result.intents.emplace_back(project_manager::RequestResetRecentIndex{});
    result.intents.emplace_back(project_manager::DismissOperationFeedback{});
    result.intents.emplace_back(project_manager::SelectUiScale{
        .scale = duct::ui_runtime::UserScale::Percent150,
    });

    ASSERT_EQ(result.intents.size(), 14U);
    EXPECT_TRUE(std::holds_alternative<project_manager::RequestImportProject>(result.intents[0]));
    EXPECT_TRUE(std::holds_alternative<project_manager::RequestScanFolder>(result.intents[1]));
    EXPECT_TRUE(std::holds_alternative<project_manager::RequestCancelScan>(result.intents[2]));
    EXPECT_TRUE(std::holds_alternative<project_manager::OpenProject>(result.intents[3]));
    EXPECT_TRUE(std::holds_alternative<project_manager::OpenProjectFolder>(result.intents[4]));
    EXPECT_TRUE(
        std::holds_alternative<project_manager::RequestDuplicateProject>(result.intents[5]));
    EXPECT_TRUE(std::holds_alternative<project_manager::RequestRenameProject>(result.intents[6]));
    EXPECT_TRUE(std::holds_alternative<project_manager::OpenTemplateFolder>(result.intents[7]));
    EXPECT_TRUE(std::holds_alternative<project_manager::CheckForUpdates>(result.intents[8]));
    EXPECT_EQ(std::get<project_manager::BrowseProjectLocation>(result.intents[9]).target,
              project_manager::BrowseTarget::DefaultLocation);
    EXPECT_EQ(std::get<project_manager::BrowseProjectLocation>(result.intents[10]).target,
              project_manager::BrowseTarget::NewProjectLocation);
    EXPECT_TRUE(
        std::holds_alternative<project_manager::RequestResetRecentIndex>(result.intents[11]));
    EXPECT_TRUE(
        std::holds_alternative<project_manager::DismissOperationFeedback>(result.intents[12]));
    EXPECT_EQ(std::get<project_manager::SelectUiScale>(result.intents[13]).scale,
              duct::ui_runtime::UserScale::Percent150);
}

TEST(ProjectManagerExternalIntent, OwnsStableIdsAfterSourceStorageChanges) {
    std::string projectId = "project.alpha";
    std::string templateId = "template.empty-3d";
    project_manager::ExternalIntent projectIntent =
        project_manager::OpenProject{.projectId = projectId};
    project_manager::ExternalIntent templateIntent =
        project_manager::OpenTemplateFolder{.templateId = templateId};

    projectId.assign("changed");
    templateId.assign("changed");

    EXPECT_EQ(std::get<project_manager::OpenProject>(projectIntent).projectId, "project.alpha");
    EXPECT_EQ(std::get<project_manager::OpenTemplateFolder>(templateIntent).templateId,
              "template.empty-3d");
}

TEST(ProjectManagerExternalIntent, ConvertsOnlyNonModalControlResultsInDrawOrder) {
    project_manager::SurfaceResult result{};
    project_manager::AppendToolbarIntents(
        project_manager::ProjectToolbarResult{
            .importProjectClicked = true,
            .scanFolderClicked = true,
        },
        false, result);
    project_manager::AppendProjectDetailIntents(
        project_manager::ProjectDetailResult{
            .openProjectClicked = true,
            .openProjectFolderClicked = true,
            .duplicateProjectClicked = true,
            .renameProjectClicked = true,
        },
        "project.alpha", result);
    project_manager::AppendTemplateDetailIntents(
        project_manager::TemplateDetailResult{.openTemplateFolderClicked = true},
        "template.empty-3d", result);
    project_manager::AppendStatusBarIntents(project_manager::StatusBarResult{.updateClicked = true},
                                            result);
    project_manager::AppendBrowseIntent(project_manager::PathFieldResult{.browseClicked = true},
                                        project_manager::BrowseTarget::DefaultLocation, result);
    project_manager::AppendBrowseIntent(project_manager::PathFieldResult{.browseClicked = true},
                                        project_manager::BrowseTarget::NewProjectLocation, result);

    ASSERT_EQ(result.intents.size(), 10U);
    EXPECT_TRUE(std::holds_alternative<project_manager::RequestImportProject>(result.intents[0]));
    EXPECT_TRUE(std::holds_alternative<project_manager::RequestScanFolder>(result.intents[1]));
    EXPECT_EQ(std::get<project_manager::OpenProject>(result.intents[2]).projectId, "project.alpha");
    EXPECT_EQ(std::get<project_manager::OpenProjectFolder>(result.intents[3]).projectId,
              "project.alpha");
    EXPECT_EQ(std::get<project_manager::RequestDuplicateProject>(result.intents[4]).projectId,
              "project.alpha");
    EXPECT_EQ(std::get<project_manager::RequestRenameProject>(result.intents[5]).projectId,
              "project.alpha");
    EXPECT_EQ(std::get<project_manager::OpenTemplateFolder>(result.intents[6]).templateId,
              "template.empty-3d");
    EXPECT_TRUE(std::holds_alternative<project_manager::CheckForUpdates>(result.intents[7]));
    EXPECT_EQ(std::get<project_manager::BrowseProjectLocation>(result.intents[8]).target,
              project_manager::BrowseTarget::DefaultLocation);
    EXPECT_EQ(std::get<project_manager::BrowseProjectLocation>(result.intents[9]).target,
              project_manager::BrowseTarget::NewProjectLocation);
}

TEST(ProjectManagerExternalIntent, KeepsModalEntryActionsLocal) {
    project_manager::SurfaceResult result{};
    project_manager::AppendToolbarIntents(
        project_manager::ProjectToolbarResult{.firstActionClicked = true}, false, result);
    project_manager::AppendProjectDetailIntents(
        project_manager::ProjectDetailResult{
            .saveTemplateClicked = true,
            .removeProjectClicked = true,
        },
        "project.alpha", result);
    project_manager::AppendTemplateDetailIntents(
        project_manager::TemplateDetailResult{
            .createProjectClicked = true,
            .deleteTemplateClicked = true,
        },
        "template.empty-3d", result);

    EXPECT_TRUE(result.intents.empty());
}

TEST(ProjectManagerExternalIntent, ScanToolbarEmitsExplicitCancelIntentWhileScanning) {
    project_manager::SurfaceResult result{};
    project_manager::AppendToolbarIntents(
        project_manager::ProjectToolbarResult{.scanFolderClicked = true}, true, result);

    ASSERT_EQ(result.intents.size(), 1U);
    EXPECT_TRUE(std::holds_alternative<project_manager::RequestCancelScan>(result.intents.front()));
}

TEST(ProjectManagerExternalIntent, StoresEveryModalIntentAlternative) {
    project_manager::SurfaceResult result{};
    result.intents.emplace_back(project_manager::CreateProject{
        .templateId = "preview.template.empty-3d",
        .projectName = "New Project",
        .parentLocation = R"(D:\Projects)",
    });
    result.intents.emplace_back(project_manager::SaveProjectAsTemplate{
        .sourceProjectId = "preview.project.alpha",
        .name = "Alpha Template",
        .description = "Reusable setup",
        .includeContent = true,
        .includeConfig = false,
        .includeDefaultScene = true,
    });
    result.intents.emplace_back(
        project_manager::RemoveProject{.projectId = "preview.project.alpha"});
    result.intents.emplace_back(
        project_manager::DeleteTemplate{.templateId = "preview.template.custom"});

    ASSERT_EQ(result.intents.size(), 4U);
    EXPECT_TRUE(std::holds_alternative<project_manager::CreateProject>(result.intents[0]));
    EXPECT_TRUE(std::holds_alternative<project_manager::SaveProjectAsTemplate>(result.intents[1]));
    EXPECT_TRUE(std::holds_alternative<project_manager::RemoveProject>(result.intents[2]));
    EXPECT_TRUE(std::holds_alternative<project_manager::DeleteTemplate>(result.intents[3]));
}

TEST(ProjectManagerExternalIntent, OwnsModalPayloadAfterDraftStorageChanges) {
    std::string projectName = "New Project";
    std::string parentLocation = R"(D:\Projects)";
    std::string templateName = "Alpha Template";
    std::string description = "Reusable setup";

    project_manager::ExternalIntent create = project_manager::CreateProject{
        .templateId = "preview.template.empty-3d",
        .projectName = projectName,
        .parentLocation = parentLocation,
    };
    project_manager::ExternalIntent save = project_manager::SaveProjectAsTemplate{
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

    const auto& createPayload = std::get<project_manager::CreateProject>(create);
    EXPECT_EQ(createPayload.projectName, "New Project");
    EXPECT_EQ(createPayload.parentLocation, R"(D:\Projects)");
    const auto& savePayload = std::get<project_manager::SaveProjectAsTemplate>(save);
    EXPECT_EQ(savePayload.name, "Alpha Template");
    EXPECT_EQ(savePayload.description, "Reusable setup");
}

TEST(ProjectManagerExternalIntent, AssemblesCreateAndSaveModalCommits) {
    auto content = ModalContent();
    project_manager::SurfaceState state{};
    state.newProjectTemplateIndex = 1;
    CopyStateText(state.newProjectName, "Ocean Project");
    const std::string longLocation =
        "E:/Work/\xE9\xA1\xB9\xE7\x9B\xAE/\xF0\x9F\x98\x80/" + std::string(300, 'x');
    state.newProjectLocation = longLocation;
    state.saveTemplateSourceProjectIndex = 1;
    CopyStateText(state.saveTemplateName, "Ocean Template");
    CopyStateText(state.saveTemplateDescription, "Water defaults");
    state.saveTemplateIncludeContent = false;
    state.saveTemplateIncludeConfig = true;
    state.saveTemplateIncludeDefaultScene = false;
    content.createDraft = project_manager::CreateDraftView{
        .sourceProjectName = state.newProjectName,
        .sourceParentLocation = state.newProjectLocation,
        .projectNameState = project_manager::DraftFieldState::Valid,
        .parentLocationState = project_manager::DraftFieldState::Valid,
        .displayPath = "E:/Work/Ocean Project",
        .canCreate = true,
    };
    project_manager::SurfaceResult result{};

    auto create = project_manager::AppendCreateProjectIntent(true, content, state, result);
    ASSERT_TRUE(create.IsOk());
    auto save = project_manager::AppendSaveTemplateIntent(true, content, state, result);
    ASSERT_TRUE(save.IsOk());

    ASSERT_EQ(result.intents.size(), 2U);
    const auto& createPayload = std::get<project_manager::CreateProject>(result.intents[0]);
    EXPECT_EQ(createPayload.templateId, "preview.template.custom");
    EXPECT_EQ(createPayload.projectName, "Ocean Project");
    EXPECT_EQ(createPayload.parentLocation, longLocation);
    const auto& savePayload = std::get<project_manager::SaveProjectAsTemplate>(result.intents[1]);
    EXPECT_EQ(savePayload.sourceProjectId, "preview.project.beta");
    EXPECT_EQ(savePayload.name, "Ocean Template");
    EXPECT_EQ(savePayload.description, "Water defaults");
    EXPECT_FALSE(savePayload.includeContent);
    EXPECT_TRUE(savePayload.includeConfig);
    EXPECT_FALSE(savePayload.includeDefaultScene);
}

TEST(ProjectManagerExternalIntent, RejectsInvalidOrStaleCreateDraftProjection) {
    project_manager::SurfaceState state{};
    CopyStateText(state.newProjectName, "CON");
    state.newProjectLocation = "D:/Projects";
    project_manager::SurfaceResult result{};

    auto content = ModalContent();
    content.createDraft = project_manager::CreateDraftView{
        .sourceProjectName = state.newProjectName,
        .sourceParentLocation = state.newProjectLocation,
        .projectNameState = project_manager::DraftFieldState::Invalid,
        .parentLocationState = project_manager::DraftFieldState::Valid,
    };
    auto invalid = project_manager::AppendCreateProjectIntent(true, content, state, result);
    EXPECT_TRUE(invalid.IsErr());
    EXPECT_TRUE(result.intents.empty());

    content.createDraft = project_manager::CreateDraftView{
        .sourceProjectName = "Previous Name",
        .sourceParentLocation = state.newProjectLocation,
        .projectNameState = project_manager::DraftFieldState::Valid,
        .parentLocationState = project_manager::DraftFieldState::Valid,
        .displayPath = "D:/Projects/Previous Name",
        .canCreate = true,
    };
    auto stale = project_manager::AppendCreateProjectIntent(true, content, state, result);
    EXPECT_TRUE(stale.IsErr());
    EXPECT_TRUE(result.intents.empty());
}

TEST(ProjectManagerExternalIntent, AssemblesRemoveAndDeleteConfirmations) {
    const auto content = ModalContent();
    project_manager::SurfaceState state{};
    project_manager::SurfaceResult result{};

    state.pendingConfirmation = project_manager::Confirmation::RemoveProject;
    state.pendingConfirmationIndex = 1;
    auto remove = project_manager::AppendConfirmationIntent(true, content, state, result);
    ASSERT_TRUE(remove.IsOk());

    state.pendingConfirmation = project_manager::Confirmation::DeleteCustomTemplate;
    state.pendingConfirmationIndex = 1;
    auto removeTemplate = project_manager::AppendConfirmationIntent(true, content, state, result);
    ASSERT_TRUE(removeTemplate.IsOk());

    ASSERT_EQ(result.intents.size(), 2U);
    EXPECT_EQ(std::get<project_manager::RemoveProject>(result.intents[0]).projectId,
              "preview.project.beta");
    EXPECT_EQ(std::get<project_manager::DeleteTemplate>(result.intents[1]).templateId,
              "preview.template.custom");
}

TEST(ProjectManagerExternalIntent, ResetConfirmationDoesNotRequireProjectIdentity) {
    project_manager::ContentView content{};
    project_manager::SurfaceState state{};
    project_manager::SurfaceResult result{};
    state.pendingConfirmation = project_manager::Confirmation::ResetRecentProjects;
    state.pendingConfirmationIndex = -1;

    auto reset = project_manager::AppendConfirmationIntent(true, content, state, result);

    ASSERT_TRUE(reset.IsOk()) << reset.GetError().Message();
    ASSERT_EQ(result.intents.size(), 1U);
    EXPECT_TRUE(
        std::holds_alternative<project_manager::RequestResetRecentIndex>(result.intents.front()));
}

TEST(ProjectManagerExternalIntent, RejectsInvalidModalIdentityWithoutEmittingIntent) {
    const auto content = ModalContent();
    project_manager::SurfaceState state{};
    project_manager::SurfaceResult result{};

    state.newProjectTemplateIndex = -1;
    EXPECT_TRUE(project_manager::AppendCreateProjectIntent(true, content, state, result).IsErr());
    state.saveTemplateSourceProjectIndex = static_cast<int>(content.projects.size());
    EXPECT_TRUE(project_manager::AppendSaveTemplateIntent(true, content, state, result).IsErr());
    state.pendingConfirmation = project_manager::Confirmation::RemoveProject;
    state.pendingConfirmationIndex = static_cast<int>(content.projects.size());
    EXPECT_TRUE(project_manager::AppendConfirmationIntent(true, content, state, result).IsErr());
    state.pendingConfirmation = project_manager::Confirmation::DeleteCustomTemplate;
    state.pendingConfirmationIndex = -1;
    EXPECT_TRUE(project_manager::AppendConfirmationIntent(true, content, state, result).IsErr());
    state.pendingConfirmation = project_manager::Confirmation::None;
    state.pendingConfirmationIndex = 0;
    EXPECT_TRUE(project_manager::AppendConfirmationIntent(true, content, state, result).IsErr());

    EXPECT_TRUE(result.intents.empty());
}

TEST(ProjectManagerExternalIntent, IgnoresModalActionsThatWereNotCommitted) {
    const auto content = ModalContent();
    project_manager::SurfaceState state{};
    state.newProjectTemplateIndex = -1;
    state.saveTemplateSourceProjectIndex = -1;
    state.pendingConfirmation = project_manager::Confirmation::None;
    state.pendingConfirmationIndex = -1;
    project_manager::SurfaceResult result{};

    EXPECT_TRUE(project_manager::AppendCreateProjectIntent(false, content, state, result).IsOk());
    EXPECT_TRUE(project_manager::AppendSaveTemplateIntent(false, content, state, result).IsOk());
    EXPECT_TRUE(project_manager::AppendConfirmationIntent(false, content, state, result).IsOk());

    EXPECT_TRUE(result.intents.empty());
}

} // namespace
