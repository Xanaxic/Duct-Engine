#pragma once

#include "engine/core/error/result.h"

#include <cstdint>
#include <string_view>

namespace duct::editor {

struct EditorUiPreviewSession;

enum class EditorUiPreviewScenario : std::uint8_t {
    SceneDefault,
    SceneMove,
    SceneRotate,
    SceneScale,
    SceneTransform,
    ScenePivot,
    SceneCreate,
    SceneDeckClosed,
    SceneSelectOptionsCollapsed,
    SceneHierarchyLayers,
    SceneHierarchySets,
    SceneHierarchyCollapsed,
    SceneHierarchyVisibilityLock,
    SceneViewportQuad,
    SceneTransportPlaying,
    SceneTransportPaused,
    ConsoleDefault,
    OutputDefault,
    MaterialsDefault,
    AnimationDefault,
    ProfilerDefault,
};

[[nodiscard]] auto ParseEditorUiPreviewScenario(std::string_view id)
    -> Result<EditorUiPreviewScenario>;
[[nodiscard]] auto EditorUiPreviewScenarioId(EditorUiPreviewScenario scenario) noexcept
    -> std::string_view;
[[nodiscard]] auto InitializeEditorUiPreviewScenario(EditorUiPreviewScenario scenario,
                                                     EditorUiPreviewSession& session)
    -> Result<void>;

} // namespace duct::editor
