#pragma once

#include "engine/ui/ui_runtime/ui_scale_environment.h"

namespace duct::ui_theme {
class RuntimeStore;
} // namespace duct::ui_theme

namespace duct::ui_runtime {

class IconRegistry;
class TexturePolicy;

struct UiDrawContext {
    const ui_theme::RuntimeStore* theme = nullptr;
    const IconRegistry* icons = nullptr;
    const TexturePolicy* texturePolicy = nullptr;
    ScaleEnvironment scale{};
};

} // namespace duct::ui_runtime
