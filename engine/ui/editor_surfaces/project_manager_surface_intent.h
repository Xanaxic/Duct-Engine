#pragma once

#include "engine/ui/ui_runtime/ui_user_scale.h"

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace duct::editor {

struct ProjectManagerRequestImportProject {
    constexpr auto operator==(const ProjectManagerRequestImportProject&) const noexcept
        -> bool = default;
};

struct ProjectManagerRequestScanFolder {
    constexpr auto operator==(const ProjectManagerRequestScanFolder&) const noexcept
        -> bool = default;
};

struct ProjectManagerRequestCancelScan {
    constexpr auto operator==(const ProjectManagerRequestCancelScan&) const noexcept
        -> bool = default;
};

struct ProjectManagerRequestResetRecentIndex {
    constexpr auto operator==(const ProjectManagerRequestResetRecentIndex&) const noexcept
        -> bool = default;
};

struct ProjectManagerDismissOperationFeedback {
    constexpr auto operator==(const ProjectManagerDismissOperationFeedback&) const noexcept
        -> bool = default;
};

struct ProjectManagerOpenProject {
    std::string projectId;

    auto operator==(const ProjectManagerOpenProject&) const -> bool = default;
};

struct ProjectManagerOpenProjectFolder {
    std::string projectId;

    auto operator==(const ProjectManagerOpenProjectFolder&) const -> bool = default;
};

struct ProjectManagerRequestDuplicateProject {
    std::string projectId;

    auto operator==(const ProjectManagerRequestDuplicateProject&) const -> bool = default;
};

struct ProjectManagerRequestRenameProject {
    std::string projectId;

    auto operator==(const ProjectManagerRequestRenameProject&) const -> bool = default;
};

struct ProjectManagerOpenTemplateFolder {
    std::string templateId;

    auto operator==(const ProjectManagerOpenTemplateFolder&) const -> bool = default;
};

struct ProjectManagerCheckForUpdates {
    constexpr auto operator==(const ProjectManagerCheckForUpdates&) const noexcept
        -> bool = default;
};

struct ProjectManagerSelectUiScale {
    ui_runtime::UiUserScale scale = ui_runtime::UiUserScale::Percent100;

    constexpr auto operator==(const ProjectManagerSelectUiScale&) const noexcept -> bool = default;
};

enum class ProjectManagerBrowseTarget : std::uint8_t {
    DefaultLocation,
    NewProjectLocation,
};

struct ProjectManagerBrowseProjectLocation {
    ProjectManagerBrowseTarget target = ProjectManagerBrowseTarget::DefaultLocation;

    constexpr auto operator==(const ProjectManagerBrowseProjectLocation&) const noexcept
        -> bool = default;
};

struct ProjectManagerCreateProject {
    std::string templateId;
    std::string projectName;
    // Owned UTF-8 edit text; the app-private product session decodes it to a native path.
    std::string parentLocation;

    auto operator==(const ProjectManagerCreateProject&) const -> bool = default;
};

struct ProjectManagerSaveProjectAsTemplate {
    std::string sourceProjectId;
    std::string name;
    std::string description;
    bool includeContent = false;
    bool includeConfig = false;
    bool includeDefaultScene = false;

    auto operator==(const ProjectManagerSaveProjectAsTemplate&) const -> bool = default;
};

struct ProjectManagerRemoveProject {
    std::string projectId;

    auto operator==(const ProjectManagerRemoveProject&) const -> bool = default;
};

struct ProjectManagerDeleteTemplate {
    std::string templateId;

    auto operator==(const ProjectManagerDeleteTemplate&) const -> bool = default;
};

using ProjectManagerExternalIntent =
    std::variant<ProjectManagerRequestImportProject, ProjectManagerRequestScanFolder,
                 ProjectManagerRequestCancelScan, ProjectManagerRequestResetRecentIndex,
                 ProjectManagerDismissOperationFeedback, ProjectManagerOpenProject,
                 ProjectManagerOpenProjectFolder, ProjectManagerRequestDuplicateProject,
                 ProjectManagerRequestRenameProject, ProjectManagerOpenTemplateFolder,
                 ProjectManagerCheckForUpdates, ProjectManagerBrowseProjectLocation,
                 ProjectManagerCreateProject, ProjectManagerSaveProjectAsTemplate,
                 ProjectManagerRemoveProject, ProjectManagerDeleteTemplate,
                 ProjectManagerSelectUiScale>;

struct ProjectManagerSurfaceResult {
    std::vector<ProjectManagerExternalIntent> intents;
};

} // namespace duct::editor
