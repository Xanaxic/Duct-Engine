#include "engine/ui/editor_surfaces/project_manager_surface_model.h"

#include <gtest/gtest.h>

#include <array>
#include <string_view>

namespace {

using namespace duct::editor;

constexpr ProjectManagerSummaryView kValidSummary{
    .statusEngineText = "Duct Engine 0.1.0-dev",
    .projectCountText = "4 projects indexed",
    .lastScanText = "Last scan: 14:32",
    .updateActionLabel = "Check for Updates",
    .templateCountText = "5 templates available",
    .newProjectEngineText = "Duct 0.1.0-dev",
    .customTemplateEngineText = "Duct 0.1+",
};

constexpr std::array<ProjectManagerTagView, 1> kProjectTags{{
    ProjectManagerTagView{.label = "3D", .tone = ProjectManagerTagTone::Info},
}};

constexpr std::array<ProjectManagerProjectView, 1> kProjects{{
    ProjectManagerProjectView{
        .stableId = "preview.project.alpha",
        .name = "Alpha",
        .path = R"(D:\Projects\Alpha)",
        .meta = "Edited today",
        .status = "Ready",
        .statusTone = ProjectManagerTagTone::Success,
        .tags = kProjectTags,
        .engineVersion = "Duct 0.1.0-dev",
        .created = "2026-07-01",
        .lastEdited = "Today, 14:32",
        .projectType = "3D",
    },
}};

constexpr std::array<ProjectManagerTagView, 1> kTemplateTags{{
    ProjectManagerTagView{.label = "Built-in", .tone = ProjectManagerTagTone::Neutral},
}};
constexpr std::array<std::string_view, 1> kTemplateIncludes{{"Default Scene"}};
constexpr std::array<ProjectManagerTemplateView, 1> kTemplates{{
    ProjectManagerTemplateView{
        .stableId = "preview.template.empty-3d",
        .name = "Empty 3D",
        .category = "Core",
        .descriptionLine1 = "A clean starting point",
        .descriptionLine2 = "for a 3D project.",
        .engineVersion = "Duct 0.1+",
        .source = ProjectManagerTemplateSource::BuiltIn,
        .tags = kTemplateTags,
        .includes = kTemplateIncludes,
    },
}};

[[nodiscard]] constexpr auto ValidContent() -> ProjectManagerContentView {
    return ProjectManagerContentView{
        .projects = kProjects,
        .templates = kTemplates,
        .summary = kValidSummary,
    };
}

} // namespace

TEST(ProjectManagerSurfaceModel, AcceptsBorrowedValidContent) {
    const auto content = ValidContent();

    ASSERT_TRUE(ValidateProjectManagerContentView(content).IsOk());
    EXPECT_EQ(content.projects.data(), kProjects.data());
    EXPECT_EQ(content.projects.front().tags.data(), kProjectTags.data());
    EXPECT_EQ(content.templates.data(), kTemplates.data());
    EXPECT_EQ(content.templates.front().includes.data(), kTemplateIncludes.data());
}

TEST(ProjectManagerSurfaceModel, CapabilitiesDefaultToFailClosed) {
    const ProjectManagerCapabilityView capabilities;

    EXPECT_FALSE(capabilities.newProject);
    EXPECT_FALSE(capabilities.importProject);
    EXPECT_FALSE(capabilities.scanFolder);
    EXPECT_FALSE(capabilities.openProject);
    EXPECT_FALSE(capabilities.openProjectFolder);
    EXPECT_FALSE(capabilities.duplicateProject);
    EXPECT_FALSE(capabilities.renameProject);
    EXPECT_FALSE(capabilities.saveProjectAsTemplate);
    EXPECT_FALSE(capabilities.removeProject);
    EXPECT_FALSE(capabilities.createProject);
    EXPECT_FALSE(capabilities.openTemplateFolder);
    EXPECT_FALSE(capabilities.deleteTemplate);
    EXPECT_FALSE(capabilities.checkForUpdates);
}

TEST(ProjectManagerSurfaceModel, CreateDraftReadinessRequiresValidCurrentSnapshot) {
    const ProjectManagerCreateDraftView draft{
        .sourceProjectName = "Ocean",
        .sourceParentLocation = "D:/Projects",
        .projectNameState = ProjectManagerDraftFieldState::Valid,
        .parentLocationState = ProjectManagerDraftFieldState::Valid,
        .displayPath = "D:/Projects/Ocean",
        .canCreate = true,
    };

    EXPECT_TRUE(IsProjectManagerCreateDraftReady(draft, "Ocean", "D:/Projects"));
    EXPECT_FALSE(IsProjectManagerCreateDraftReady(draft, "CON", "D:/Projects"));
    EXPECT_FALSE(IsProjectManagerCreateDraftReady(draft, "Ocean", "D:/Other"));
}

TEST(ProjectManagerSurfaceModel, RejectsIncoherentCreateDraftCapability) {
    auto content = ValidContent();
    content.createDraft = ProjectManagerCreateDraftView{
        .sourceProjectName = "CON",
        .sourceParentLocation = "D:/Projects",
        .projectNameState = ProjectManagerDraftFieldState::Invalid,
        .parentLocationState = ProjectManagerDraftFieldState::Valid,
        .displayPath = "D:/Projects/CON",
        .canCreate = true,
    };

    EXPECT_TRUE(ValidateProjectManagerContentView(content).IsErr());
}

TEST(ProjectManagerSurfaceModel, AcceptsEmptyProjectsButRequiresTemplatesAndSummaryText) {
    auto content = ValidContent();
    content.projects = {};
    EXPECT_TRUE(ValidateProjectManagerContentView(content).IsOk());

    content = ValidContent();
    content.templates = {};
    EXPECT_TRUE(ValidateProjectManagerContentView(content).IsErr());

    auto projects = kProjects;
    projects.front().name = {};
    content = ValidContent();
    content.projects = projects;
    EXPECT_TRUE(ValidateProjectManagerContentView(content).IsErr());

    content = ValidContent();
    content.summary.projectCountText = {};
    EXPECT_TRUE(ValidateProjectManagerContentView(content).IsErr());
}

TEST(ProjectManagerSurfaceModel, FormalSortCatalogRequiresThreeNonEmptyLabels) {
    auto content = ValidContent();
    constexpr std::array<const char*, 2> kInvalidSortItems{"Recently Opened", nullptr};
    content.projectSortItems = kInvalidSortItems;

    auto result = ValidateProjectManagerContentView(content);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerSurfaceModel, RejectsMissingOrDuplicateStableIds) {
    auto projects = std::array{kProjects.front(), kProjects.front()};
    auto content = ValidContent();
    content.projects = projects;
    EXPECT_TRUE(ValidateProjectManagerContentView(content).IsErr());

    projects[1].stableId = {};
    content.projects = projects;
    EXPECT_TRUE(ValidateProjectManagerContentView(content).IsErr());

    auto templates = std::array{kTemplates.front(), kTemplates.front()};
    content = ValidContent();
    content.templates = templates;
    EXPECT_TRUE(ValidateProjectManagerContentView(content).IsErr());
}

TEST(ProjectManagerSurfaceModel, RejectsPresentationCapacityOverflow) {
    constexpr std::array<ProjectManagerTagView, 5> tooManyProjectTags{};
    auto projects = kProjects;
    projects.front().tags = tooManyProjectTags;
    auto content = ValidContent();
    content.projects = projects;
    EXPECT_TRUE(ValidateProjectManagerContentView(content).IsErr());

    constexpr std::array<ProjectManagerTagView, 3> tooManyTemplateTags{};
    auto templates = kTemplates;
    templates.front().tags = tooManyTemplateTags;
    content = ValidContent();
    content.templates = templates;
    EXPECT_TRUE(ValidateProjectManagerContentView(content).IsErr());

    constexpr std::array<std::string_view, 5> tooManyIncludes{};
    templates = kTemplates;
    templates.front().includes = tooManyIncludes;
    content.templates = templates;
    EXPECT_TRUE(ValidateProjectManagerContentView(content).IsErr());
}

TEST(ProjectManagerSurfaceModel, RejectsEmptyNestedLabels) {
    constexpr std::array<ProjectManagerTagView, 1> emptyTag{{}};
    auto projects = kProjects;
    projects.front().tags = emptyTag;
    auto content = ValidContent();
    content.projects = projects;
    EXPECT_TRUE(ValidateProjectManagerContentView(content).IsErr());

    constexpr std::array<std::string_view, 1> emptyInclude{{{}}};
    auto templates = kTemplates;
    templates.front().includes = emptyInclude;
    content = ValidContent();
    content.templates = templates;
    EXPECT_TRUE(ValidateProjectManagerContentView(content).IsErr());
}
