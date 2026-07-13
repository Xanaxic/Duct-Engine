#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_documents/set_trivial_reflected_property_command.h"

#include "engine/core/error/error_code.h"
#include "engine/core/hash/stable_type_hash.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/editor_command_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace {

struct BoolComponent {
    bool enabled = false;
};

struct NameComponent {
    std::string value{};
};

constexpr std::uint64_t kBoolComponentTypeHash =
    duct::core::StableTypeHash("duct::tests::editor::BoolComponent");
constexpr std::uint64_t kNameComponentTypeHash =
    duct::core::StableTypeHash("duct::tests::editor::NameComponent");

[[nodiscard]] auto
FindTransformProperty(const duct::editor_framework::EditorReflectionContext& context,
                      std::string_view name) -> const duct::core::PropertyInfo* {
    auto desc = context.Types().GetComponentType(duct::scene::Transform::StaticTypeHash());
    if (desc.IsErr()) {
        return nullptr;
    }
    for (const auto& prop : desc.Unwrap().get().properties) {
        if (prop.name == name) {
            return &prop;
        }
    }
    return nullptr;
}

[[nodiscard]] auto MakeBoolProperty() -> duct::core::PropertyInfo {
    return duct::core::PropertyInfo{
        .name = "enabled",
        .offset = offsetof(BoolComponent, enabled),
        .size = sizeof(bool),
        .type = duct::core::PropertyType::Bool,
        .access =
            duct::core::PropertyAccessor{
                .kind = duct::core::PropertyAccessKind::OffsetTrivialCopy,
            },
    };
}

[[nodiscard]] auto ReadNameValue(const void* object, void* outValue) -> duct::Result<void> {
    if (object == nullptr || outValue == nullptr) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "NameComponent accessor received null pointer",
                                       duct::ErrorSubsystem::Editor);
    }
    *static_cast<std::string*>(outValue) = static_cast<const NameComponent*>(object)->value;
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto WriteNameValue(void* object, const void* value) -> duct::Result<void> {
    if (object == nullptr || value == nullptr) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "NameComponent accessor received null pointer",
                                       duct::ErrorSubsystem::Editor);
    }
    static_cast<NameComponent*>(object)->value = *static_cast<const std::string*>(value);
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto MakeStringProperty() -> duct::core::PropertyInfo {
    return duct::core::PropertyInfo{
        .name = "value",
        .size = sizeof(std::string),
        .type = duct::core::PropertyType::String,
        .access =
            duct::core::PropertyAccessor{
                .kind = duct::core::PropertyAccessKind::Callback,
                .getter = &ReadNameValue,
                .setter = &WriteNameValue,
            },
    };
}

/// A test-only context with a document type that is NOT Scene, used to verify
/// that scene-specific commands return Err when the context type is wrong.
class NonSceneCommandContext final : public duct::editor_framework::IEditorCommandContext {
  public:
    auto DocumentType() const noexcept -> duct::editor_framework::EditorDocumentType override {
        return duct::editor_framework::EditorDocumentType::Material;
    }
};

TEST(SetTrivialReflectedPropertyCommand, ExecuteUndoRedoRoundTripsTransformValue) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    auto context = duct::editor_framework::EditorReflectionContext::Create().Unwrap();
    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto sceneId = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(sceneId.has_value());

    const auto* positionProp = FindTransformProperty(context, "position");
    ASSERT_NE(positionProp, nullptr);

    duct::editor_framework::EditorCommandStack stack;
    const duct::math::float3 newPosition{3.0F, 4.0F, 5.0F};
    auto command = duct::editor_documents::SetTrivialReflectedPropertyCommand::Create(
        sceneWorld, context.Editors(), sceneId.value(), duct::scene::Transform::StaticTypeHash(),
        *positionProp, &newPosition);
    ASSERT_TRUE(command.IsOk()) << command.GetError().Message();

    duct::editor_documents::SceneCommandContext cmdCtx(sceneWorld);
    ASSERT_TRUE(stack.Execute(std::move(command).Unwrap(), cmdCtx).IsOk());
    EXPECT_FLOAT_EQ(world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position.x,
                    3.0F);
    EXPECT_TRUE(world.GetComponent<duct::scene::TransformDirty>(entity).Unwrap().get().value);

    ASSERT_TRUE(stack.Undo(cmdCtx).IsOk());
    EXPECT_FLOAT_EQ(world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position.x,
                    0.0F);

    ASSERT_TRUE(stack.Redo(cmdCtx).IsOk());
    EXPECT_FLOAT_EQ(world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position.x,
                    3.0F);
}

TEST(SetTrivialReflectedPropertyCommand, SamePropertySameGestureMergesIntoOneUndoStep) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    auto context = duct::editor_framework::EditorReflectionContext::Create().Unwrap();
    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto sceneId = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(sceneId.has_value());

    const auto* positionProp = FindTransformProperty(context, "position");
    ASSERT_NE(positionProp, nullptr);

    duct::editor_framework::EditorCommandStack stack;
    const duct::editor_framework::EditorCommandMergeKey dragGesture{.gestureId = 77};
    duct::editor_documents::SceneCommandContext cmdCtx(sceneWorld);

    const duct::math::float3 firstPosition{1.0F, 0.0F, 0.0F};
    auto first = duct::editor_documents::SetTrivialReflectedPropertyCommand::Create(
        sceneWorld, context.Editors(), sceneId.value(), duct::scene::Transform::StaticTypeHash(),
        *positionProp, &firstPosition);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    ASSERT_TRUE(stack.Execute(std::move(first).Unwrap(), cmdCtx, dragGesture).IsOk());

    const duct::math::float3 secondPosition{2.0F, 0.0F, 0.0F};
    auto second = duct::editor_documents::SetTrivialReflectedPropertyCommand::Create(
        sceneWorld, context.Editors(), sceneId.value(), duct::scene::Transform::StaticTypeHash(),
        *positionProp, &secondPosition);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    ASSERT_TRUE(stack.Execute(std::move(second).Unwrap(), cmdCtx, dragGesture).IsOk());
    EXPECT_FLOAT_EQ(world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position.x,
                    2.0F);

    ASSERT_TRUE(stack.Undo(cmdCtx).IsOk());
    EXPECT_FLOAT_EQ(world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position.x,
                    0.0F);
    EXPECT_FALSE(stack.CanUndo());
}

TEST(SetTrivialReflectedPropertyCommand, SamePropertyDifferentGesturesProduceTwoUndoSteps) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    auto context = duct::editor_framework::EditorReflectionContext::Create().Unwrap();
    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto sceneId = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(sceneId.has_value());

    const auto* positionProp = FindTransformProperty(context, "position");
    ASSERT_NE(positionProp, nullptr);

    duct::editor_framework::EditorCommandStack stack;
    duct::editor_documents::SceneCommandContext cmdCtx(sceneWorld);

    const duct::math::float3 firstPosition{1.0F, 0.0F, 0.0F};
    auto first = duct::editor_documents::SetTrivialReflectedPropertyCommand::Create(
        sceneWorld, context.Editors(), sceneId.value(), duct::scene::Transform::StaticTypeHash(),
        *positionProp, &firstPosition);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    ASSERT_TRUE(stack
                    .Execute(std::move(first).Unwrap(), cmdCtx,
                             duct::editor_framework::EditorCommandMergeKey{.gestureId = 11})
                    .IsOk());

    const duct::math::float3 secondPosition{2.0F, 0.0F, 0.0F};
    auto second = duct::editor_documents::SetTrivialReflectedPropertyCommand::Create(
        sceneWorld, context.Editors(), sceneId.value(), duct::scene::Transform::StaticTypeHash(),
        *positionProp, &secondPosition);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    ASSERT_TRUE(stack
                    .Execute(std::move(second).Unwrap(), cmdCtx,
                             duct::editor_framework::EditorCommandMergeKey{.gestureId = 12})
                    .IsOk());

    ASSERT_TRUE(stack.Undo(cmdCtx).IsOk());
    EXPECT_FLOAT_EQ(world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position.x,
                    1.0F);
    ASSERT_TRUE(stack.Undo(cmdCtx).IsOk());
    EXPECT_FLOAT_EQ(world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position.x,
                    0.0F);
}

TEST(SetTrivialReflectedPropertyCommand, DiscreteCheckboxTogglesUndoOneStepAtATime) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    duct::ecs::ComponentEditorRegistry editors;
    ASSERT_TRUE(editors.RegisterComponent<BoolComponent>(kBoolComponentTypeHash).IsOk());

    auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<BoolComponent>(entity).IsOk());
    const auto sceneId = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(sceneId.has_value());

    const auto enabledProp = MakeBoolProperty();
    duct::editor_framework::EditorCommandStack stack;
    duct::editor_documents::SceneCommandContext cmdCtx(sceneWorld);

    const bool firstValue = true;
    auto first = duct::editor_documents::SetTrivialReflectedPropertyCommand::Create(
        sceneWorld, editors, sceneId.value(), kBoolComponentTypeHash, enabledProp, &firstValue);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    ASSERT_TRUE(stack.Execute(std::move(first).Unwrap(), cmdCtx).IsOk());

    const bool secondValue = false;
    auto second = duct::editor_documents::SetTrivialReflectedPropertyCommand::Create(
        sceneWorld, editors, sceneId.value(), kBoolComponentTypeHash, enabledProp, &secondValue);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    ASSERT_TRUE(stack.Execute(std::move(second).Unwrap(), cmdCtx).IsOk());
    EXPECT_FALSE(world.GetComponent<BoolComponent>(entity).Unwrap().get().enabled);

    ASSERT_TRUE(stack.Undo(cmdCtx).IsOk());
    EXPECT_TRUE(world.GetComponent<BoolComponent>(entity).Unwrap().get().enabled);
    ASSERT_TRUE(stack.Undo(cmdCtx).IsOk());
    EXPECT_FALSE(world.GetComponent<BoolComponent>(entity).Unwrap().get().enabled);
}

TEST(SetTrivialReflectedPropertyCommand, UnsupportedStringPropertyReturnsErrBeforeCopying) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    duct::ecs::ComponentEditorRegistry editors;
    ASSERT_TRUE(editors.RegisterComponent<NameComponent>(kNameComponentTypeHash).IsOk());

    auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<NameComponent>(entity, NameComponent{.value = "old"}).IsOk());
    const auto sceneId = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(sceneId.has_value());

    const auto stringProp = MakeStringProperty();
    const std::string newName = "new";
    auto command = duct::editor_documents::SetTrivialReflectedPropertyCommand::Create(
        sceneWorld, editors, sceneId.value(), kNameComponentTypeHash, stringProp, &newName);

    ASSERT_TRUE(command.IsErr());
    EXPECT_EQ(command.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(command.GetError().Message()).find("trivial"), std::string::npos);
    EXPECT_EQ(world.GetComponent<NameComponent>(entity).Unwrap().get().value, "old");
}

TEST(SetTrivialReflectedPropertyCommand, ApplyFailureLeavesTransformValueAndStackClean) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    auto context = duct::editor_framework::EditorReflectionContext::Create().Unwrap();
    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto sceneId = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(sceneId.has_value());

    const auto* positionProp = FindTransformProperty(context, "position");
    ASSERT_NE(positionProp, nullptr);

    const duct::math::float3 newPosition{6.0F, 0.0F, 0.0F};
    auto command = duct::editor_documents::SetTrivialReflectedPropertyCommand::Create(
        sceneWorld, context.Editors(), sceneId.value(), duct::scene::Transform::StaticTypeHash(),
        *positionProp, &newPosition);
    ASSERT_TRUE(command.IsOk()) << command.GetError().Message();

    ASSERT_TRUE(world.RemoveComponent<duct::scene::TransformDirty>(entity).IsOk());

    duct::editor_framework::EditorCommandStack stack;
    duct::editor_documents::SceneCommandContext cmdCtx(sceneWorld);
    auto executed = stack.Execute(std::move(command).Unwrap(), cmdCtx);
    ASSERT_TRUE(executed.IsErr());
    EXPECT_EQ(executed.GetError().Code(), duct::ErrorCode::ComponentRequired);
    EXPECT_FLOAT_EQ(world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position.x,
                    0.0F);
    EXPECT_FALSE(stack.CanUndo());
    EXPECT_FALSE(stack.IsDirty());
}

TEST(SetTrivialReflectedPropertyCommand, ApplyReturnsErrWhenSceneEntityIdCannotResolve) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    auto context = duct::editor_framework::EditorReflectionContext::Create().Unwrap();
    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto sceneId = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(sceneId.has_value());

    const auto* positionProp = FindTransformProperty(context, "position");
    ASSERT_NE(positionProp, nullptr);

    const duct::math::float3 newPosition{6.0F, 0.0F, 0.0F};
    auto command = duct::editor_documents::SetTrivialReflectedPropertyCommand::Create(
        sceneWorld, context.Editors(), sceneId.value(), duct::scene::Transform::StaticTypeHash(),
        *positionProp, &newPosition);
    ASSERT_TRUE(command.IsOk()) << command.GetError().Message();
    ASSERT_TRUE(sceneWorld.DestroyEntity(entity).IsOk());

    duct::editor_documents::SceneCommandContext cmdCtx(sceneWorld);
    auto applied = command.Unwrap()->Apply(cmdCtx);
    ASSERT_TRUE(applied.IsErr());
    EXPECT_EQ(applied.GetError().Code(), duct::ErrorCode::EntityNotFound);
}

TEST(SetTrivialReflectedPropertyCommand, NonSceneContextReturnsErr) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    auto context = duct::editor_framework::EditorReflectionContext::Create().Unwrap();
    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto sceneId = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(sceneId.has_value());

    const auto* positionProp = FindTransformProperty(context, "position");
    ASSERT_NE(positionProp, nullptr);

    const duct::math::float3 newPosition{6.0F, 0.0F, 0.0F};
    auto command = duct::editor_documents::SetTrivialReflectedPropertyCommand::Create(
        sceneWorld, context.Editors(), sceneId.value(), duct::scene::Transform::StaticTypeHash(),
        *positionProp, &newPosition);
    ASSERT_TRUE(command.IsOk()) << command.GetError().Message();

    // Pass a context that is not SceneCommandContext — must not silently succeed.
    NonSceneCommandContext badCtx;
    auto applied = command.Unwrap()->Apply(badCtx);
    ASSERT_TRUE(applied.IsErr());
}

TEST(SetTrivialReflectedPropertyCommand, RevertNonSceneContextReturnsErr) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    auto context = duct::editor_framework::EditorReflectionContext::Create().Unwrap();
    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto sceneId = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(sceneId.has_value());

    const auto* positionProp = FindTransformProperty(context, "position");
    ASSERT_NE(positionProp, nullptr);

    const duct::math::float3 newPosition{6.0F, 0.0F, 0.0F};
    auto command = duct::editor_documents::SetTrivialReflectedPropertyCommand::Create(
        sceneWorld, context.Editors(), sceneId.value(), duct::scene::Transform::StaticTypeHash(),
        *positionProp, &newPosition);
    ASSERT_TRUE(command.IsOk()) << command.GetError().Message();

    // Apply with correct context first so Revert has something to undo.
    duct::editor_documents::SceneCommandContext cmdCtx(sceneWorld);
    ASSERT_TRUE(command.Unwrap()->Apply(cmdCtx).IsOk());

    // Revert with wrong context — must not silently succeed.
    NonSceneCommandContext badCtx;
    auto reverted = command.Unwrap()->Revert(badCtx);
    ASSERT_TRUE(reverted.IsErr());
}

} // namespace
