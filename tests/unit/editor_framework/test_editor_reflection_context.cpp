// Unit tests for editor_framework::EditorReflectionContext (spec §E4-D).
//
// Verifies the single long-lived reflection owner:
//   - Create() registers the built-in components (Transform, CameraComponent)
//     into both the TypeRegistry and the ComponentInspectorRegistry
//   - the owned registries resolve a real component instance end-to-end
//   - the ProjectionType enum is available for the projection property
//   - the context is movable (so it can be stored by the render path) without
//     rebuilding the registries

#include "engine/ui/editor_framework/editor_reflection_context.h"

#include "engine/camera/camera_component.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"

#include <gtest/gtest.h>
#include <utility>

using namespace duct;
using duct::editor_framework::EditorReflectionContext;

namespace {

TEST(EditorReflectionContext, CreateRegistersBuiltinComponents) {
    auto contextResult = EditorReflectionContext::Create();
    ASSERT_TRUE(contextResult.IsOk());
    auto context = std::move(contextResult).Unwrap();

    // Both components present in the type registry.
    EXPECT_TRUE(context.Types().GetComponentType(scene::Transform::StaticTypeHash()).IsOk());
    EXPECT_TRUE(context.Types().GetComponentType(camera::CameraComponent::StaticTypeHash()).IsOk());

    // Both accessors present in the inspector registry.
    EXPECT_TRUE(context.Inspector().Contains(scene::Transform::StaticTypeHash()));
    EXPECT_TRUE(context.Inspector().Contains(camera::CameraComponent::StaticTypeHash()));
    EXPECT_TRUE(context.Editors().Contains(scene::Transform::StaticTypeHash()));
    EXPECT_TRUE(context.Editors().Contains(camera::CameraComponent::StaticTypeHash()));

    // ProjectionType enum registered for the projection property.
    EXPECT_TRUE(context.Types()
                    .GetEnumType(core::StableTypeHash(camera::kProjectionTypeStableName))
                    .IsOk());
}

TEST(EditorReflectionContext, ResolvesCameraInstanceEndToEnd) {
    auto context = EditorReflectionContext::Create().Unwrap();

    ecs::World world;
    auto entity = world.CreateEntity();
    camera::CameraComponent cam;
    cam.farPlane = 250.0F;
    ASSERT_TRUE(world.AddComponent<camera::CameraComponent>(entity, cam).IsOk());

    auto view =
        context.Inspector().GetInstance(world, entity, camera::CameraComponent::StaticTypeHash());
    ASSERT_TRUE(view.IsOk());
    ASSERT_TRUE(view.Unwrap().IsPresent());

    auto componentTypeResult =
        context.Types().GetComponentType(camera::CameraComponent::StaticTypeHash());
    ASSERT_TRUE(componentTypeResult.IsOk());
    const auto& desc = componentTypeResult.Unwrap().get();
    const core::PropertyInfo* farProp = nullptr;
    for (const auto& prop : desc.properties) {
        if (prop.name == "farPlane") {
            farProp = &prop;
        }
    }
    ASSERT_NE(farProp, nullptr);
    float farValue = 0.0F;
    ASSERT_TRUE(farProp->CopyValue(view.Unwrap().instance, &farValue).IsOk());
    EXPECT_FLOAT_EQ(farValue, 250.0F);
}

TEST(EditorReflectionContext, MovePreservesRegistrations) {
    auto context = EditorReflectionContext::Create().Unwrap();
    EditorReflectionContext moved = std::move(context);

    EXPECT_TRUE(moved.Inspector().Contains(camera::CameraComponent::StaticTypeHash()));
    EXPECT_TRUE(moved.Types().GetComponentType(scene::Transform::StaticTypeHash()).IsOk());
}

TEST(EditorReflectionContext, EditorsReturnsMutableAccessorForTransform) {
    auto ctxResult = EditorReflectionContext::Create();
    ASSERT_TRUE(ctxResult.IsOk());
    auto context = std::move(ctxResult).Unwrap();

    ecs::World world;
    scene::SceneWorld sceneWorld{world};
    auto entity = sceneWorld.CreateEntity().Unwrap();

    auto view = context.Editors().GetInstance(world, entity, scene::Transform::StaticTypeHash());
    ASSERT_TRUE(view.IsOk());
    ASSERT_TRUE(view.Unwrap().IsPresent());

    auto* transform = static_cast<scene::Transform*>(view.Unwrap().instance);
    ASSERT_NE(transform, nullptr);
    transform->position = duct::math::float3{5.0F, 0.0F, 0.0F};
    EXPECT_FLOAT_EQ(world.GetComponent<scene::Transform>(entity).Unwrap().get().position.x, 5.0F);
}

} // namespace
