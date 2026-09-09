#include "editor_ui_runtime_assets.h"

namespace duct::editor {

auto BuildUiTexturePolicyDesc() noexcept -> ui_runtime::TexturePolicyDesc {
    ui_runtime::TexturePolicyDesc desc{};
    desc.maxTextures = kUiMaxTextures;
    return desc;
}

} // namespace duct::editor
