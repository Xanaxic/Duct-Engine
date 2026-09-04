#pragma once

#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_id.h"

#include "engine/core/error/result.h"
#include <string_view>

namespace duct::editor_widgets {

struct DuctFeedbackBannerDesc {
    dgui::DguiId id{};
    dgui::DguiRect rect{};
    std::string_view diagnostic{};
};

[[nodiscard]] auto DuctFeedbackBanner(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                      const DuctFeedbackBannerDesc& desc) -> Result<void>;

} // namespace duct::editor_widgets
