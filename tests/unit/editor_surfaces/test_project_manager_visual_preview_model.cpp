#include "engine/ui/editor_surfaces/project_manager_visual_preview_model.h"

#include <gtest/gtest.h>

#include <array>
#include <string_view>

namespace {

using namespace duct::editor;

constexpr ProjectManagerVisualSummaryView kValidSummary{
    .statusEngineText = "Duct Engine 0.1.0-dev",
    .projectCountText = "4 projects indexed",
    .lastScanText = "Last scan: 14:32",
    .updateActionLabel = "Check for Updates",
    .templateCountText = "5 templates available",
    .newProjectEngineText = "Duct 0.1.0-dev",
    .customTemplateEngineText = "Duct 0.1+",
};

constexpr std::array<ProjectManagerVisualTagView, 1> kProjectTags{{
    ProjectManagerVisualTagView{.label = "3D", .tone = ProjectManagerVisualTagTone::Info},
}};

constexpr std::array<ProjectManagerVisualProjectView, 1> kProjects{{
    ProjectManagerVisualProjectView{
        .stableId = "preview.project.alpha",
        .name = "Alpha",
        .path = R"(D:\Projects\Alpha)",
        .meta = "Edited today",
        .status = "Ready",
        .statusTone = ProjectManagerVisualTagTone::Success,
        .tags = kProjectTags,
        .engineVersion = "Duct 0.1.0-dev",
        .created = "2026-07-01",
        .lastEdited = "Today, 14:32",
        .projectType = "3D",
    },
}};

constexpr std::array<ProjectManagerVisualTagView, 1> kTemplateTags{{
    ProjectManagerVisualTagView{.label = "Built-in", .tone = ProjectManagerVisualTagTone::Neutral},
}};
constexpr std::array<std::string_view, 1> kTemplateIncludes{{"Default Scene"}};
constexpr std::array<ProjectManagerVisualTemplateView, 1> kTemplates{{
    ProjectManagerVisualTemplateView{
        .stableId = "preview.template.empty-3d",
        .name = "Empty 3D",
        .category = "Core",
        .descriptionLine1 = "A clean starting point",
        .descriptionLine2 = "for a 3D project.",
        .engineVersion = "Duct 0.1+",
        .source = ProjectManagerVisualTemplateSource::BuiltIn,
        .tags = kTemplateTags,
        .includes = kTemplateIncludes,
    },
}};

[[nodiscard]] constexpr auto ValidContent() -> ProjectManagerVisualContentView {
    return ProjectManagerVisualContentView{
        .projects = kProjects,
        .templates = kTemplates,
        .summary = kValidSummary,
    };
}

} // namespace

TEST(ProjectManagerVisualPreviewModel, AcceptsBorrowedValidContent) {
    const auto content = ValidContent();

    ASSERT_TRUE(ValidateProjectManagerVisualContentView(content).IsOk());
    EXPECT_EQ(content.projects.data(), kProjects.data());
    EXPECT_EQ(content.projects.front().tags.data(), kProjectTags.data());
    EXPECT_EQ(content.templates.data(), kTemplates.data());
    EXPECT_EQ(content.templates.front().includes.data(), kTemplateIncludes.data());
}

TEST(ProjectManagerVisualPreviewModel, RejectsEmptyCollectionsAndRequiredText) {
    auto content = ValidContent();
    content.projects = {};
    EXPECT_TRUE(ValidateProjectManagerVisualContentView(content).IsErr());

    content = ValidContent();
    content.templates = {};
    EXPECT_TRUE(ValidateProjectManagerVisualContentView(content).IsErr());

    auto projects = kProjects;
    projects.front().name = {};
    content = ValidContent();
    content.projects = projects;
    EXPECT_TRUE(ValidateProjectManagerVisualContentView(content).IsErr());

    content = ValidContent();
    content.summary.projectCountText = {};
    EXPECT_TRUE(ValidateProjectManagerVisualContentView(content).IsErr());
}

TEST(ProjectManagerVisualPreviewModel, RejectsMissingOrDuplicateStableIds) {
    auto projects = std::array{kProjects.front(), kProjects.front()};
    auto content = ValidContent();
    content.projects = projects;
    EXPECT_TRUE(ValidateProjectManagerVisualContentView(content).IsErr());

    projects[1].stableId = {};
    content.projects = projects;
    EXPECT_TRUE(ValidateProjectManagerVisualContentView(content).IsErr());

    auto templates = std::array{kTemplates.front(), kTemplates.front()};
    content = ValidContent();
    content.templates = templates;
    EXPECT_TRUE(ValidateProjectManagerVisualContentView(content).IsErr());
}

TEST(ProjectManagerVisualPreviewModel, RejectsPresentationCapacityOverflow) {
    constexpr std::array<ProjectManagerVisualTagView, 5> tooManyProjectTags{};
    auto projects = kProjects;
    projects.front().tags = tooManyProjectTags;
    auto content = ValidContent();
    content.projects = projects;
    EXPECT_TRUE(ValidateProjectManagerVisualContentView(content).IsErr());

    constexpr std::array<ProjectManagerVisualTagView, 3> tooManyTemplateTags{};
    auto templates = kTemplates;
    templates.front().tags = tooManyTemplateTags;
    content = ValidContent();
    content.templates = templates;
    EXPECT_TRUE(ValidateProjectManagerVisualContentView(content).IsErr());

    constexpr std::array<std::string_view, 5> tooManyIncludes{};
    templates = kTemplates;
    templates.front().includes = tooManyIncludes;
    content.templates = templates;
    EXPECT_TRUE(ValidateProjectManagerVisualContentView(content).IsErr());
}

TEST(ProjectManagerVisualPreviewModel, RejectsEmptyNestedLabels) {
    constexpr std::array<ProjectManagerVisualTagView, 1> emptyTag{{}};
    auto projects = kProjects;
    projects.front().tags = emptyTag;
    auto content = ValidContent();
    content.projects = projects;
    EXPECT_TRUE(ValidateProjectManagerVisualContentView(content).IsErr());

    constexpr std::array<std::string_view, 1> emptyInclude{{{}}};
    auto templates = kTemplates;
    templates.front().includes = emptyInclude;
    content = ValidContent();
    content.templates = templates;
    EXPECT_TRUE(ValidateProjectManagerVisualContentView(content).IsErr());
}
