#pragma once

// Internal action-intent decision seam for ProjectManagerSurface implementation
// and unit tests. Product adapters and labs must go through
// DrawProjectManagerSurface instead of including this header directly.

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/project_manager_surface_model.h"

#include <cstddef>
#include <string_view>

namespace duct::editor::ui::detail {

struct ProjectManagerActionColumnInput {
    bool newProjectClicked = false;
    bool importProjectClicked = false;
    bool scanFolderClicked = false;
    bool openPathClicked = false;
    bool editSelectedClicked = false;
    bool revealSelectedClicked = false;
    bool refreshSelectedClicked = false;
    bool toggleFavoriteClicked = false;
    bool removeSelectedClicked = false;
    bool resetIndexClicked = false;
};

struct ProjectManagerRowInput {
    bool rowClicked = false;
    bool favoriteClicked = false;
    bool rowDoubleClicked = false;
};

struct ProjectManagerModalInput {
    bool browseClicked = false;
    bool confirmClicked = false;
    bool cancelClicked = false;
};

void AppendProjectManagerAction(ProjectManagerSurfaceResult& result, ProjectManagerActionKind kind,
                                std::string_view stableId = {}, std::string_view text = {});

void AppendSearchChangedAction(bool edited, const char* buffer, std::size_t bufferSize,
                               ProjectManagerSurfaceResult& result);

[[nodiscard]] auto ValidateProjectRowIdentity(const ProjectManagerRowView& row) -> Result<void>;

[[nodiscard]] auto ValidateProjectManagerSurfaceModel(const ProjectManagerSurfaceViewModel& model)
    -> Result<void>;

[[nodiscard]] auto AppendProjectRowActions(const ProjectManagerRowView& row,
                                           const ProjectManagerRowInput& input,
                                           ProjectManagerSurfaceResult& result) -> Result<void>;

[[nodiscard]] auto AppendActionColumnActions(const ProjectManagerSurfaceViewModel& model,
                                             const ProjectManagerActionColumnInput& input,
                                             ProjectManagerSurfaceResult& result) -> Result<void>;

void AppendModalActions(ProjectManagerDialogKind kind, const ProjectManagerModalInput& input,
                        ProjectManagerSurfaceResult& result);

} // namespace duct::editor::ui::detail
