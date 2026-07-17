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

enum class ProjectManagerDraftFieldState : std::uint8_t {
    Missing,
    Invalid,
    Valid,
};

// App-projected validation for the exact create-project draft snapshot named below.
// The surface may compare the snapshot with its live input, but must not derive
// filesystem validity or assemble a native path itself.
struct ProjectManagerCreateDraftView {
    std::string_view sourceProjectName{};
    std::string_view sourceParentLocation{};
    ProjectManagerDraftFieldState projectNameState = ProjectManagerDraftFieldState::Missing;
    ProjectManagerDraftFieldState parentLocationState = ProjectManagerDraftFieldState::Missing;
    std::string_view displayPath{};
    bool canCreate = false;
};

struct ProjectManagerCapabilityView {
    bool newProject = false;
    bool importProject = false;
    bool scanFolder = false;
    bool openProject = false;
    bool openProjectFolder = false;
    bool duplicateProject = false;
    bool renameProject = false;
    bool saveProjectAsTemplate = false;
    bool removeProject = false;
    bool createProject = false;
    bool openTemplateFolder = false;
    bool deleteTemplate = false;
    bool checkForUpdates = false;
};

// All text and nested spans are borrowed for one draw call. Any text projected to an existing
// DGUI const-char select API must be backed by NUL-terminated catalog storage.
struct ProjectManagerContentView {
    std::span<const ProjectManagerProjectView> projects{};
    std::span<const ProjectManagerTemplateView> templates{};
    std::span<const char* const> projectSortItems{};
    ProjectManagerSummaryView summary{};
    ProjectManagerCapabilityView capabilities{};
    ProjectManagerCreateDraftView createDraft{};
    bool scanInProgress = false;
};

[[nodiscard]] auto IsProjectManagerCreateDraftReady(const ProjectManagerCreateDraftView& draft,
                                                    std::string_view currentProjectName,
                                                    std::string_view currentParentLocation) noexcept
    -> bool;

[[nodiscard]] auto ValidateProjectManagerContentView(const ProjectManagerContentView& content)
    -> Result<void>;

} // namespace duct::editor
