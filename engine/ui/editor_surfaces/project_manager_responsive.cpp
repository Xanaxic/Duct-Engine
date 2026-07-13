#include "project_manager_responsive.h"

#include "engine/core/error/error_code.h"

#include <cmath>

namespace duct::editor::ui {

auto ResolveProjectManagerResponsiveLayout(float width) -> Result<ProjectManagerResponsiveLayout> {
    if (!std::isfinite(width) || width < 760.0F) {
        return Result<ProjectManagerResponsiveLayout>::Err(
            ErrorCode::InvalidData, "Project Manager width must be at least 760 logical pixels",
            duct::ErrorSubsystem::Editor);
    }
    if (width >= 1160.0F) {
        return Result<ProjectManagerResponsiveLayout>::Ok(ProjectManagerResponsiveLayout{});
    }
    if (width >= 900.0F) {
        return Result<ProjectManagerResponsiveLayout>::Ok(ProjectManagerResponsiveLayout{
            .layoutClass = ProjectManagerResponsiveClass::Compact,
            .detailWidth = 300.0F,
            .thumbnailSize = 80.0F,
            .projectRowHeight = 112.0F,
            .twoRowToolbar = true,
            .showLowPriorityMeta = false,
        });
    }
    return Result<ProjectManagerResponsiveLayout>::Ok(ProjectManagerResponsiveLayout{
        .layoutClass = ProjectManagerResponsiveClass::Narrow,
        .detailWidth = 320.0F,
        .thumbnailSize = 80.0F,
        .projectRowHeight = 112.0F,
        .twoRowToolbar = true,
        .detailIsDrawer = true,
        .showLowPriorityMeta = false,
    });
}

} // namespace duct::editor::ui
