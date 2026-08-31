#pragma once

#include "engine/ui/ui_runtime/ui_scale_environment.h"

namespace duct::ui_theme {
class UiThemeRuntimeStore;
} // namespace duct::ui_theme

namespace duct::ui_runtime {

class UiIconRegistry;
class UiTexturePolicy;

struct UiDrawContext {
    const ui_theme::UiThemeRuntimeStore* theme = nullptr;
    const UiIconRegistry* icons = nullptr;
    const UiTexturePolicy* texturePolicy = nullptr;
    UiScaleEnvironment scale{};
};

} // namespace duct::ui_runtime
