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

using ProjectManagerDrawResult = decltype(DrawProjectManagerSurface(
    std::declval<duct::dgui::DguiFrame&>(), std::declval<const ProjectManagerSurfaceFonts&>(),
    std::declval<const ProjectManagerContentView&>(), std::declval<ProjectManagerSurfaceState&>(),
    std::declval<std::optional<ProjectManagerStartupErrorView>>(), 0.0F));

static_assert(std::is_same_v<ProjectManagerDrawResult, duct::Result<ProjectManagerSurfaceResult>>);

TEST(ProjectManagerStartupError, IsClosedByDefault) {
    ProjectManagerSurfaceState state{};

    EXPECT_FALSE(state.startupErrorOpen);
}

constexpr std::array<ProjectManagerProjectView, 2> kModalProjects{{
    ProjectManagerProjectView{.stableId = "preview.project.alpha"},
    ProjectManagerProjectView{.stableId = "preview.project.beta"},
}};

constexpr std::array<ProjectManagerTemplateView, 2> kModalTemplates{{
    ProjectManagerTemplateView{.stableId = "preview.template.empty-3d"},
    ProjectManagerTemplateView{.stableId = "preview.template.custom"},
}};

[[nodiscard]] constexpr auto ModalContent() -> ProjectManagerContentView {
    return ProjectManagerContentView{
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
    ProjectManagerSurfaceResult result{};
    result.intents.emplace_back(ProjectManagerRequestImportProject{});
    result.intents.emplace_back(ProjectManagerRequestScanFolder{});
    result.intents.emplace_back(ProjectManagerRequestCancelScan{});
    result.intents.emplace_back(ProjectManagerOpenProject{.projectId = "project.alpha"});
    result.intents.emplace_back(ProjectManagerOpenProjectFolder{.projectId = "project.alpha"});
    result.intents.emplace_back(
        ProjectManagerRequestDuplicateProject{.projectId = "project.alpha"});
    result.intents.emplace_back(ProjectManagerRequestRenameProject{.projectId = "project.alpha"});
    result.intents.emplace_back(
        ProjectManagerOpenTemplateFolder{.templateId = "template.empty-3d"});
    result.intents.emplace_back(ProjectManagerCheckForUpdates{});
    result.intents.emplace_back(ProjectManagerBrowseProjectLocation{
        .target = ProjectManagerBrowseTarget::DefaultLocation,
    });
    result.intents.emplace_back(ProjectManagerBrowseProjectLocation{
        .target = ProjectManagerBrowseTarget::NewProjectLocation,
    });
    result.intents.emplace_back(ProjectManagerRequestResetRecentIndex{});
    result.intents.emplace_back(ProjectManagerDismissOperationFeedback{});
    result.intents.emplace_back(ProjectManagerSelectUiScale{
        .scale = duct::ui_runtime::UiUserScale::Percent150,
    });

    ASSERT_EQ(result.intents.size(), 14U);
    EXPECT_TRUE(std::holds_alternative<ProjectManagerRequestImportProject>(result.intents[0]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerRequestScanFolder>(result.intents[1]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerRequestCancelScan>(result.intents[2]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerOpenProject>(result.intents[3]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerOpenProjectFolder>(result.intents[4]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerRequestDuplicateProject>(result.intents[5]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerRequestRenameProject>(result.intents[6]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerOpenTemplateFolder>(result.intents[7]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerCheckForUpdates>(result.intents[8]));
    EXPECT_EQ(std::get<ProjectManagerBrowseProjectLocation>(result.intents[9]).target,
              ProjectManagerBrowseTarget::DefaultLocation);
    EXPECT_EQ(std::get<ProjectManagerBrowseProjectLocation>(result.intents[10]).target,
              ProjectManagerBrowseTarget::NewProjectLocation);
    EXPECT_TRUE(std::holds_alternative<ProjectManagerRequestResetRecentIndex>(result.intents[11]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerDismissOperationFeedback>(result.intents[12]));
    EXPECT_EQ(std::get<ProjectManagerSelectUiScale>(result.intents[13]).scale,
              duct::ui_runtime::UiUserScale::Percent150);
}

TEST(ProjectManagerExternalIntent, OwnsStableIdsAfterSourceStorageChanges) {
    std::string projectId = "project.alpha";
    std::string templateId = "template.empty-3d";
    ProjectManagerExternalIntent projectIntent = ProjectManagerOpenProject{.projectId = projectId};
    ProjectManagerExternalIntent templateIntent =
        ProjectManagerOpenTemplateFolder{.templateId = templateId};

    projectId.assign("changed");
    templateId.assign("changed");

    EXPECT_EQ(std::get<ProjectManagerOpenProject>(projectIntent).projectId, "project.alpha");
    EXPECT_EQ(std::get<ProjectManagerOpenTemplateFolder>(templateIntent).templateId,
              "template.empty-3d");
}

TEST(ProjectManagerExternalIntent, ConvertsOnlyNonModalControlResultsInDrawOrder) {
    ProjectManagerSurfaceResult result{};
    detail::AppendProjectManagerToolbarIntents(
        ProjectManagerProjectToolbarResult{
            .importProjectClicked = true,
            .scanFolderClicked = true,
        },
        false, result);
    detail::AppendProjectManagerProjectDetailIntents(
        ProjectManagerProjectDetailResult{
            .openProjectClicked = true,
            .openProjectFolderClicked = true,
            .duplicateProjectClicked = true,
            .renameProjectClicked = true,
        },
        "project.alpha", result);
    detail::AppendProjectManagerTemplateDetailIntents(
        ProjectManagerTemplateDetailResult{.openTemplateFolderClicked = true}, "template.empty-3d",
        result);
    detail::AppendProjectManagerStatusBarIntents(
        ProjectManagerStatusBarResult{.updateClicked = true}, result);
    detail::AppendProjectManagerBrowseIntent(ProjectManagerPathFieldResult{.browseClicked = true},
                                             ProjectManagerBrowseTarget::DefaultLocation, result);
    detail::AppendProjectManagerBrowseIntent(ProjectManagerPathFieldResult{.browseClicked = true},
                                             ProjectManagerBrowseTarget::NewProjectLocation,
                                             result);

    ASSERT_EQ(result.intents.size(), 10U);
    EXPECT_TRUE(std::holds_alternative<ProjectManagerRequestImportProject>(result.intents[0]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerRequestScanFolder>(result.intents[1]));
    EXPECT_EQ(std::get<ProjectManagerOpenProject>(result.intents[2]).projectId, "project.alpha");
    EXPECT_EQ(std::get<ProjectManagerOpenProjectFolder>(result.intents[3]).projectId,
              "project.alpha");
    EXPECT_EQ(std::get<ProjectManagerRequestDuplicateProject>(result.intents[4]).projectId,
              "project.alpha");
    EXPECT_EQ(std::get<ProjectManagerRequestRenameProject>(result.intents[5]).projectId,
              "project.alpha");
    EXPECT_EQ(std::get<ProjectManagerOpenTemplateFolder>(result.intents[6]).templateId,
              "template.empty-3d");
    EXPECT_TRUE(std::holds_alternative<ProjectManagerCheckForUpdates>(result.intents[7]));
    EXPECT_EQ(std::get<ProjectManagerBrowseProjectLocation>(result.intents[8]).target,
              ProjectManagerBrowseTarget::DefaultLocation);
    EXPECT_EQ(std::get<ProjectManagerBrowseProjectLocation>(result.intents[9]).target,
              ProjectManagerBrowseTarget::NewProjectLocation);
}

TEST(ProjectManagerExternalIntent, KeepsModalEntryActionsLocal) {
    ProjectManagerSurfaceResult result{};
    detail::AppendProjectManagerToolbarIntents(
        ProjectManagerProjectToolbarResult{.firstActionClicked = true}, false, result);
    detail::AppendProjectManagerProjectDetailIntents(
        ProjectManagerProjectDetailResult{
            .saveTemplateClicked = true,
            .removeProjectClicked = true,
        },
        "project.alpha", result);
    detail::AppendProjectManagerTemplateDetailIntents(
        ProjectManagerTemplateDetailResult{
            .createProjectClicked = true,
            .deleteTemplateClicked = true,
        },
        "template.empty-3d", result);

    EXPECT_TRUE(result.intents.empty());
}

TEST(ProjectManagerExternalIntent, ScanToolbarEmitsExplicitCancelIntentWhileScanning) {
    ProjectManagerSurfaceResult result{};
    detail::AppendProjectManagerToolbarIntents(
        ProjectManagerProjectToolbarResult{.scanFolderClicked = true}, true, result);

    ASSERT_EQ(result.intents.size(), 1U);
    EXPECT_TRUE(std::holds_alternative<ProjectManagerRequestCancelScan>(result.intents.front()));
}

TEST(ProjectManagerExternalIntent, StoresEveryModalIntentAlternative) {
    ProjectManagerSurfaceResult result{};
    result.intents.emplace_back(ProjectManagerCreateProject{
        .templateId = "preview.template.empty-3d",
        .projectName = "New Project",
        .parentLocation = R"(D:\Projects)",
    });
    result.intents.emplace_back(ProjectManagerSaveProjectAsTemplate{
        .sourceProjectId = "preview.project.alpha",
        .name = "Alpha Template",
        .description = "Reusable setup",
        .includeContent = true,
        .includeConfig = false,
        .includeDefaultScene = true,
    });
    result.intents.emplace_back(ProjectManagerRemoveProject{.projectId = "preview.project.alpha"});
    result.intents.emplace_back(
        ProjectManagerDeleteTemplate{.templateId = "preview.template.custom"});

    ASSERT_EQ(result.intents.size(), 4U);
    EXPECT_TRUE(std::holds_alternative<ProjectManagerCreateProject>(result.intents[0]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerSaveProjectAsTemplate>(result.intents[1]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerRemoveProject>(result.intents[2]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerDeleteTemplate>(result.intents[3]));
}

TEST(ProjectManagerExternalIntent, OwnsModalPayloadAfterDraftStorageChanges) {
    std::string projectName = "New Project";
    std::string parentLocation = R"(D:\Projects)";
    std::string templateName = "Alpha Template";
    std::string description = "Reusable setup";

    ProjectManagerExternalIntent create = ProjectManagerCreateProject{
        .templateId = "preview.template.empty-3d",
        .projectName = projectName,
        .parentLocation = parentLocation,
    };
    ProjectManagerExternalIntent save = ProjectManagerSaveProjectAsTemplate{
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

    const auto& createPayload = std::get<ProjectManagerCreateProject>(create);
    EXPECT_EQ(createPayload.projectName, "New Project");
    EXPECT_EQ(createPayload.parentLocation, R"(D:\Projects)");
    const auto& savePayload = std::get<ProjectManagerSaveProjectAsTemplate>(save);
    EXPECT_EQ(savePayload.name, "Alpha Template");
    EXPECT_EQ(savePayload.description, "Reusable setup");
}

TEST(ProjectManagerExternalIntent, AssemblesCreateAndSaveModalCommits) {
    auto content = ModalContent();
    ProjectManagerSurfaceState state{};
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
    content.createDraft = ProjectManagerCreateDraftView{
        .sourceProjectName = state.newProjectName,
        .sourceParentLocation = state.newProjectLocation,
        .projectNameState = ProjectManagerDraftFieldState::Valid,
        .parentLocationState = ProjectManagerDraftFieldState::Valid,
        .displayPath = "E:/Work/Ocean Project",
        .canCreate = true,
    };
    ProjectManagerSurfaceResult result{};

    auto create = detail::AppendProjectManagerCreateProjectIntent(true, content, state, result);
    ASSERT_TRUE(create.IsOk());
    auto save = detail::AppendProjectManagerSaveTemplateIntent(true, content, state, result);
    ASSERT_TRUE(save.IsOk());

    ASSERT_EQ(result.intents.size(), 2U);
    const auto& createPayload = std::get<ProjectManagerCreateProject>(result.intents[0]);
    EXPECT_EQ(createPayload.templateId, "preview.template.custom");
    EXPECT_EQ(createPayload.projectName, "Ocean Project");
    EXPECT_EQ(createPayload.parentLocation, longLocation);
    const auto& savePayload = std::get<ProjectManagerSaveProjectAsTemplate>(result.intents[1]);
    EXPECT_EQ(savePayload.sourceProjectId, "preview.project.beta");
    EXPECT_EQ(savePayload.name, "Ocean Template");
    EXPECT_EQ(savePayload.description, "Water defaults");
    EXPECT_FALSE(savePayload.includeContent);
    EXPECT_TRUE(savePayload.includeConfig);
    EXPECT_FALSE(savePayload.includeDefaultScene);
}

TEST(ProjectManagerExternalIntent, RejectsInvalidOrStaleCreateDraftProjection) {
    ProjectManagerSurfaceState state{};
    CopyStateText(state.newProjectName, "CON");
    state.newProjectLocation = "D:/Projects";
    ProjectManagerSurfaceResult result{};

    auto content = ModalContent();
    content.createDraft = ProjectManagerCreateDraftView{
        .sourceProjectName = state.newProjectName,
        .sourceParentLocation = state.newProjectLocation,
        .projectNameState = ProjectManagerDraftFieldState::Invalid,
        .parentLocationState = ProjectManagerDraftFieldState::Valid,
    };
    auto invalid = detail::AppendProjectManagerCreateProjectIntent(true, content, state, result);
    EXPECT_TRUE(invalid.IsErr());
    EXPECT_TRUE(result.intents.empty());

    content.createDraft = ProjectManagerCreateDraftView{
        .sourceProjectName = "Previous Name",
        .sourceParentLocation = state.newProjectLocation,
        .projectNameState = ProjectManagerDraftFieldState::Valid,
        .parentLocationState = ProjectManagerDraftFieldState::Valid,
        .displayPath = "D:/Projects/Previous Name",
        .canCreate = true,
    };
    auto stale = detail::AppendProjectManagerCreateProjectIntent(true, content, state, result);
    EXPECT_TRUE(stale.IsErr());
    EXPECT_TRUE(result.intents.empty());
}

TEST(ProjectManagerExternalIntent, AssemblesRemoveAndDeleteConfirmations) {
    const auto content = ModalContent();
    ProjectManagerSurfaceState state{};
    ProjectManagerSurfaceResult result{};

    state.pendingConfirmation = ProjectManagerConfirmation::RemoveProject;
    state.pendingConfirmationIndex = 1;
    auto remove = detail::AppendProjectManagerConfirmationIntent(true, content, state, result);
    ASSERT_TRUE(remove.IsOk());

    state.pendingConfirmation = ProjectManagerConfirmation::DeleteCustomTemplate;
    state.pendingConfirmationIndex = 1;
    auto removeTemplate =
        detail::AppendProjectManagerConfirmationIntent(true, content, state, result);
    ASSERT_TRUE(removeTemplate.IsOk());

    ASSERT_EQ(result.intents.size(), 2U);
    EXPECT_EQ(std::get<ProjectManagerRemoveProject>(result.intents[0]).projectId,
              "preview.project.beta");
    EXPECT_EQ(std::get<ProjectManagerDeleteTemplate>(result.intents[1]).templateId,
              "preview.template.custom");
}

TEST(ProjectManagerExternalIntent, ResetConfirmationDoesNotRequireProjectIdentity) {
    ProjectManagerContentView content{};
    ProjectManagerSurfaceState state{};
    ProjectManagerSurfaceResult result{};
    state.pendingConfirmation = ProjectManagerConfirmation::ResetRecentProjects;
    state.pendingConfirmationIndex = -1;

    auto reset = detail::AppendProjectManagerConfirmationIntent(true, content, state, result);

    ASSERT_TRUE(reset.IsOk()) << reset.GetError().Message();
    ASSERT_EQ(result.intents.size(), 1U);
    EXPECT_TRUE(
        std::holds_alternative<ProjectManagerRequestResetRecentIndex>(result.intents.front()));
}

TEST(ProjectManagerExternalIntent, RejectsInvalidModalIdentityWithoutEmittingIntent) {
    const auto content = ModalContent();
    ProjectManagerSurfaceState state{};
    ProjectManagerSurfaceResult result{};

    state.newProjectTemplateIndex = -1;
    EXPECT_TRUE(
        detail::AppendProjectManagerCreateProjectIntent(true, content, state, result).IsErr());
    state.saveTemplateSourceProjectIndex = static_cast<int>(content.projects.size());
    EXPECT_TRUE(
        detail::AppendProjectManagerSaveTemplateIntent(true, content, state, result).IsErr());
    state.pendingConfirmation = ProjectManagerConfirmation::RemoveProject;
    state.pendingConfirmationIndex = static_cast<int>(content.projects.size());
    EXPECT_TRUE(
        detail::AppendProjectManagerConfirmationIntent(true, content, state, result).IsErr());
    state.pendingConfirmation = ProjectManagerConfirmation::DeleteCustomTemplate;
    state.pendingConfirmationIndex = -1;
    EXPECT_TRUE(
        detail::AppendProjectManagerConfirmationIntent(true, content, state, result).IsErr());
    state.pendingConfirmation = ProjectManagerConfirmation::None;
    state.pendingConfirmationIndex = 0;
    EXPECT_TRUE(
        detail::AppendProjectManagerConfirmationIntent(true, content, state, result).IsErr());

    EXPECT_TRUE(result.intents.empty());
}

TEST(ProjectManagerExternalIntent, IgnoresModalActionsThatWereNotCommitted) {
    const auto content = ModalContent();
    ProjectManagerSurfaceState state{};
    state.newProjectTemplateIndex = -1;
    state.saveTemplateSourceProjectIndex = -1;
    state.pendingConfirmation = ProjectManagerConfirmation::None;
    state.pendingConfirmationIndex = -1;
    ProjectManagerSurfaceResult result{};

    EXPECT_TRUE(
        detail::AppendProjectManagerCreateProjectIntent(false, content, state, result).IsOk());
    EXPECT_TRUE(
        detail::AppendProjectManagerSaveTemplateIntent(false, content, state, result).IsOk());
    EXPECT_TRUE(
        detail::AppendProjectManagerConfirmationIntent(false, content, state, result).IsOk());

    EXPECT_TRUE(result.intents.empty());
}

} // namespace
