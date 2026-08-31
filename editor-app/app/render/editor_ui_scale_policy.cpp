#include "editor_ui_scale_policy.h"

#include <cmath>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto ResolveWindowSizeConstraints(ui_runtime::UiUserScale scale,
                                                std::uint32_t baseMinimumWidth,
                                                std::uint32_t baseMinimumHeight)
    -> Result<platform::WindowSizeConstraints> {
    auto multiplier = ui_runtime::ResolveUiUserScaleMultiplier(scale);
    if (multiplier.IsErr()) {
        return Result<platform::WindowSizeConstraints>::Err(std::move(multiplier).TakeError());
    }

    const float userScale = multiplier.Unwrap();
    return Result<platform::WindowSizeConstraints>::Ok(platform::WindowSizeConstraints{
        .minimumWidth = static_cast<std::uint32_t>(std::lround(baseMinimumWidth * userScale)),
        .minimumHeight = static_cast<std::uint32_t>(std::lround(baseMinimumHeight * userScale)),
        .workAreaPolicy = platform::WindowWorkAreaPolicy::KeepAccessible,
        .accessibleTitleBarHeight = 64,
        .accessibleHorizontalSpan = 64,
    });
}

} // namespace

auto ResolveEditorWindowSizeConstraints(ui_runtime::UiUserScale scale)
    -> Result<platform::WindowSizeConstraints> {
    return ResolveWindowSizeConstraints(scale, 960, 680);
}

auto ResolveProjectManagerWindowSizeConstraints(ui_runtime::UiUserScale scale)
    -> Result<platform::WindowSizeConstraints> {
    return ResolveWindowSizeConstraints(scale, 760, 624);
}

} // namespace duct::editor
