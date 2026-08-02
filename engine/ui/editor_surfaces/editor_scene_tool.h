#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

namespace duct::editor {

enum class EditorSceneTool : std::uint8_t {
    Select,
    Move,
    Rotate,
    Scale,
    Transform,
    Pivot,
    Create,
};

inline constexpr std::size_t kEditorSceneToolCount = 7;

[[nodiscard]] constexpr auto EditorSceneToolIndex(EditorSceneTool tool) noexcept -> std::size_t {
    switch (tool) {
    case EditorSceneTool::Select:
        return 0;
    case EditorSceneTool::Move:
        return 1;
    case EditorSceneTool::Rotate:
        return 2;
    case EditorSceneTool::Scale:
        return 3;
    case EditorSceneTool::Transform:
        return 4;
    case EditorSceneTool::Pivot:
        return 5;
    case EditorSceneTool::Create:
        return 6;
    }
    return kEditorSceneToolCount;
}

[[nodiscard]] constexpr auto EditorSceneToolFromIndex(std::size_t index) noexcept
    -> std::optional<EditorSceneTool> {
    switch (index) {
    case 0:
        return EditorSceneTool::Select;
    case 1:
        return EditorSceneTool::Move;
    case 2:
        return EditorSceneTool::Rotate;
    case 3:
        return EditorSceneTool::Scale;
    case 4:
        return EditorSceneTool::Transform;
    case 5:
        return EditorSceneTool::Pivot;
    case 6:
        return EditorSceneTool::Create;
    default:
        return std::nullopt;
    }
}

[[nodiscard]] constexpr auto IsValidEditorSceneTool(EditorSceneTool tool) noexcept -> bool {
    return EditorSceneToolIndex(tool) < kEditorSceneToolCount;
}

} // namespace duct::editor
