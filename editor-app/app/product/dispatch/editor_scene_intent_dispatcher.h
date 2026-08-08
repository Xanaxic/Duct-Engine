#pragma once

#include "editor-app/app/product/projection/editor_scene_projector.h"
#include "editor-app/app/workspace/editor_ids.h"
#include "engine/core/error/result.h"
#include "engine/platform/event.h"

#include <cstdint>
#include <span>

namespace duct::editor {

struct EditorSceneViewportInputBinding {
    EditorPaneInstanceId pane;
    platform::WindowId window;
    EditorSceneViewportPaneGeometry geometry{};
};

enum class EditorSceneViewportEventTarget : std::uint8_t {
    None,
    Pointer,
    Keyboard,
};

struct EditorSceneViewportIntentDispatchDesc {
    EditorSceneViewportCapabilities capabilities{};
};

[[nodiscard]] auto DispatchEditorSceneViewportIntents(
    EditorSceneViewportUiState& state, std::span<const EditorSceneViewportIntent> intents,
    const EditorSceneViewportIntentDispatchDesc& desc) -> Result<void>;

[[nodiscard]] auto
ResolveEditorSceneViewportEventTarget(const EditorSceneViewportInputBinding& binding,
                                      const platform::Event& event)
    -> Result<EditorSceneViewportEventTarget>;

} // namespace duct::editor
