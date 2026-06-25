#pragma once

namespace duct::imgui_theme {
class EditorThemeRuntimeStore;
} // namespace duct::imgui_theme

namespace duct::ui_runtime {

class UiIconRegistry;

struct UiDrawContext {
    const imgui_theme::EditorThemeRuntimeStore* theme = nullptr;
    const UiIconRegistry* icons = nullptr;
};

} // namespace duct::ui_runtime
