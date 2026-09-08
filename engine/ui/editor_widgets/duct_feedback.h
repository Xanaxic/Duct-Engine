#pragma once

#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_id.h"

#include "engine/core/error/result.h"
#include <string_view>

namespace duct::editor_widgets {

struct FeedbackBannerDesc {
    dgui::Id id{};
    dgui::Rect rect{};
    std::string_view diagnostic{};
};

[[nodiscard]] auto FeedbackBanner(const dgui::Context& context, dgui::Canvas& canvas,
                                      const FeedbackBannerDesc& desc) -> Result<void>;

} // namespace duct::editor_widgets
