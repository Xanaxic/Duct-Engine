#include "project_manager_product_content.h"

#include "engine/core/core.h"
#include "engine/core/identity/project_id.h"

#include <algorithm>
#include <ctime>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto FormatUtcTimestamp(std::uint64_t unixSeconds) -> std::string {
    if (unixSeconds == 0 ||
        unixSeconds > static_cast<std::uint64_t>(std::numeric_limits<std::time_t>::max())) {
        return "Never opened";
    }

    const auto time = static_cast<std::time_t>(unixSeconds);
    std::tm utc{};
#if defined(DUCT_PLATFORM_WINDOWS)
    if (gmtime_s(&utc, &time) != 0) {
        return "Unavailable";
    }
#else
    if (gmtime_r(&time, &utc) == nullptr) {
        return "Unavailable";
    }
#endif

    std::ostringstream text;
    text << std::put_time(&utc, "%Y-%m-%d %H:%M UTC");
    return text.str();
}

[[nodiscard]] auto StatusLabel(editor_project::EditorProjectIndexEntryState state) -> std::string {
    switch (state) {
    case editor_project::EditorProjectIndexEntryState::Valid:
        return {};
    case editor_project::EditorProjectIndexEntryState::Missing:
        return "Missing";
    case editor_project::EditorProjectIndexEntryState::Corrupt:
        return "Corrupt";
    }
    return "Unavailable";
}

[[nodiscard]] auto StatusTone(editor_project::EditorProjectIndexEntryState state) noexcept
    -> ProjectManagerTagTone {
    switch (state) {
    case editor_project::EditorProjectIndexEntryState::Valid:
        return ProjectManagerTagTone::Neutral;
    case editor_project::EditorProjectIndexEntryState::Missing:
        return ProjectManagerTagTone::Warning;
    case editor_project::EditorProjectIndexEntryState::Corrupt:
        return ProjectManagerTagTone::Error;
    }
    return ProjectManagerTagTone::Error;
}

} // namespace

auto ProjectManagerProductContent::Rebuild(const ProjectManagerController& controller)
    -> Result<void> {
    controllerIndexState_ = controller.IndexState();
    projects_.clear();
    projects_.reserve(controller.Index().entries.size());
    for (const auto& entry : controller.Index().entries) {
        const auto lastOpened = FormatUtcTimestamp(entry.lastOpenedUnixSeconds);
        std::string meta = entry.engineVersion;
        if (!meta.empty()) {
            meta += "   |   ";
        }
        meta += "Last opened ";
        meta += lastOpened;

        projects_.push_back(OwnedProject{
            .stableId = core::FormatGuid(entry.projectId),
            .name = entry.displayName,
            .path = entry.projectRootPath.lexically_normal().string(),
            .searchText = entry.projectFilePath.lexically_normal().string(),
            .diagnostic = entry.diagnostic,
            .meta = std::move(meta),
            .status = StatusLabel(entry.state),
            .statusTone = StatusTone(entry.state),
            .favorite = entry.favorite,
            .missingPath = entry.state == editor_project::EditorProjectIndexEntryState::Missing,
            .lastOpenedUnixSeconds = entry.lastOpenedUnixSeconds,
            .engineVersion = entry.engineVersion.empty() ? "—" : entry.engineVersion,
            .created = "—",
            .lastEdited = "—",
            .projectType = "—",
        });
    }

    std::sort(projects_.begin(), projects_.end(),
              [](const OwnedProject& left, const OwnedProject& right) {
                  if (left.favorite != right.favorite) {
                      return left.favorite;
                  }
                  if (left.lastOpenedUnixSeconds != right.lastOpenedUnixSeconds) {
                      return left.lastOpenedUnixSeconds > right.lastOpenedUnixSeconds;
                  }
                  return left.stableId < right.stableId;
              });

    templates_.clear();
    templates_.push_back(OwnedTemplate{
        .stableId = "empty-project",
        .name = "Empty Project",
        .category = "Built-in",
        .descriptionLine1 = "A clean Duct project with the default scene.",
        .descriptionLine2 = "Start with the engine project foundation only.",
        .engineVersion = core::VersionString(),
        .source = ProjectManagerTemplateSource::BuiltIn,
        .includes = {"Project manifest", "Default scene", "Content and Config folders"},
    });

    statusEngineText_ = "Duct ";
    statusEngineText_ += core::VersionString();
    projectCountText_ =
        std::to_string(projects_.size()) + (projects_.size() == 1 ? " project" : " projects");
    lastScanText_ = "Recent projects index";
    updateActionLabel_ = "Check for Updates";
    templateCountText_ = "1 built-in template";
    newProjectEngineText_ = statusEngineText_;
    customTemplateEngineText_ = statusEngineText_;
    projectSortItems_ = {"Recently Opened", "Name", "Path"};
    return Result<void>::Ok();
}

auto ProjectManagerProductContent::View() -> ProjectManagerContentView {
    for (std::size_t index = 0; index < projectSortItems_.size(); ++index) {
        projectSortItemViews_[index] = projectSortItems_[index].c_str();
    }
    projectViews_.clear();
    projectViews_.reserve(projects_.size());
    for (const auto& project : projects_) {
        projectViews_.push_back(ProjectManagerProjectView{
            .stableId = project.stableId,
            .name = project.name,
            .path = project.path,
            .searchText = project.searchText,
            .diagnostic = project.diagnostic,
            .meta = project.meta,
            .status = project.status,
            .statusTone = project.statusTone,
            .favorite = project.favorite,
            .missingPath = project.missingPath,
            .engineVersion = project.engineVersion,
            .created = project.created,
            .lastEdited = project.lastEdited,
            .projectType = project.projectType,
        });
    }

    templateViews_.clear();
    templateIncludeViews_.clear();
    templateViews_.reserve(templates_.size());
    templateIncludeViews_.reserve(templates_.size());
    for (const auto& item : templates_) {
        auto& includes = templateIncludeViews_.emplace_back();
        includes.reserve(item.includes.size());
        for (const auto& include : item.includes) {
            includes.push_back(include);
        }
        templateViews_.push_back(ProjectManagerTemplateView{
            .stableId = item.stableId,
            .name = item.name,
            .category = item.category,
            .descriptionLine1 = item.descriptionLine1,
            .descriptionLine2 = item.descriptionLine2,
            .engineVersion = item.engineVersion,
            .source = item.source,
            .includes = includes,
        });
    }

    return ProjectManagerContentView{
        .projects = projectViews_,
        .templates = templateViews_,
        .projectSortItems = projectSortItemViews_,
        .summary =
            ProjectManagerSummaryView{
                .statusEngineText = statusEngineText_,
                .projectCountText = projectCountText_,
                .lastScanText = lastScanText_,
                .updateActionLabel = updateActionLabel_,
                .templateCountText = templateCountText_,
                .newProjectEngineText = newProjectEngineText_,
                .customTemplateEngineText = customTemplateEngineText_,
            },
        .capabilities =
            ProjectManagerCapabilityView{
                .newProject = controllerIndexState_ != ProjectManagerIndexState::IndexError,
                .importProject = controllerIndexState_ != ProjectManagerIndexState::IndexError,
                .scanFolder = controllerIndexState_ != ProjectManagerIndexState::IndexError,
                .openProject = controllerIndexState_ != ProjectManagerIndexState::IndexError,
                .openProjectFolder = true,
                .duplicateProject = false,
                .renameProject = false,
                .saveProjectAsTemplate = false,
                .removeProject = controllerIndexState_ != ProjectManagerIndexState::IndexError,
                .createProject = controllerIndexState_ != ProjectManagerIndexState::IndexError,
                .openTemplateFolder = false,
                .deleteTemplate = false,
                .checkForUpdates = false,
            },
    };
}

} // namespace duct::editor
