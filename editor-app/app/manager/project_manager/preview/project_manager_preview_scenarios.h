#pragma once

#include "engine/core/error/result.h"

#include <string>

namespace duct::editor {

class ProjectManagerMockDataSource;

struct ProjectManagerPreviewScenario {
    std::string selectedProjectGuid;
    std::string searchText{};
    bool detailDrawerOpen = true;
};

[[nodiscard]] auto
MakeDefaultProjectManagerPreviewScenario(const ProjectManagerMockDataSource& source)
    -> Result<ProjectManagerPreviewScenario>;

} // namespace duct::editor
