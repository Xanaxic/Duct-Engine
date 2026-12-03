// Unit tests for ecs::ComponentInspectorRegistry (spec §E4-B).
//
// Verifies the read-only type-erased access contract:
//   - registered type returns a borrowed pointer whose fields match the instance
//   - unregistered type hash -> Err(ComponentTypeNotFound)
//   - valid entity without the component -> Ok(empty view), not an error
//   - invalid/stale entity -> Err(EntityNotFound) propagated
//   - duplicate registration is rejected

#include "engine/ecs/component_inspector_registry.h"
#include "engine/ecs/world.h"

#include "engine/core/error/error_code.h"

#include <cstdint>
#include <gtest/gtest.h>

using namespace duct;
using duct::ecs::ComponentInspectorRegistry;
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

TEST(ComponentInspectorRegistry, RegisteredTypeReturnsMatchingInstance) {
    World world;
    ComponentInspectorRegistry inspector;
    ASSERT_TRUE(inspector.RegisterComponent<Health>(kHealthHash).IsOk());

    auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<Health>(entity, Health{.current = 7, .max = 10}).IsOk());

    auto view = inspector.GetInstance(world, entity, kHealthHash);
    ASSERT_TRUE(view.IsOk());
    ASSERT_TRUE(view.Unwrap().IsPresent());
    EXPECT_EQ(view.Unwrap().typeHash, kHealthHash);

    const auto* health = static_cast<const Health*>(view.Unwrap().instance);
    ASSERT_NE(health, nullptr);
    EXPECT_EQ(health->current, 7);
    EXPECT_EQ(health->max, 10);
}

TEST(ComponentInspectorRegistry, RegisteredDefaultIsIndependentOfWorldInstances) {
    struct Exposure {
        float compensation = 1.25F;
    };
    ComponentInspectorRegistry inspector;
    ASSERT_TRUE(inspector.RegisterComponent<Exposure>(kHealthHash).IsOk());
    const auto* defaults = static_cast<const Exposure*>(inspector.GetDefaultInstance(kHealthHash));
    ASSERT_NE(defaults, nullptr);
    EXPECT_FLOAT_EQ(defaults->compensation, Exposure{}.compensation);
    EXPECT_EQ(inspector.GetDefaultInstance(kTagHash), nullptr);
    World world;
    const auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<Exposure>(entity, Exposure{3.0F}).IsOk());
    const auto instance = inspector.GetInstance(world, entity, kHealthHash);
    ASSERT_TRUE(instance.IsOk());
    EXPECT_NE(instance.Unwrap().instance, defaults);
    EXPECT_FLOAT_EQ(defaults->compensation, 1.25F);
}

TEST(ComponentInspectorRegistry, UnregisteredTypeReturnsComponentTypeNotFound) {
    World world;
    ComponentInspectorRegistry inspector;
    auto entity = world.CreateEntity();

    auto view = inspector.GetInstance(world, entity, kHealthHash); // never registered
    ASSERT_TRUE(view.IsErr());
    EXPECT_EQ(view.GetError().Code(), ErrorCode::ComponentTypeNotFound);
}

TEST(ComponentInspectorRegistry, ValidEntityWithoutComponentReturnsEmptyView) {
    World world;
    ComponentInspectorRegistry inspector;
    ASSERT_TRUE(inspector.RegisterComponent<Health>(kHealthHash).IsOk());

    auto entity = world.CreateEntity(); // exists, but has no Health
    auto view = inspector.GetInstance(world, entity, kHealthHash);
    ASSERT_TRUE(view.IsOk()) << "missing component must be Ok, not Err";
    EXPECT_FALSE(view.Unwrap().IsPresent());
    EXPECT_EQ(view.Unwrap().instance, nullptr);
}

TEST(ComponentInspectorRegistry, InvalidEntityPropagatesEntityNotFound) {
    World world;
    ComponentInspectorRegistry inspector;
    ASSERT_TRUE(inspector.RegisterComponent<Health>(kHealthHash).IsOk());

    auto entity = world.CreateEntity();
    ASSERT_TRUE(world.DestroyEntity(entity).IsOk()); // now stale

    auto view = inspector.GetInstance(world, entity, kHealthHash);
    ASSERT_TRUE(view.IsErr());
    EXPECT_EQ(view.GetError().Code(), ErrorCode::EntityNotFound);

    // A null handle is likewise not found.
    auto nullView = inspector.GetInstance(world, ecs::EntityHandle::Null(), kHealthHash);
    ASSERT_TRUE(nullView.IsErr());
    EXPECT_EQ(nullView.GetError().Code(), ErrorCode::EntityNotFound);
}

TEST(ComponentInspectorRegistry, DuplicateRegistrationRejected) {
    ComponentInspectorRegistry inspector;
    ASSERT_TRUE(inspector.RegisterComponent<Health>(kHealthHash).IsOk());
    auto again = inspector.RegisterComponent<Health>(kHealthHash);
    ASSERT_TRUE(again.IsErr());
    EXPECT_EQ(again.GetError().Code(), ErrorCode::AlreadyExists);
}

TEST(ComponentInspectorRegistry, ZeroHashAndEmptyAccessorRejected) {
    ComponentInspectorRegistry inspector;
    EXPECT_TRUE(inspector.RegisterComponent<Health>(0).IsErr());
    EXPECT_TRUE(inspector.RegisterAccessor(kTagHash, {}).IsErr());
}

TEST(ComponentInspectorRegistry, SeparateTypesResolveIndependently) {
    World world;
    ComponentInspectorRegistry inspector;
    ASSERT_TRUE(inspector.RegisterComponent<Health>(kHealthHash).IsOk());
    ASSERT_TRUE(inspector.RegisterComponent<Tag>(kTagHash).IsOk());
    EXPECT_EQ(inspector.GetCount(), 2u);

    auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<Tag>(entity, Tag{.value = 42}).IsOk());

    // Tag present, Health absent on the same entity.
    auto tagView = inspector.GetInstance(world, entity, kTagHash);
    ASSERT_TRUE(tagView.IsOk());
    ASSERT_TRUE(tagView.Unwrap().IsPresent());
    EXPECT_EQ(static_cast<const Tag*>(tagView.Unwrap().instance)->value, 42u);

    auto healthView = inspector.GetInstance(world, entity, kHealthHash);
    ASSERT_TRUE(healthView.IsOk());
    EXPECT_FALSE(healthView.Unwrap().IsPresent());
}

} // namespace
