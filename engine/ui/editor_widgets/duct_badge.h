#pragma once

#include "engine/ui/dgui/dgui_context.h"

#include "engine/core/error/result.h"
namespace duct::editor_widgets {

enum class DuctBadgeKind {
    Tech,
    Info,
    Warning,
    Error,
    Neutral,
};

struct DuctBadgeDesc {
    const char* label = nullptr;
    DuctBadgeKind kind = DuctBadgeKind::Neutral;
};

[[nodiscard]] auto DuctBadge(const dgui::DguiContext& context, const DuctBadgeDesc& desc)
    -> Result<void>;

} // namespace duct::editor_widgets
