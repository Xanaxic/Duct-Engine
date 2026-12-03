#pragma once

#include "engine/camera/camera_component.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/ocean.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/ui/editor_surfaces/editor_scene_hierarchy_surface.h"

namespace duct::editor {

[[nodiscard]] inline auto EntityIdentityKind(const ecs::World& world, ecs::EntityHandle entity)
    -> hierarchy::RowKind {
    using Kind = hierarchy::RowKind;
    if (world.HasComponent<scene::RectangleLight>(entity))
        return Kind::RectangleLight;
    if (world.HasComponent<scene::SpotLight>(entity))
        return Kind::SpotLight;
    if (world.HasComponent<scene::PointLight>(entity))
        return Kind::PointLight;
    if (world.HasComponent<scene::DirectionalLight>(entity))
        return Kind::Light;
    if (world.HasComponent<camera::CameraComponent>(entity))
        return Kind::Camera;
    if (world.HasComponent<scene::EnvironmentComponent>(entity))
        return Kind::Environment;
    if (world.HasComponent<scene::OceanComponent>(entity))
        return Kind::Ocean;
    if (world.HasComponent<scene::ReflectionProbe>(entity))
        return Kind::ReflectionProbe;
    if (world.HasComponent<scene::IrradianceVolume>(entity))
        return Kind::IrradianceVolume;
    if (world.HasComponent<scene::MeshRenderer>(entity))
        return Kind::Geometry;
    return Kind::Object;
}

} // namespace duct::editor
