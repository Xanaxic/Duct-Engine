#pragma once

#include "engine/core/error/result.h"

#include <cstdint>

namespace duct::app {
struct EngineContext;
}

namespace duct::dgui {
class DguiFrame;
}

namespace duct::editor {

class EditorChromeController;
struct EditorUiPreviewSession;
enum class EditorUiPreviewScaleMode : std::uint8_t;

// Dev-only raw ImGui visual experiment. This surface is intentionally app-local and is expected
// to be replaced by DGUI-owned production surfaces after the layout direction is approved.
[[nodiscard]] auto DrawEditorUiPreviewSurface(app::EngineContext& engine,
                                              EditorChromeController& chromeController,
                                              dgui::DguiFrame& dguiFrame,
                                              EditorUiPreviewScaleMode& scaleMode,
                                              float effectiveDpiScale, bool interactionEnabled,
                                              EditorUiPreviewSession& session) -> Result<void>;

} // namespace duct::editor
