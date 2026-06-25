#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"

namespace duct::dgui {

struct DguiBlurRequest {
    DguiRect screenRect{};
    float radius = 8.0F;
    float opacity = 0.35F;
};

[[nodiscard]] auto ValidateDguiBlurRequest(const DguiBlurRequest& request) -> Result<void>;

} // namespace duct::dgui
