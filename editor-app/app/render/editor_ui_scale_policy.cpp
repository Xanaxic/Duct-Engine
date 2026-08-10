#include "editor_ui_scale_policy.h"

#include "engine/core/error/error_code.h"

#include <cmath>
#include <utility>

namespace duct::editor {

auto ResolveEditorUserScale(EditorUiScaleChoice choice) -> Result<float> {
    switch (choice) {
    case EditorUiScaleChoice::Auto:
    case EditorUiScaleChoice::Percent100:
        return Result<float>::Ok(1.0F);
    case EditorUiScaleChoice::Percent125:
        return Result<float>::Ok(1.25F);
    case EditorUiScaleChoice::Percent150:
        return Result<float>::Ok(1.5F);
    }
    return Result<float>::Err(ErrorCode::InvalidData, "Editor UI scale choice is invalid",
                              ErrorSubsystem::Editor);
}

auto ResolveEditorWindowSizeConstraints(EditorUiScaleChoice choice)
    -> Result<platform::WindowSizeConstraints> {
    auto scale = ResolveEditorUserScale(choice);
    if (scale.IsErr()) {
        return Result<platform::WindowSizeConstraints>::Err(std::move(scale).TakeError());
    }

    constexpr std::uint32_t kBaseMinimumWidth = 960;
    constexpr std::uint32_t kBaseMinimumHeight = 640;
    const float userScale = scale.Unwrap();
    return Result<platform::WindowSizeConstraints>::Ok(platform::WindowSizeConstraints{
        .minimumWidth = static_cast<std::uint32_t>(std::lround(kBaseMinimumWidth * userScale)),
        .minimumHeight = static_cast<std::uint32_t>(std::lround(kBaseMinimumHeight * userScale)),
        .workAreaPolicy = platform::WindowWorkAreaPolicy::KeepAccessible,
        .accessibleTitleBarHeight = 64,
        .accessibleHorizontalSpan = 64,
    });
}

} // namespace duct::editor
