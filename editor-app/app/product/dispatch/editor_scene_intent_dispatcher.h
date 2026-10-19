#pragma once

#include "editor-app/app/product/projection/editor_scene_projector.h"
#include "engine/core/error/result.h"
#include "engine/platform/event.h"

#include <cstdint>
#include <span>

namespace duct::editor {

struct SceneViewportInputBinding {
    platform::WindowId window;
    scene_viewport::PaneGeometry geometry{};
};

enum class SceneViewportEventTarget : std::uint8_t {
    None,
    Pointer,
    Keyboard,
};

struct SceneViewportIntentDispatchDesc {
    SceneViewportCapabilities capabilities{};
    bool playWorld = false;
};

[[nodiscard]] auto DispatchSceneViewportIntents(ViewportController& viewport,
                                                std::span<const scene_viewport::Intent> intents,
                                                const SceneViewportIntentDispatchDesc& desc)
    -> Result<void>;

[[nodiscard]] auto ResolveSceneViewportEventTarget(const SceneViewportInputBinding& binding,
                                                   const platform::Event& event)
    -> Result<SceneViewportEventTarget>;

} // namespace duct::editor
