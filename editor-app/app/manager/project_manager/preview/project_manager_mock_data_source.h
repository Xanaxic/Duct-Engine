#pragma once

#include "editor-app/app/manager/project_manager_controller.h"

namespace duct::editor {

// Dev-preview data belongs to the application layer. It deliberately has no
// filesystem or native-dialog behavior: --pm-visual-preview exercises the
// production surface with deterministic data, never a second renderer.
class ProjectManagerMockDataSource final {
  public:
    [[nodiscard]] static auto CreateDefault() -> ProjectManagerMockDataSource;

    [[nodiscard]] auto IndexState() const noexcept -> ProjectManagerIndexState;
    [[nodiscard]] auto Index() const noexcept -> const editor_project::EditorProjectIndex&;
    [[nodiscard]] auto LastError() const noexcept -> const std::string&;

    [[nodiscard]] auto ToggleFavorite(core::ProjectId projectId) -> Result<void>;
    [[nodiscard]] auto RemoveRecent(core::ProjectId projectId) -> Result<void>;
    void Reset();

  private:
    editor_project::EditorProjectIndex initialIndex_{};
    editor_project::EditorProjectIndex index_{};
    std::string lastError_;
};

} // namespace duct::editor
