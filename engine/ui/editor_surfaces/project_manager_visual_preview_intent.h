#pragma once

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace duct::editor {

struct ProjectManagerVisualRequestImportProject {
    constexpr auto operator==(const ProjectManagerVisualRequestImportProject&) const noexcept
        -> bool = default;
};

struct ProjectManagerVisualRequestScanFolder {
    constexpr auto operator==(const ProjectManagerVisualRequestScanFolder&) const noexcept
        -> bool = default;
};

struct ProjectManagerVisualOpenProject {
    std::string projectId;

    auto operator==(const ProjectManagerVisualOpenProject&) const -> bool = default;
};

struct ProjectManagerVisualOpenProjectFolder {
    std::string projectId;

    auto operator==(const ProjectManagerVisualOpenProjectFolder&) const -> bool = default;
};

struct ProjectManagerVisualRequestDuplicateProject {
    std::string projectId;

    auto operator==(const ProjectManagerVisualRequestDuplicateProject&) const -> bool = default;
};

struct ProjectManagerVisualRequestRenameProject {
    std::string projectId;

    auto operator==(const ProjectManagerVisualRequestRenameProject&) const -> bool = default;
};

struct ProjectManagerVisualOpenTemplateFolder {
    std::string templateId;

    auto operator==(const ProjectManagerVisualOpenTemplateFolder&) const -> bool = default;
};

struct ProjectManagerVisualCheckForUpdates {
    constexpr auto operator==(const ProjectManagerVisualCheckForUpdates&) const noexcept
        -> bool = default;
};

enum class ProjectManagerVisualBrowseTarget : std::uint8_t {
    DefaultLocation,
    NewProjectLocation,
};

struct ProjectManagerVisualBrowseProjectLocation {
    ProjectManagerVisualBrowseTarget target = ProjectManagerVisualBrowseTarget::DefaultLocation;

    constexpr auto operator==(const ProjectManagerVisualBrowseProjectLocation&) const noexcept
        -> bool = default;
};

struct ProjectManagerVisualCreateProject {
    std::string templateId;
    std::string projectName;
    std::string parentLocation;

    auto operator==(const ProjectManagerVisualCreateProject&) const -> bool = default;
};

struct ProjectManagerVisualSaveProjectAsTemplate {
    std::string sourceProjectId;
    std::string name;
    std::string description;
    bool includeContent = false;
    bool includeConfig = false;
    bool includeDefaultScene = false;

    auto operator==(const ProjectManagerVisualSaveProjectAsTemplate&) const -> bool = default;
};

struct ProjectManagerVisualRemoveProject {
    std::string projectId;

    auto operator==(const ProjectManagerVisualRemoveProject&) const -> bool = default;
};

struct ProjectManagerVisualDeleteTemplate {
    std::string templateId;

    auto operator==(const ProjectManagerVisualDeleteTemplate&) const -> bool = default;
};

using ProjectManagerVisualExternalIntent =
    std::variant<ProjectManagerVisualRequestImportProject, ProjectManagerVisualRequestScanFolder,
                 ProjectManagerVisualOpenProject, ProjectManagerVisualOpenProjectFolder,
                 ProjectManagerVisualRequestDuplicateProject,
                 ProjectManagerVisualRequestRenameProject, ProjectManagerVisualOpenTemplateFolder,
                 ProjectManagerVisualCheckForUpdates, ProjectManagerVisualBrowseProjectLocation,
                 ProjectManagerVisualCreateProject, ProjectManagerVisualSaveProjectAsTemplate,
                 ProjectManagerVisualRemoveProject, ProjectManagerVisualDeleteTemplate>;

struct ProjectManagerVisualSurfaceResult {
    std::vector<ProjectManagerVisualExternalIntent> intents;
};

} // namespace duct::editor
