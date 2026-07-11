#pragma once

#include "engine/ui/dgui/dgui_context.h"

#include "engine/core/error/result.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

namespace duct::editor_widgets {

enum class DuctShellBarKind {
    Caption,
    Toolbar,
    Status,
};

struct DuctShellBarDesc {
    const char* stableLabel = nullptr;
    DuctShellBarKind kind = DuctShellBarKind::Toolbar;
    float width = 0.0F;
    float height = 0.0F;
};

struct DuctShellBarMetricsDesc {
    DuctShellBarKind kind = DuctShellBarKind::Toolbar;
    float height = 0.0F;
};

struct DuctShellBarMetrics {
    float height = 0.0F;
    float contentPadding = 0.0F;
};

struct DuctShellBarResult {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
    float contentX = 0.0F;
    float contentY = 0.0F;
    float contentWidth = 0.0F;
    float contentHeight = 0.0F;
    float contentPadding = 0.0F;
};

[[nodiscard]] auto DuctShellBarMetricsFor(const dgui::DguiContext& context,
                                          const DuctShellBarMetricsDesc& desc)
    -> Result<DuctShellBarMetrics>;

[[nodiscard]] auto DuctShellBar(const dgui::DguiContext& context, const DuctShellBarDesc& desc)
    -> Result<DuctShellBarResult>;

} // namespace duct::editor_widgets
