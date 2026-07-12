#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"

#include "editor-app/app/manager/project_manager/preview/project_manager_mock_data_source.h"

#include "engine/core/error/error_code.h"
#include "engine/core/identity/project_id.h"

namespace duct::editor {

auto MakeDefaultProjectManagerPreviewScenario(const ProjectManagerMockDataSource& source)
    -> Result<ProjectManagerPreviewScenario> {
    if (source.Index().entries.empty()) {
        return Result<ProjectManagerPreviewScenario>::Err(
            ErrorCode::InvalidData, "Project Manager preview scenario requires mock projects");
    }

    return Result<ProjectManagerPreviewScenario>::Ok(ProjectManagerPreviewScenario{
        .selectedProjectGuid = core::FormatGuid(source.Index().entries.front().projectId),
        .detailDrawerOpen = true,
    });
}

} // namespace duct::editor
