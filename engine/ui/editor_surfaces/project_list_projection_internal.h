#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/project_manager_surface_model.h"

#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

namespace duct::editor::project_manager {

struct ProjectListProjection {
    std::vector<std::size_t> visibleSourceIndices;
    int selectedSourceIndex = -1;
};

[[nodiscard]] auto ResolveProjectListProjection(std::span<const ProjectView> projects,
                                                std::string_view searchText, int sortPreset,
                                                int selectedSourceIndex)
    -> Result<ProjectListProjection>;

} // namespace duct::editor::project_manager
