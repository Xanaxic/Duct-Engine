#pragma once

#include "engine/core/error/result.h"

#include <cstdint>

namespace duct::editor::project_manager {

enum class ResponsiveClass : std::uint8_t {
    Narrow,
    Compact,
    Wide,
};

struct ResponsiveLayout {
    ResponsiveClass layoutClass = ResponsiveClass::Wide;
    float detailWidth = 300.0F;
    float thumbnailSize = 112.0F;
    float projectRowHeight = 136.0F;
    bool twoRowToolbar = false;
    bool detailIsDrawer = false;
    bool showLowPriorityMeta = true;
};

[[nodiscard]] auto ResolveResponsiveLayout(float width) -> Result<ResponsiveLayout>;

} // namespace duct::editor::project_manager
