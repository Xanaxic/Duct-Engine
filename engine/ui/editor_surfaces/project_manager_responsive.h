#pragma once

#include "engine/core/error/result.h"

#include <cstdint>

namespace duct::editor::ui {

enum class ProjectManagerResponsiveClass : std::uint8_t {
    Narrow,
    Compact,
    Wide,
};

struct ProjectManagerResponsiveLayout {
    ProjectManagerResponsiveClass layoutClass = ProjectManagerResponsiveClass::Wide;
    float detailWidth = 300.0F;
    float thumbnailSize = 112.0F;
    float projectRowHeight = 136.0F;
    bool twoRowToolbar = false;
    bool detailIsDrawer = false;
    bool showLowPriorityMeta = true;
};

[[nodiscard]] auto ResolveProjectManagerResponsiveLayout(float width)
    -> Result<ProjectManagerResponsiveLayout>;

} // namespace duct::editor::ui
