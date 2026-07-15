#pragma once

#include "editor-app/app/manager/project_manager/product/project_manager_product_content.h"
#include "editor-app/app/manager/project_manager_controller.h"

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/project_manager_surface_intent.h"

#include <filesystem>
#include <optional>
#include <string>

namespace duct::editor {

class ProjectManagerProductSession {
  public:
    [[nodiscard]] static auto Create(std::filesystem::path indexPath)
        -> Result<ProjectManagerProductSession>;

    [[nodiscard]] auto ContentView() -> ProjectManagerContentView;
    [[nodiscard]] auto OperationFeedbackView() const
        -> std::optional<ProjectManagerOperationFeedbackView>;
    [[nodiscard]] auto IndexState() const noexcept -> ProjectManagerIndexState;
    void RecordUnavailable(ProjectManagerExternalIntent intent);

  private:
    ProjectManagerController controller_{};
    ProjectManagerProductContent content_{};
    std::optional<ProjectManagerExternalIntent> lastUnavailableIntent_{};
    std::string feedbackTitle_;
    std::string feedbackSummary_;
    std::string feedbackDetail_;
    ProjectManagerRecoveryAction feedbackRecovery_ = ProjectManagerRecoveryAction::None;
};

} // namespace duct::editor
