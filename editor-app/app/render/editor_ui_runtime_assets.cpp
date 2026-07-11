#include "editor_ui_runtime_assets.h"

namespace duct::editor {

auto BuildEditorUiTexturePolicyDesc() noexcept -> ui_runtime::UiTexturePolicyDesc {
    ui_runtime::UiTexturePolicyDesc desc{};
    desc.maxTextures = kEditorUiMaxTextures;
    return desc;
}

} // namespace duct::editor
