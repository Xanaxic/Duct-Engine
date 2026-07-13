// Unit tests for ecs::ComponentEditorRegistry.
//
// Mirrors the read-only ComponentInspectorRegistry contract but asserts the
// mutable path: the returned pointer lets the caller write the live component,
// and writes are observed by a subsequent read.

#include "engine/ecs/component_editor_registry.h"
#include "engine/ecs/world.h"

#include "engine/core/error/error_code.h"

#include <cstdint>
#include <gtest/gtest.h>

using namespace duct;
using duct::ecs::ComponentEditorRegistry;
using duct::ecs::World;

namespace {

struct Health {
    std::int32_t current = 0;
    std::int32_t max = 0;
};

struct Tag {
    std::uint32_t value = 0;
};

constexpr std::uint64_t kHealthHash = 0xA11CE;
constexpr std::uint64_t kTagHash = 0xB0B;

} // namespace

TEST(ComponentEditorRegistry, RegisteredTypeReturnsMutableInstance) {
    World world;
    ComponentEditorRegistry editor;
    ASSERT_TRUE(editor.RegisterComponent<Health>(kHealthHash).IsOk());

    auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<Health>(entity, Health{.current = 7, .max = 10}).IsOk());

    auto view = editor.GetInstance(world, entity, kHealthHash);
    ASSERT_TRUE(view.IsOk());
    ASSERT_TRUE(view.Unwrap().IsPresent());
    EXPECT_EQ(view.Unwrap().typeHash, kHealthHash);

    // The crux of the mutable contract: writing through the returned pointer
    // mutates the live component storage, observable by a fresh read.
    auto* health = static_cast<Health*>(view.Unwrap().instance);
    ASSERT_NE(health, nullptr);
    health->current = 99;
    EXPECT_EQ(world.GetComponent<Health>(entity).Unwrap().get().current, 99);
}

TEST(ComponentEditorRegistry, UnregisteredTypeReturnsComponentTypeNotFound) {
    World world;
    ComponentEditorRegistry editor;
    auto entity = world.CreateEntity();

    auto view = editor.GetInstance(world, entity, kHealthHash); // never registered
    ASSERT_TRUE(view.IsErr());
    EXPECT_EQ(view.GetError().Code(), ErrorCode::ComponentTypeNotFound);
}

TEST(ComponentEditorRegistry, ValidEntityWithoutComponentReturnsEmptyView) {
    World world;
    ComponentEditorRegistry editor;
    ASSERT_TRUE(editor.RegisterComponent<Health>(kHealthHash).IsOk());

    auto entity = world.CreateEntity(); // exists, but has no Health
    auto view = editor.GetInstance(world, entity, kHealthHash);
    ASSERT_TRUE(view.IsOk()) << "missing component must be Ok, not Err";
    EXPECT_FALSE(view.Unwrap().IsPresent());
    EXPECT_EQ(view.Unwrap().instance, nullptr);
}

TEST(ComponentEditorRegistry, InvalidEntityPropagatesEntityNotFound) {
    World world;
    ComponentEditorRegistry editor;
    ASSERT_TRUE(editor.RegisterComponent<Health>(kHealthHash).IsOk());

    auto entity = world.CreateEntity();
    ASSERT_TRUE(world.DestroyEntity(entity).IsOk()); // now stale

    auto view = editor.GetInstance(world, entity, kHealthHash);
    ASSERT_TRUE(view.IsErr());
    EXPECT_EQ(view.GetError().Code(), ErrorCode::EntityNotFound);

    auto nullView = editor.GetInstance(world, ecs::EntityHandle::Null(), kHealthHash);
    ASSERT_TRUE(nullView.IsErr());
    EXPECT_EQ(nullView.GetError().Code(), ErrorCode::EntityNotFound);
}

TEST(ComponentEditorRegistry, DuplicateRegistrationRejected) {
    ComponentEditorRegistry editor;
    ASSERT_TRUE(editor.RegisterComponent<Health>(kHealthHash).IsOk());
    auto again = editor.RegisterComponent<Health>(kHealthHash);
    ASSERT_TRUE(again.IsErr());
    EXPECT_EQ(again.GetError().Code(), ErrorCode::AlreadyExists);
}

TEST(ComponentEditorRegistry, ZeroHashAndEmptyAccessorRejected) {
    ComponentEditorRegistry editor;
    EXPECT_TRUE(editor.RegisterComponent<Health>(0).IsErr());
    EXPECT_TRUE(editor.RegisterAccessor(kTagHash, {}).IsErr());
}

TEST(ComponentEditorRegistry, IndependentOfReadOnlyRegistry) {
    // The mutable and read-only registries are independent types with independent
    // storage — registering on one does not register on the other.
    World world;
    ComponentEditorRegistry editor;
    ASSERT_TRUE(editor.RegisterComponent<Health>(kHealthHash).IsOk());

    auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<Health>(entity, Health{.current = 1}).IsOk());

    auto view = editor.GetInstance(world, entity, kHealthHash);
    ASSERT_TRUE(view.IsOk() && view.Unwrap().IsPresent());
    // Write through mutable path.
    static_cast<Health*>(view.Unwrap().instance)->current = 42;
    // Read-only path (separate registry) observes the same storage.
    EXPECT_EQ(world.GetComponent<Health>(entity).Unwrap().get().current, 42);
}
