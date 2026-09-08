#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

namespace duct::editor {

enum class SceneTool : std::uint8_t {
    Select,
    Move,
    Rotate,
    Scale,
    Transform,
    Pivot,
    Create,
};

inline constexpr std::size_t kSceneToolCount = 7;

[[nodiscard]] constexpr auto SceneToolIndex(SceneTool tool) noexcept -> std::size_t {
    switch (tool) {
    case SceneTool::Select:
        return 0;
    case SceneTool::Move:
        return 1;
    case SceneTool::Rotate:
        return 2;
    case SceneTool::Scale:
        return 3;
    case SceneTool::Transform:
        return 4;
    case SceneTool::Pivot:
        return 5;
    case SceneTool::Create:
        return 6;
    }
    return kSceneToolCount;
}

[[nodiscard]] constexpr auto SceneToolFromIndex(std::size_t index) noexcept
    -> std::optional<SceneTool> {
    switch (index) {
    case 0:
        return SceneTool::Select;
    case 1:
        return SceneTool::Move;
    case 2:
        return SceneTool::Rotate;
    case 3:
        return SceneTool::Scale;
    case 4:
        return SceneTool::Transform;
    case 5:
        return SceneTool::Pivot;
    case 6:
        return SceneTool::Create;
    default:
        return std::nullopt;
    }
}

[[nodiscard]] constexpr auto IsValidSceneTool(SceneTool tool) noexcept -> bool {
    return SceneToolIndex(tool) < kSceneToolCount;
}

} // namespace duct::editor
