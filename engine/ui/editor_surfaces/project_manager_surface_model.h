#pragma once

#include "engine/core/error/result.h"

#include <cstdint>
#include <span>
#include <string_view>

namespace duct::editor {

enum class ProjectManagerTagTone : std::uint8_t {
    Neutral,
    Info,
    Success,
    Warning,
    Error,
};

enum class ProjectManagerTemplateSource : std::uint8_t {
    BuiltIn,
    Custom,
};

struct ProjectManagerTagView {
    std::string_view label{};
    ProjectManagerTagTone tone = ProjectManagerTagTone::Neutral;
};

struct ProjectManagerProjectView {
    std::string_view stableId{};
    std::string_view name{};
    std::string_view path{};
    std::string_view searchText{};
    std::string_view diagnostic{};
    std::string_view meta{};
    std::string_view status{};
    ProjectManagerTagTone statusTone = ProjectManagerTagTone::Neutral;
    bool favorite = false;
    bool missingPath = false;
    std::span<const ProjectManagerTagView> tags{};
    std::string_view engineVersion{};
    std::string_view created{};
    std::string_view lastEdited{};
    std::string_view projectType{};
};

struct ProjectManagerTemplateView {
    std::string_view stableId{};
    std::string_view name{};
    std::string_view category{};
    std::string_view descriptionLine1{};
    std::string_view descriptionLine2{};
    std::string_view engineVersion{};
    ProjectManagerTemplateSource source = ProjectManagerTemplateSource::BuiltIn;
    std::span<const ProjectManagerTagView> tags{};
    std::span<const std::string_view> includes{};
};

struct ProjectManagerSummaryView {
    std::string_view statusEngineText{};
    std::string_view projectCountText{};
    std::string_view lastScanText{};
    std::string_view updateActionLabel{};
    std::string_view templateCountText{};
    std::string_view newProjectEngineText{};
    std::string_view customTemplateEngineText{};
};

enum class ProjectManagerRecoveryAction : std::uint8_t {
    None,
    ResetRecentProjects,
};

struct ProjectManagerOperationFeedbackView {
    std::string_view title{};
    std::string_view summary{};
    std::string_view detail{};
    ProjectManagerRecoveryAction recovery = ProjectManagerRecoveryAction::None;
};

struct ProjectManagerCapabilityView {
    bool newProject = true;
    bool importProject = true;
    bool scanFolder = true;
    bool openProject = true;
    bool openProjectFolder = true;
    bool duplicateProject = true;
    bool renameProject = true;
    bool saveProjectAsTemplate = true;
    bool removeProject = true;
    bool createProject = true;
    bool openTemplateFolder = true;
    bool deleteTemplate = true;
    bool checkForUpdates = true;
};

// All text and nested spans are borrowed for one draw call. Any text projected to an existing
// DGUI const-char select API must be backed by NUL-terminated catalog storage.
struct ProjectManagerContentView {
    std::span<const ProjectManagerProjectView> projects{};
    std::span<const ProjectManagerTemplateView> templates{};
    std::span<const char* const> projectSortItems{};
    ProjectManagerSummaryView summary{};
    ProjectManagerCapabilityView capabilities{};
    bool scanInProgress = false;
};

[[nodiscard]] auto ValidateProjectManagerContentView(const ProjectManagerContentView& content)
    -> Result<void>;

} // namespace duct::editor
