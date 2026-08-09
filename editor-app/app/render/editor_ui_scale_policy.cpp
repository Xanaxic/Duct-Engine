#include "editor_ui_scale_policy.h"

#include "engine/core/error/error_code.h"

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

} // namespace duct::editor
