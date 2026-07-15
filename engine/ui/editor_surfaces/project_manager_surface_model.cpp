#include "engine/ui/editor_surfaces/project_manager_surface_model.h"

#include "engine/core/error/error.h"

#include <cstddef>

namespace duct::editor {
namespace {

constexpr std::size_t kProjectTagCapacity = 4;
constexpr std::size_t kTemplateTagCapacity = 2;
constexpr std::size_t kTemplateIncludeCapacity = 4;

[[nodiscard]] auto InvalidContent(const char* message) -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidData, message, ErrorSubsystem::Editor);
}

[[nodiscard]] auto HasRequiredProjectText(const ProjectManagerProjectView& project) -> bool {
    return !project.stableId.empty() && !project.name.empty() && !project.path.empty() &&
           !project.meta.empty() && !project.engineVersion.empty() && !project.created.empty() &&
           !project.lastEdited.empty() && !project.projectType.empty();
}

[[nodiscard]] auto HasRequiredTemplateText(const ProjectManagerTemplateView& item) -> bool {
    return !item.stableId.empty() && !item.name.empty() && !item.category.empty() &&
           !item.descriptionLine1.empty() && !item.descriptionLine2.empty() &&
           !item.engineVersion.empty();
}

[[nodiscard]] auto HasRequiredSummaryText(const ProjectManagerSummaryView& summary) -> bool {
    return !summary.statusEngineText.empty() && !summary.projectCountText.empty() &&
           !summary.lastScanText.empty() && !summary.updateActionLabel.empty() &&
           !summary.templateCountText.empty() && !summary.newProjectEngineText.empty() &&
           !summary.customTemplateEngineText.empty();
}

template <typename View>
[[nodiscard]] auto HasDuplicateStableId(std::span<const View> views, std::size_t index) -> bool {
    for (std::size_t previous = 0; previous < index; ++previous) {
        if (views[previous].stableId == views[index].stableId) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto HasEmptyTag(std::span<const ProjectManagerTagView> tags) -> bool {
    for (const auto& tag : tags) {
        if (tag.label.empty()) {
            return true;
        }
    }
    return false;
}

} // namespace

auto ValidateProjectManagerContentView(const ProjectManagerContentView& content) -> Result<void> {
    if (content.templates.empty()) {
        return InvalidContent("ProjectManager surface content requires templates collection");
    }
    if (!content.projectSortItems.empty()) {
        if (content.projectSortItems.size() != 3) {
            return InvalidContent(
                "ProjectManager surface sort catalog requires exactly three labels");
        }
        for (const char* label : content.projectSortItems) {
            if (label == nullptr || label[0] == '\0') {
                return InvalidContent(
                    "ProjectManager surface sort catalog requires non-empty labels");
            }
        }
    }
    if (!HasRequiredSummaryText(content.summary)) {
        return InvalidContent("ProjectManager surface content requires all summary text");
    }

    for (std::size_t index = 0; index < content.projects.size(); ++index) {
        const auto& project = content.projects[index];
        if (!HasRequiredProjectText(project)) {
            return InvalidContent("ProjectManager surface project requires all presentation text");
        }
        if (HasDuplicateStableId(content.projects, index)) {
            return InvalidContent("ProjectManager surface project stableId values must be unique");
        }
        if (project.tags.size() > kProjectTagCapacity || HasEmptyTag(project.tags)) {
            return InvalidContent(
                "ProjectManager surface project tags exceed presentation contract");
        }
    }

    for (std::size_t index = 0; index < content.templates.size(); ++index) {
        const auto& item = content.templates[index];
        if (!HasRequiredTemplateText(item)) {
            return InvalidContent("ProjectManager surface template requires all presentation text");
        }
        if (HasDuplicateStableId(content.templates, index)) {
            return InvalidContent("ProjectManager surface template stableId values must be unique");
        }
        if (item.tags.size() > kTemplateTagCapacity || HasEmptyTag(item.tags)) {
            return InvalidContent(
                "ProjectManager surface template tags exceed presentation contract");
        }
        if (item.includes.size() > kTemplateIncludeCapacity) {
            return InvalidContent(
                "ProjectManager surface template includes exceed presentation contract");
        }
        for (const auto include : item.includes) {
            if (include.empty()) {
                return InvalidContent(
                    "ProjectManager surface template includes require non-empty labels");
            }
        }
    }

    return Result<void>::Ok();
}

} // namespace duct::editor
