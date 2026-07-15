#pragma once

#include "editor-app/app/manager/project_manager_controller.h"

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/project_manager_surface_model.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace duct::editor {

class ProjectManagerProductContent {
  public:
    [[nodiscard]] auto Rebuild(const ProjectManagerController& controller) -> Result<void>;
    [[nodiscard]] auto View() -> ProjectManagerContentView;
    void SetLastScanSummary(std::string summary);

  private:
    struct OwnedProject {
        std::string stableId;
        std::string name;
        std::string path;
        std::string searchText;
        std::string diagnostic;
        std::string meta;
        std::string status;
        ProjectManagerTagTone statusTone = ProjectManagerTagTone::Neutral;
        bool favorite = false;
        bool missingPath = false;
        std::uint64_t lastOpenedUnixSeconds = 0;
        std::string engineVersion;
        std::string created;
        std::string lastEdited;
        std::string projectType;
    };

    struct OwnedTemplate {
        std::string stableId;
        std::string name;
        std::string category;
        std::string descriptionLine1;
        std::string descriptionLine2;
        std::string engineVersion;
        ProjectManagerTemplateSource source = ProjectManagerTemplateSource::BuiltIn;
        std::vector<std::string> includes;
    };

    std::vector<OwnedProject> projects_;
    std::vector<OwnedTemplate> templates_;
    std::vector<ProjectManagerProjectView> projectViews_;
    std::vector<ProjectManagerTemplateView> templateViews_;
    std::vector<std::vector<std::string_view>> templateIncludeViews_;
    std::string statusEngineText_;
    std::string projectCountText_;
    std::string lastScanText_ = "Recent projects index";
    std::string updateActionLabel_;
    std::string templateCountText_;
    std::string newProjectEngineText_;
    std::string customTemplateEngineText_;
    ProjectManagerIndexState controllerIndexState_ = ProjectManagerIndexState::ReadyEmpty;
    std::array<std::string, 3> projectSortItems_{};
    std::array<const char*, 3> projectSortItemViews_{};
};

} // namespace duct::editor
