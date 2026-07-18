// Unit tests for CameraComponent reflection + inspector registration (spec §E4-C).
//
// Verifies:
//   - RegisterCameraReflection populates the TypeRegistry with CameraComponent
//     and the ProjectionType enum, and the inspector registry with an accessor
//   - all seven fields are reflected and readable through PropertyInfo
//   - the projection field is PropertyType::Enum and its stored value resolves
//     to the enum name via the property's enumHash
//   - the accessor fetches a real CameraComponent from a World entity
//   - RegisterCameraReflection is idempotent (safe to call twice)

#include "engine/camera/camera_component.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/component_editor_registry.h"
#include "engine/ecs/component_inspector_registry.h"
#include "engine/ecs/world.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"

#include "engine/core/error/error_code.h"

#include <cstdint>
#include <gtest/gtest.h>
#include <string_view>

using namespace duct;
using duct::camera::CameraComponent;
using duct::camera::ProjectionType;

namespace {

auto FindProp(const core::ComponentTypeDesc& desc, std::string_view name)
    -> const core::PropertyInfo* {
    for (const auto& prop : desc.properties) {
        if (prop.name == name) {
            return &prop;
        }
    }
    return nullptr;
}

TEST(CameraReflection, RegistersComponentEnumAndAccessor) {
    core::TypeRegistry typeRegistry;
    ecs::ComponentInspectorRegistry inspector;
    ecs::ComponentEditorRegistry editor;
    ASSERT_TRUE(camera::RegisterCameraReflection(typeRegistry, inspector, editor).IsOk());

    EXPECT_TRUE(typeRegistry.GetComponentType(CameraComponent::StaticTypeHash()).IsOk());
    EXPECT_TRUE(
        typeRegistry.GetEnumType(core::StableTypeHash(camera::kProjectionTypeStableName)).IsOk());
    EXPECT_TRUE(inspector.Contains(CameraComponent::StaticTypeHash()));
    EXPECT_TRUE(editor.Contains(CameraComponent::StaticTypeHash()));
}

TEST(CameraReflection, AllSevenFieldsReflected) {
    core::TypeRegistry typeRegistry;
    ecs::ComponentInspectorRegistry inspector;
    ecs::ComponentEditorRegistry editor;
    ASSERT_TRUE(camera::RegisterCameraReflection(typeRegistry, inspector, editor).IsOk());
    auto componentTypeResult = typeRegistry.GetComponentType(CameraComponent::StaticTypeHash());
    ASSERT_TRUE(componentTypeResult.IsOk());
    const auto& desc = componentTypeResult.Unwrap().get();

    EXPECT_NE(FindProp(desc, "projection"), nullptr);
    EXPECT_NE(FindProp(desc, "fovY"), nullptr);
    EXPECT_NE(FindProp(desc, "nearPlane"), nullptr);
    EXPECT_NE(FindProp(desc, "farPlane"), nullptr);
    EXPECT_NE(FindProp(desc, "orthoSize"), nullptr);
    EXPECT_NE(FindProp(desc, "priority"), nullptr);
    EXPECT_NE(FindProp(desc, "active"), nullptr);
    EXPECT_EQ(desc.properties.size(), 7u);
}

TEST(CameraReflection, ProjectionIsEnumWithResolvableName) {
    core::TypeRegistry typeRegistry;
    ecs::ComponentInspectorRegistry inspector;
    ecs::ComponentEditorRegistry editor;
    ASSERT_TRUE(camera::RegisterCameraReflection(typeRegistry, inspector, editor).IsOk());
    auto componentTypeResult = typeRegistry.GetComponentType(CameraComponent::StaticTypeHash());
    ASSERT_TRUE(componentTypeResult.IsOk());
    const auto& desc = componentTypeResult.Unwrap().get();

    const core::PropertyInfo* projection = FindProp(desc, "projection");
    ASSERT_NE(projection, nullptr);
    EXPECT_EQ(projection->type, core::PropertyType::Enum);
    EXPECT_EQ(projection->enumHash, core::StableTypeHash(camera::kProjectionTypeStableName));

    // Read the stored value from an instance and resolve it to a name.
    CameraComponent instance;
    instance.projection = ProjectionType::Orthographic;
    std::uint8_t raw = 0;
    ASSERT_TRUE(projection->CopyValue(&instance, &raw).IsOk());

    auto enumDesc = typeRegistry.GetEnumType(projection->enumHash);
    ASSERT_TRUE(enumDesc.IsOk());
    auto name = enumDesc.Unwrap().get().GetName(raw);
    ASSERT_TRUE(name.IsOk());
    EXPECT_EQ(name.Unwrap(), "Orthographic");
}

TEST(CameraReflection, AccessorReadsCameraFromWorld) {
    core::TypeRegistry typeRegistry;
    ecs::ComponentInspectorRegistry inspector;
    ecs::ComponentEditorRegistry editor;
    ASSERT_TRUE(camera::RegisterCameraReflection(typeRegistry, inspector, editor).IsOk());

    ecs::World world;
    auto entity = world.CreateEntity();
    CameraComponent cam;
    cam.fovY = 1.25F;
    cam.priority = 3;
    cam.active = false;
    ASSERT_TRUE(world.AddComponent<CameraComponent>(entity, cam).IsOk());

    auto view = inspector.GetInstance(world, entity, CameraComponent::StaticTypeHash());
    ASSERT_TRUE(view.IsOk());
    ASSERT_TRUE(view.Unwrap().IsPresent());

    auto componentTypeResult = typeRegistry.GetComponentType(CameraComponent::StaticTypeHash());
    ASSERT_TRUE(componentTypeResult.IsOk());
    const auto& desc = componentTypeResult.Unwrap().get();
    const core::PropertyInfo* fov = FindProp(desc, "fovY");
    ASSERT_NE(fov, nullptr);
    float fovValue = 0.0F;
    ASSERT_TRUE(fov->CopyValue(view.Unwrap().instance, &fovValue).IsOk());
    EXPECT_FLOAT_EQ(fovValue, 1.25F);

    const core::PropertyInfo* priority = FindProp(desc, "priority");
    ASSERT_NE(priority, nullptr);
    std::int32_t priorityValue = 0;
    ASSERT_TRUE(priority->CopyValue(view.Unwrap().instance, &priorityValue).IsOk());
    EXPECT_EQ(priorityValue, 3);
}

TEST(CameraReflection, EditorAccessorWritesCameraInWorld) {
    core::TypeRegistry typeRegistry;
    ecs::ComponentInspectorRegistry inspector;
    ecs::ComponentEditorRegistry editor;
    ASSERT_TRUE(camera::RegisterCameraReflection(typeRegistry, inspector, editor).IsOk());

    ecs::World world;
    auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<CameraComponent>(entity).IsOk());

    auto view = editor.GetInstance(world, entity, CameraComponent::StaticTypeHash());
    ASSERT_TRUE(view.IsOk());
    ASSERT_TRUE(view.Unwrap().IsPresent());
    auto* camera = static_cast<CameraComponent*>(view.Unwrap().instance);
    ASSERT_NE(camera, nullptr);
    camera->fovY = 1.5F;
    EXPECT_FLOAT_EQ(world.GetComponent<CameraComponent>(entity).Unwrap().get().fovY, 1.5F);
}

TEST(CameraReflection, IdempotentAcrossTwoCalls) {
    core::TypeRegistry typeRegistry;
    ecs::ComponentInspectorRegistry inspector;
    ecs::ComponentEditorRegistry editor;
    ASSERT_TRUE(camera::RegisterCameraReflection(typeRegistry, inspector, editor).IsOk());
    ASSERT_TRUE(camera::RegisterCameraReflection(typeRegistry, inspector, editor).IsOk());
}

TEST(CameraReflection, BinarySerializationRoundTripsProjectionEnum) {
    core::TypeRegistry typeRegistry;
    ecs::ComponentInspectorRegistry inspector;
    ecs::ComponentEditorRegistry editor;
    ASSERT_TRUE(camera::RegisterCameraReflection(typeRegistry, inspector, editor).IsOk());

    CameraComponent original;
    original.projection = ProjectionType::Orthographic;
    original.fovY = 1.25F;
    original.nearPlane = 0.25F;
    original.farPlane = 512.0F;
    original.orthoSize = 12.0F;
    original.priority = 3;
    original.active = false;

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, CameraComponent::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument();
    ASSERT_TRUE(data.IsOk()) << data.GetError().Message();

    CameraComponent restored;
    restored.projection = ProjectionType::Perspective;
    serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(data.Unwrap()).IsOk());
    ASSERT_TRUE(reader.ReadObject(&restored, CameraComponent::StaticTypeHash()).IsOk());

    EXPECT_EQ(restored.projection, ProjectionType::Orthographic);
    EXPECT_FLOAT_EQ(restored.fovY, original.fovY);
    EXPECT_FLOAT_EQ(restored.nearPlane, original.nearPlane);
    EXPECT_FLOAT_EQ(restored.farPlane, original.farPlane);
    EXPECT_FLOAT_EQ(restored.orthoSize, original.orthoSize);
    EXPECT_EQ(restored.priority, original.priority);
    EXPECT_EQ(restored.active, original.active);
}

} // namespace
