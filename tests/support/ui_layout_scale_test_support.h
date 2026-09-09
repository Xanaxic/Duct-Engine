#pragma once

#include "engine/ui/ui_runtime/ui_scale_environment.h"

namespace duct::test {

[[nodiscard]] inline auto MakeLayoutScale(
    ui_runtime::UserScale userScale = ui_runtime::UserScale::Percent100)
    -> ui_runtime::LayoutScale {
    return ui_runtime::ResolveLayoutScale(userScale).Unwrap();
}

} // namespace duct::test
