#pragma once

#include "engine/ui/ui_runtime/ui_scale_environment.h"

namespace duct::test {

[[nodiscard]] inline auto MakeUiLayoutScale(
    ui_runtime::UiUserScale userScale = ui_runtime::UiUserScale::Percent100)
    -> ui_runtime::UiLayoutScale {
    return ui_runtime::ResolveUiLayoutScale(userScale).Unwrap();
}

} // namespace duct::test
