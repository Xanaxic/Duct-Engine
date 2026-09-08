#include "editor_ui_runtime_assets.h"

namespace duct::editor {

auto BuildUiTexturePolicyDesc() noexcept -> ui_runtime::UiTexturePolicyDesc {
    ui_runtime::UiTexturePolicyDesc desc{};
    desc.maxTextures = kUiMaxTextures;
    return desc;
}

} // namespace duct::editor
