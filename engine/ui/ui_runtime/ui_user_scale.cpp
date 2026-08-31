#include "ui_user_scale.h"

#include "engine/core/error/error_code.h"

namespace duct::ui_runtime {

auto ResolveUiUserScaleMultiplier(UiUserScale scale) -> Result<float> {
    switch (scale) {
    case UiUserScale::Percent100:
        return Result<float>::Ok(1.0F);
    case UiUserScale::Percent125:
        return Result<float>::Ok(1.25F);
    case UiUserScale::Percent150:
        return Result<float>::Ok(1.5F);
    }
    return Result<float>::Err(ErrorCode::InvalidData, "UI user scale is invalid",
                              ErrorSubsystem::Editor);
}

} // namespace duct::ui_runtime
