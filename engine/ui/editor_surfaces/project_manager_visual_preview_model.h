#pragma once

#include "engine/core/error/result.h"

#include <cstdint>
#include <span>
#include <string_view>

namespace duct::editor {

enum class ProjectManagerVisualTagTone : std::uint8_t {
    Neutral,
    Info,
    Success,
    Warning,
    Error,
};

enum class ProjectManagerVisualTemplateSource : std::uint8_t {
    BuiltIn,
    Custom,
};

struct ProjectManagerVisualTagView {
    std::string_view label{};
    ProjectManagerVisualTagTone tone = ProjectManagerVisualTagTone::Neutral;
};

struct ProjectManagerVisualProjectView {
    std::string_view stableId{};
    std::string_view name{};
    std::string_view path{};
    std::string_view meta{};
    std::string_view status{};
    ProjectManagerVisualTagTone statusTone = ProjectManagerVisualTagTone::Neutral;
    bool favorite = false;
    bool missingPath = false;
    std::span<const ProjectManagerVisualTagView> tags{};
    std::string_view engineVersion{};
    std::string_view created{};
    std::string_view lastEdited{};
    std::string_view projectType{};
};

struct ProjectManagerVisualTemplateView {
    std::string_view stableId{};
    std::string_view name{};
    std::string_view category{};
    std::string_view descriptionLine1{};
    std::string_view descriptionLine2{};
    std::string_view engineVersion{};
    ProjectManagerVisualTemplateSource source = ProjectManagerVisualTemplateSource::BuiltIn;
    std::span<const ProjectManagerVisualTagView> tags{};
    std::span<const std::string_view> includes{};
};

struct ProjectManagerVisualSummaryView {
    std::string_view statusEngineText{};
    std::string_view projectCountText{};
    std::string_view lastScanText{};
    std::string_view updateActionLabel{};
    std::string_view templateCountText{};
    std::string_view newProjectEngineText{};
    std::string_view customTemplateEngineText{};
};

// All text and nested spans are borrowed for one draw call. Any text projected to an existing
// DGUI const-char select API must be backed by NUL-terminated catalog storage.
struct ProjectManagerVisualContentView {
    std::span<const ProjectManagerVisualProjectView> projects{};
    std::span<const ProjectManagerVisualTemplateView> templates{};
    ProjectManagerVisualSummaryView summary{};
};

[[nodiscard]] auto
ValidateProjectManagerVisualContentView(const ProjectManagerVisualContentView& content)
    -> Result<void>;

} // namespace duct::editor
