#include "engine/ecs/component_snapshot.h"

#include <gtest/gtest.h>

#include <array>
#include <memory>
#include <type_traits>

namespace {

struct CopyableComponent {
    int value = 0;
};

struct OtherCopyableComponent {
    int value = 0;
};

struct NonCopyableComponent {
    explicit NonCopyableComponent(int initialValue) : value(initialValue) {}

    NonCopyableComponent(const NonCopyableComponent&) = delete;
    auto operator=(const NonCopyableComponent&) -> NonCopyableComponent& = delete;
    NonCopyableComponent(NonCopyableComponent&&) noexcept = default;
    auto operator=(NonCopyableComponent&&) noexcept -> NonCopyableComponent& = default;

    int value = 0;
};

struct NonCopyableSnapshot {
    int value = 0;
};

} // namespace

static_assert(!std::is_copy_constructible_v<duct::ecs::ErasedComponentBlob>);
static_assert(std::is_move_constructible_v<duct::ecs::ErasedComponentBlob>);

TEST(ComponentSnapshot, ForEachComponentOnEntityReportsCopyableInstance) {
    duct::ecs::World world;
    const auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<CopyableComponent>(entity, 42).IsOk());

    std::size_t visits = 0;
    auto result = world.ForEachComponentOnEntity(
        entity, [&visits](const duct::ecs::ComponentPresence& presence) -> duct::Result<void> {
            ++visits;
            EXPECT_EQ(presence.type, duct::ecs::ComponentTypeIdOf<CopyableComponent>());
            EXPECT_NE(presence.instance, nullptr);
            const auto& component = *static_cast<const CopyableComponent*>(presence.instance);
            EXPECT_EQ(component.value, 42);
            return duct::Result<void>::Ok();
        });

    ASSERT_TRUE(result.IsOk());
    EXPECT_EQ(visits, 1U);
}

TEST(ComponentSnapshot, ForEachComponentOnEntitySkipsSingletons) {
    duct::ecs::World world;
    const auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<CopyableComponent>(entity, 7).IsOk());
    world.SetSingleton<OtherCopyableComponent>(9);

    std::size_t visits = 0;
    auto result = world.ForEachComponentOnEntity(
        entity, [&visits](const duct::ecs::ComponentPresence& presence) -> duct::Result<void> {
            ++visits;
            EXPECT_NE(presence.type, duct::ecs::ComponentTypeIdOf<OtherCopyableComponent>());
            return duct::Result<void>::Ok();
        });

    ASSERT_TRUE(result.IsOk());
    EXPECT_EQ(visits, 1U);
}

TEST(ComponentSnapshot, ForEachComponentOnEntityInvalidEntityErrors) {
    duct::ecs::World world;
    auto result = world.ForEachComponentOnEntity(
        duct::ecs::EntityHandle::Null(),
        [](const duct::ecs::ComponentPresence&) -> duct::Result<void> {
            return duct::Result<void>::Ok();
        });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::EntityNotFound);
}

TEST(ComponentSnapshot, DestroyEntitiesRejectsInvalidHandleWithoutMutation) {
    duct::ecs::World world;
    const auto first = world.CreateEntity();
    const auto second = world.CreateEntity();
    const auto invalid = duct::ecs::EntityHandle::Null();
    const std::array entities{first, invalid, second};

    auto result = world.DestroyEntities(entities);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::EntityNotFound);
    EXPECT_EQ(world.GetEntityCount(), 2U);
    EXPECT_TRUE(world.IsEntityValid(first));
    EXPECT_TRUE(world.IsEntityValid(second));
}

TEST(ComponentSnapshot, DestroyEntitiesRejectsDuplicateWithoutMutation) {
    duct::ecs::World world;
    const auto first = world.CreateEntity();
    const auto second = world.CreateEntity();
    const std::array entities{first, first};

    auto result = world.DestroyEntities(entities);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_EQ(world.GetEntityCount(), 2U);
    EXPECT_TRUE(world.IsEntityValid(first));
    EXPECT_TRUE(world.IsEntityValid(second));
}

TEST(ComponentSnapshot, DestroyEntitiesCommitsWholeValidatedBatch) {
    duct::ecs::World world;
    const auto first = world.CreateEntity();
    const auto second = world.CreateEntity();
    const auto third = world.CreateEntity();
    const std::array entities{first, third};

    auto result = world.DestroyEntities(entities);

    ASSERT_TRUE(result.IsOk());
    EXPECT_EQ(world.GetEntityCount(), 1U);
    EXPECT_FALSE(world.IsEntityValid(first));
    EXPECT_TRUE(world.IsEntityValid(second));
    EXPECT_FALSE(world.IsEntityValid(third));
}

TEST(ComponentSnapshot, SnapshotRegistryRoundTripsCopyableComponent) {
    duct::ecs::World world;
    const auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<CopyableComponent>(entity, 17).IsOk());

    duct::ecs::ComponentSnapshotRegistry registry;
    ASSERT_TRUE(registry.RegisterCopyable<CopyableComponent>().IsOk());
    const auto type = duct::ecs::ComponentTypeIdOf<CopyableComponent>();
    auto clone = registry.Clone(type, world.TryGetComponent<CopyableComponent>(entity));
    ASSERT_TRUE(clone.IsOk());

    world.TryGetComponent<CopyableComponent>(entity)->value = 99;
    auto restore = registry.Restore(world, entity, clone.Unwrap());

    ASSERT_TRUE(restore.IsOk());
    ASSERT_NE(world.TryGetComponent<CopyableComponent>(entity), nullptr);
    EXPECT_EQ(world.TryGetComponent<CopyableComponent>(entity)->value, 17);
}

TEST(ComponentSnapshot, SnapshotRegistrySupportsCustomNonCopyableCodec) {
    duct::ecs::World world;
    const auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<NonCopyableComponent>(entity, 31).IsOk());

    duct::ecs::ComponentSnapshotRegistry registry;
    auto registerResult = registry.Register<NonCopyableComponent, NonCopyableSnapshot>(
        "NonCopyableComponent",
        [](const NonCopyableComponent& component) -> duct::Result<NonCopyableSnapshot> {
            return duct::Result<NonCopyableSnapshot>::Ok(NonCopyableSnapshot{component.value});
        },
        [](duct::ecs::World& target, duct::ecs::EntityHandle targetEntity,
           const NonCopyableSnapshot& snapshot) -> duct::Result<void> {
            auto* component = target.TryGetComponent<NonCopyableComponent>(targetEntity);
            if (component == nullptr) {
                return duct::Result<void>::Err(duct::ErrorCode::ComponentRequired,
                                               "Non-copyable component is missing",
                                               duct::ErrorSubsystem::ECS);
            }
            component->value = snapshot.value;
            return duct::Result<void>::Ok();
        });
    ASSERT_TRUE(registerResult.IsOk());

    const auto type = duct::ecs::ComponentTypeIdOf<NonCopyableComponent>();
    auto clone = registry.Clone(type, world.TryGetComponent<NonCopyableComponent>(entity));
    ASSERT_TRUE(clone.IsOk());
    world.TryGetComponent<NonCopyableComponent>(entity)->value = 99;

    ASSERT_TRUE(registry.Restore(world, entity, clone.Unwrap()).IsOk());
    ASSERT_NE(world.TryGetComponent<NonCopyableComponent>(entity), nullptr);
    EXPECT_EQ(world.TryGetComponent<NonCopyableComponent>(entity)->value, 31);
}

TEST(ComponentSnapshot, SnapshotRegistryRejectsNonCopyableConvenienceRegistration) {
    duct::ecs::ComponentSnapshotRegistry registry;

    auto result = registry.RegisterCopyable<NonCopyableComponent>();

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ComponentSnapshot, SnapshotRegistryRejectsDuplicateType) {
    duct::ecs::ComponentSnapshotRegistry registry;
    ASSERT_TRUE(registry.RegisterCopyable<CopyableComponent>().IsOk());

    auto result = registry.Register<CopyableComponent, CopyableComponent>(
        "different diagnostic",
        [](const CopyableComponent& component) -> duct::Result<CopyableComponent> {
            return duct::Result<CopyableComponent>::Ok(component);
        },
        [](duct::ecs::World&, duct::ecs::EntityHandle,
           const CopyableComponent&) -> duct::Result<void> { return duct::Result<void>::Ok(); });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::AlreadyExists);
}

TEST(ComponentSnapshot, SnapshotRegistryReportsRegisteredDiagnosticName) {
    duct::ecs::ComponentSnapshotRegistry registry;
    ASSERT_TRUE(registry.RegisterCopyable<CopyableComponent>().IsOk());

    const auto diagnosticName =
        registry.GetDiagnosticName(duct::ecs::ComponentTypeIdOf<CopyableComponent>());

    ASSERT_TRUE(diagnosticName.has_value());
    EXPECT_EQ(*diagnosticName, duct::ecs::detail::ComponentDiagnosticName<CopyableComponent>());
}

TEST(ComponentSnapshot, SnapshotRegistryUnknownTypeErrors) {
    duct::ecs::ComponentSnapshotRegistry registry;

    auto clone = registry.Clone(duct::ecs::ComponentTypeIdOf<CopyableComponent>(), nullptr);

    ASSERT_TRUE(clone.IsErr());
    EXPECT_EQ(clone.GetError().Code(), duct::ErrorCode::ComponentTypeNotFound);
    EXPECT_FALSE(registry.Contains(duct::ecs::ComponentTypeIdOf<CopyableComponent>()));
}

TEST(ComponentSnapshot, SnapshotRegistryUsesExistingEcsComponentIdentity) {
    duct::ecs::World world;
    const auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<CopyableComponent>(entity, 5).IsOk());

    duct::ecs::ComponentSnapshotRegistry registry;
    ASSERT_TRUE(registry.RegisterCopyable<CopyableComponent>().IsOk());
    const auto expectedType = duct::ecs::ComponentTypeIdOf<CopyableComponent>();
    ASSERT_TRUE(registry.Contains(expectedType));

    std::size_t matchingPresences = 0;
    ASSERT_TRUE(world
                    .ForEachComponentOnEntity(
                        entity,
                        [&matchingPresences, expectedType](
                            const duct::ecs::ComponentPresence& presence) -> duct::Result<void> {
                            if (presence.type == expectedType) {
                                ++matchingPresences;
                            }
                            return duct::Result<void>::Ok();
                        })
                    .IsOk());

    EXPECT_EQ(matchingPresences, 1U);
}

TEST(ComponentSnapshot, WorldClearRemovesEntitiesAndPreservesSingletons) {
    duct::ecs::World world;
    const auto first = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<CopyableComponent>(first, 1).IsOk());
    world.SetSingleton<OtherCopyableComponent>(2);

    world.Clear();

    EXPECT_EQ(world.GetEntityCount(), 0U);
    EXPECT_FALSE(world.IsEntityValid(first));
    const auto singleton = world.GetSingleton<OtherCopyableComponent>();
    ASSERT_TRUE(singleton.IsOk());
    EXPECT_EQ(singleton.Unwrap().get().value, 2);
}

TEST(ComponentSnapshot, WorldClearRetainsComponentMetadata) {
    duct::ecs::World world;
    const auto first = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<CopyableComponent>(first, 1).IsOk());

    world.Clear();

    const auto second = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<CopyableComponent>(second, 3).IsOk());
    std::size_t visits = 0;
    ASSERT_TRUE(world
                    .ForEachComponentOnEntity(
                        second,
                        [&visits](const duct::ecs::ComponentPresence&) -> duct::Result<void> {
                            ++visits;
                            return duct::Result<void>::Ok();
                        })
                    .IsOk());
    EXPECT_EQ(visits, 1U);
}

TEST(ComponentSnapshot, WorldMoveConstructionRetainsComponentMetadata) {
    duct::ecs::World source;
    const auto entity = source.CreateEntity();
    ASSERT_TRUE(source.AddComponent<CopyableComponent>(entity, 11).IsOk());

    duct::ecs::World destination(std::move(source));

    std::size_t visits = 0;
    ASSERT_TRUE(destination
                    .ForEachComponentOnEntity(
                        entity,
                        [&visits](const duct::ecs::ComponentPresence&) -> duct::Result<void> {
                            ++visits;
                            return duct::Result<void>::Ok();
                        })
                    .IsOk());
    EXPECT_EQ(visits, 1U);
}

TEST(ComponentSnapshot, WorldMoveAssignmentRetainsComponentMetadata) {
    duct::ecs::World source;
    const auto entity = source.CreateEntity();
    ASSERT_TRUE(source.AddComponent<CopyableComponent>(entity, 13).IsOk());

    duct::ecs::World destination;
    destination = std::move(source);

    std::size_t visits = 0;
    ASSERT_TRUE(destination
                    .ForEachComponentOnEntity(
                        entity,
                        [&visits](const duct::ecs::ComponentPresence&) -> duct::Result<void> {
                            ++visits;
                            return duct::Result<void>::Ok();
                        })
                    .IsOk());
    EXPECT_EQ(visits, 1U);
}
