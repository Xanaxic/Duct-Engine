#pragma once

#include "engine/ecs/world.h"
#include "engine/scene/components/light.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <optional>

namespace duct::editor {

[[nodiscard]] inline auto LightIdentityIcon(const ecs::World& world, ecs::EntityHandle entity)
    -> std::optional<ui_theme::EditorIconRole> {
    using Role = ui_theme::EditorIconRole;
    if (world.HasComponent<scene::RectangleLight>(entity))
        return Role::EditorAreaLight;
    if (world.HasComponent<scene::SpotLight>(entity))
        return Role::EditorSpotLight;
    if (world.HasComponent<scene::PointLight>(entity))
        return Role::EditorPointLight;
    if (world.HasComponent<scene::DirectionalLight>(entity))
        return Role::EditorLight;
    return std::nullopt;
}

} // namespace duct::editor
