#pragma once

#include "engine/scene/scene_groups.h"

#include <variant>

namespace duct::editor {

using SceneLockSource = std::variant<core::SceneEntityId, scene::SceneLayerId>;

} // namespace duct::editor
