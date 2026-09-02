#pragma once

#include "engine/ui/dgui/dgui_canvas.h"

#include <imgui.h>
#include <string_view>

namespace duct::dgui::detail {

struct DguiCanvasAccess final {
    [[nodiscard]] static auto ValidateBoundTarget(const DguiCanvas& canvas,
                                                  std::string_view operation) -> Result<void> {
        return canvas.ValidateActiveCanvas(operation);
    }

    [[nodiscard]] static auto BoundDrawList(const DguiCanvas& canvas) noexcept -> ImDrawList* {
        return static_cast<ImDrawList*>(canvas.nativeDrawList_);
    }
};

} // namespace duct::dgui::detail
