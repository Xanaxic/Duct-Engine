#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"

namespace duct::editor {

struct EditorWorkTrayLayoutDesc {
    dgui::DguiRect viewport{};
    dgui::DguiRect strip{};
    float preferredDrawerHeight = 300.0F;
    float uiScale = 1.0F;
    bool open = true;
};

struct EditorWorkTrayLayout {
    dgui::DguiRect strip{};
    dgui::DguiRect drawer{};
    dgui::DguiRect resizeHandle{};
    dgui::DguiRect header{};
    dgui::DguiRect content{};
    float drawerHeight = 0.0F;
    float minimumDrawerHeight = 0.0F;
    float maximumDrawerHeight = 0.0F;
    bool open = false;
};

struct EditorWorkTrayScrollMetrics {
    float gutterWidth = 0.0F;
    float maximumOffset = 0.0F;
    bool visible = false;
};

[[nodiscard]] auto ComputeEditorWorkTrayLayout(const EditorWorkTrayLayoutDesc& desc)
    -> Result<EditorWorkTrayLayout>;
[[nodiscard]] auto ComputeEditorWorkTrayScrollMetrics(float viewportHeight, float contentHeight,
                                                      float uiScale)
    -> Result<EditorWorkTrayScrollMetrics>;

} // namespace duct::editor
