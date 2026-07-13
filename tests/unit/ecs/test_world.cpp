#include "engine/ecs/world.h"

#include "engine/core/time/simulation_step.h"

#include <gtest/gtest.h>
#include <limits>
#include <string>

using namespace duct::ecs;
using duct::ErrorCode;
using duct::time::SimulationStep;

// Test components — pure data, no logic
struct Position {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Velocity {
    float vx = 0.0f;
    float vy = 0.0f;
    float vz = 0.0f;
};

struct Health {
    int hp = 100;
};

// Test 1: Create entity returns non-null handle
TEST(World, CreateEntity) {
    World w;
    auto e = w.CreateEntity();
    ASSERT_TRUE(!e.IsNull());
    ASSERT_TRUE(e.index >= 1);
}

// Test 2: Created entity is valid
TEST(World, EntityValidAfterCreate) {
    World w;
    auto e = w.CreateEntity();
    ASSERT_TRUE(w.IsEntityValid(e));
}

// Test 3: Destroyed entity is invalid
TEST(World, EntityInvalidAfterDestroy) {
    World w;
    auto e = w.CreateEntity();
    ASSERT_TRUE(w.DestroyEntity(e).IsOk());
    ASSERT_TRUE(!w.IsEntityValid(e));
}

// Test 4: Add and get component
TEST(World, AddGetComponent) {
    World w;
    auto e = w.CreateEntity();

    auto res = w.AddComponent<Position>(e, 1.0f, 2.0f, 3.0f);
    ASSERT_TRUE(res.IsOk());

    auto getRes = w.GetComponent<Position>(e);
    ASSERT_TRUE(getRes.IsOk());
    auto& pos = getRes.Unwrap().get();
    ASSERT_TRUE(pos.x == 1.0f);
    ASSERT_TRUE(pos.y == 2.0f);
    ASSERT_TRUE(pos.z == 3.0f);
}

// Test 5: HasComponent returns correct results
TEST(World, HasComponent) {
    World w;
    auto e = w.CreateEntity();
    ASSERT_TRUE(!w.HasComponent<Position>(e));

    ASSERT_TRUE(w.AddComponent<Position>(e).IsOk());
    ASSERT_TRUE(w.HasComponent<Position>(e));
    ASSERT_TRUE(!w.HasComponent<Velocity>(e));
}

// Test 6: Remove component
TEST(World, RemoveComponent) {
    World w;
    auto e = w.CreateEntity();
    ASSERT_TRUE(w.AddComponent<Position>(e).IsOk());
    ASSERT_TRUE(w.HasComponent<Position>(e));

    ASSERT_TRUE(w.RemoveComponent<Position>(e).IsOk());
    ASSERT_TRUE(!w.HasComponent<Position>(e));
}

// Test 7: GetComponent returns error when component missing
TEST(World, GetMissingComponent) {
    World w;
    auto e = w.CreateEntity();
    auto res = w.GetComponent<Position>(e);
    ASSERT_TRUE(res.IsErr());
    ASSERT_TRUE(res.GetError().Code() == ErrorCode::ComponentRequired);
}

// Test 8: AddComponent returns error for duplicate
TEST(World, AddDuplicateComponent) {
    World w;
    auto e = w.CreateEntity();
    ASSERT_TRUE(w.AddComponent<Position>(e).IsOk());
    auto res = w.AddComponent<Position>(e);
    ASSERT_TRUE(res.IsErr());
    ASSERT_TRUE(res.GetError().Code() == ErrorCode::AlreadyExists);
}

// Test 9: Operations on Null entity return errors
TEST(World, NullEntityOperations) {
    World w;
    auto nullH = EntityHandle::Null();

    auto destroyRes = w.DestroyEntity(nullH);
    ASSERT_TRUE(destroyRes.IsErr());
    ASSERT_TRUE(destroyRes.GetError().Code() == ErrorCode::EntityNotFound);

    auto addRes = w.AddComponent<Position>(nullH, 0.0f, 0.0f, 0.0f);
    ASSERT_TRUE(addRes.IsErr());
    ASSERT_TRUE(addRes.GetError().Code() == ErrorCode::EntityNotFound);

    auto getRes = w.GetComponent<Position>(nullH);
    ASSERT_TRUE(getRes.IsErr());
    ASSERT_TRUE(getRes.GetError().Code() == ErrorCode::EntityNotFound);

    auto removeRes = w.RemoveComponent<Position>(nullH);
    ASSERT_TRUE(removeRes.IsErr());
    ASSERT_TRUE(removeRes.GetError().Code() == ErrorCode::EntityNotFound);

    ASSERT_TRUE(!w.IsEntityValid(nullH));
    ASSERT_TRUE(!w.HasComponent<Position>(nullH));
}

// Test 10: Operations on destroyed entity return errors
TEST(World, DestroyedEntityOperations) {
    World w;
    auto e = w.CreateEntity();
    ASSERT_TRUE(w.DestroyEntity(e).IsOk());

    auto addRes = w.AddComponent<Position>(e, 0.0f, 0.0f, 0.0f);
    ASSERT_TRUE(addRes.IsErr());
    ASSERT_TRUE(addRes.GetError().Code() == ErrorCode::EntityNotFound);

    auto getRes = w.GetComponent<Position>(e);
    ASSERT_TRUE(getRes.IsErr());
    ASSERT_TRUE(getRes.GetError().Code() == ErrorCode::EntityNotFound);

    auto destroyRes = w.DestroyEntity(e);
    ASSERT_TRUE(destroyRes.IsErr());
    ASSERT_TRUE(destroyRes.GetError().Code() == ErrorCode::EntityNotFound);

    ASSERT_TRUE(!w.IsEntityValid(e));
}

// Test 11: Remove non-existent component returns error
TEST(World, RemoveMissingComponent) {
    World w;
    auto e = w.CreateEntity();
    auto res = w.RemoveComponent<Position>(e);
    ASSERT_TRUE(res.IsErr());
    ASSERT_TRUE(res.GetError().Code() == ErrorCode::ComponentRequired);
}

// Test 12: Index 0 entity with generation > 0 is treated as invalid
TEST(World, IndexZeroWithGeneration) {
    World w;
    EntityHandle h{.index = 0, .generation = 5};
    ASSERT_TRUE(!w.IsEntityValid(h));

    auto res = w.DestroyEntity(h);
    ASSERT_TRUE(res.IsErr());
    ASSERT_TRUE(res.GetError().Code() == ErrorCode::EntityNotFound);
}

// Test 13: Out-of-range handle bits do not alias a live EnTT entity
TEST(World, OutOfRangeHandleDoesNotAliasLiveEntity) {
    World w;
    auto e = w.CreateEntity();
    ASSERT_TRUE(w.AddComponent<Position>(e, 1.0f, 2.0f, 3.0f).IsOk());

    using Traits = entt::entt_traits<entt::entity>;

    constexpr auto kMaxHandleIndex = static_cast<std::uint64_t>(Traits::entity_mask) + 1ULL;
    if constexpr (kMaxHandleIndex <
                  static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max())) {
        EntityHandle invalidIndex{
            .index = static_cast<std::uint32_t>(kMaxHandleIndex + 1ULL),
            .generation = e.generation,
        };
        ASSERT_TRUE(!w.IsEntityValid(invalidIndex));
        auto res = w.GetComponent<Position>(invalidIndex);
        ASSERT_TRUE(res.IsErr());
        ASSERT_TRUE(res.GetError().Code() == ErrorCode::EntityNotFound);
    }

    constexpr auto kMaxGeneration = static_cast<std::uint64_t>(Traits::version_mask);
    if constexpr (kMaxGeneration <
                  static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max())) {
        EntityHandle invalidGeneration{
            .index = e.index,
            .generation = static_cast<std::uint32_t>(kMaxGeneration + 1ULL),
        };
        ASSERT_TRUE(!w.IsEntityValid(invalidGeneration));
        auto res = w.GetComponent<Position>(invalidGeneration);
        ASSERT_TRUE(res.IsErr());
        ASSERT_TRUE(res.GetError().Code() == ErrorCode::EntityNotFound);
    }
}

// Test 13: Singleton set and get
TEST(World, Singleton) {
    World w;
    auto& config = w.SetSingleton<Health>(200);
    ASSERT_TRUE(config.hp == 200);

    auto getRes = w.GetSingleton<Health>();
    ASSERT_TRUE(getRes.IsOk());
    ASSERT_TRUE(getRes.Unwrap().get().hp == 200);

    // Modify singleton
    getRes.Unwrap().get().hp = 300;

    auto getRes2 = w.GetSingleton<Health>();
    ASSERT_TRUE(getRes2.Unwrap().get().hp == 300);
}

// Test 14: SetSingleton overwrites existing singleton
TEST(World, SetSingletonOverwrite) {
    World w;
    auto& first = w.SetSingleton<Health>(100);
    ASSERT_TRUE(first.hp == 100);

    // Re-set should overwrite, not keep old value
    auto& second = w.SetSingleton<Health>(200);
    ASSERT_TRUE(second.hp == 200);

    // Verify through GetSingleton
    auto getRes = w.GetSingleton<Health>();
    ASSERT_TRUE(getRes.IsOk());
    ASSERT_TRUE(getRes.Unwrap().get().hp == 200);
}

TEST(World, GetOrCreateSingletonCreatesMissingSingleton) {
    World w;
    auto& config = w.GetOrCreateSingleton<Health>(200);
    EXPECT_EQ(config.hp, 200);

    auto getRes = w.GetSingleton<Health>();
    ASSERT_TRUE(getRes.IsOk());
    EXPECT_EQ(getRes.Unwrap().get().hp, 200);
}

TEST(World, GetOrCreateSingletonDoesNotResetExistingSingleton) {
    World w;
    auto& first = w.GetOrCreateSingleton<Health>(100);
    first.hp = 350;

    auto& second = w.GetOrCreateSingleton<Health>(200);
    EXPECT_EQ(&first, &second);
    EXPECT_EQ(second.hp, 350);
}

TEST(World, GetOrCreateSingletonPreservesSimulationStepFieldLifecycles) {
    World world;
    {
        auto& step = world.GetOrCreateSingleton<SimulationStep>();
        step.fixedDeltaSeconds = 1.0F / 120.0F;
        step.tick = 41U;
    }
    {
        auto& step = world.GetOrCreateSingleton<SimulationStep>();
        step.interpolationAlpha = 0.25F;
    }

    auto& step = world.GetOrCreateSingleton<SimulationStep>();
    EXPECT_FLOAT_EQ(step.fixedDeltaSeconds, 1.0F / 120.0F);
    EXPECT_EQ(step.tick, 41U);
    EXPECT_FLOAT_EQ(step.interpolationAlpha, 0.25F);
}

// Test 15: GetSingleton on missing singleton returns error
TEST(World, GetMissingSingleton) {
    World w;
    auto res = w.GetSingleton<Health>();
    ASSERT_TRUE(res.IsErr());
    ASSERT_TRUE(res.GetError().Code() == ErrorCode::ComponentRequired);
}

// Test 15: ForEachEntityWith iterates entities with components
TEST(World, ForEachEntityWith) {
    World w;

    auto e1 = w.CreateEntity();
    (void)w.AddComponent<Position>(e1, 1.0f, 0.0f, 0.0f);
    (void)w.AddComponent<Velocity>(e1, 1.0f, 0.0f, 0.0f);

    auto e2 = w.CreateEntity();
    (void)w.AddComponent<Position>(e2, 2.0f, 0.0f, 0.0f);
    (void)w.AddComponent<Velocity>(e2, 2.0f, 0.0f, 0.0f);

    // Entity with position only (no velocity) should be excluded
    auto e3 = w.CreateEntity();
    (void)w.AddComponent<Position>(e3, 3.0f, 0.0f, 0.0f);

    int count = 0;
    w.ForEachEntityWith<Position, Velocity>(
        [&count](EntityHandle e, Position& /*pos*/, Velocity& /*vel*/) {
            ASSERT_TRUE(!e.IsNull());
            ASSERT_TRUE(e.index >= 1);
            ++count;
        });
    ASSERT_TRUE(count == 2);
}

// Test 16: ForEachEntityWith const version
TEST(World, ForEachEntityWithConst) {
    World w;
    auto e = w.CreateEntity();
    (void)w.AddComponent<Position>(e, 1.0f, 2.0f, 3.0f);

    const World& cw = w;
    int count = 0;
    cw.ForEachEntityWith<const Position>([&count](EntityHandle /*e*/, const Position& pos) {
        ASSERT_TRUE(pos.x == 1.0f);
        ++count;
    });
    ASSERT_TRUE(count == 1);
}

// Test 17: ForEachEntityWith callback receives EntityHandle not entt::entity
TEST(World, ForEachEntityWithCallbackReceivesEntityHandle) {
    World w;
    auto e = w.CreateEntity();
    (void)w.AddComponent<Position>(e, 5.0f, 0.0f, 0.0f);

    w.ForEachEntityWith<Position>([](EntityHandle h, Position&) {
        static_assert(std::is_same_v<decltype(h), EntityHandle>,
                      "ForEachEntityWith callback must receive EntityHandle, not entt::entity");
        ASSERT_TRUE(h.index >= 1);
    });
}

// Test 18: Clear removes all entities
TEST(World, Clear) {
    World w;
    auto e1 = w.CreateEntity();
    auto e2 = w.CreateEntity();
    ASSERT_TRUE(w.GetEntityCount() == 2);

    w.Clear();
    ASSERT_TRUE(w.GetEntityCount() == 0);
    ASSERT_TRUE(!w.IsEntityValid(e1));
    ASSERT_TRUE(!w.IsEntityValid(e2));
}

// Test 19: Move construction
TEST(World, MoveConstruction) {
    World w1;
    auto e = w1.CreateEntity();
    ASSERT_TRUE(w1.AddComponent<Position>(e, 1.0f, 2.0f, 3.0f).IsOk());

    World w2(std::move(w1));
    // w2 should still have the entity
    ASSERT_TRUE(w2.IsEntityValid(e));
    auto res = w2.GetComponent<Position>(e);
    ASSERT_TRUE(res.IsOk());
    ASSERT_TRUE(res.Unwrap().get().x == 1.0f);
}

// Test 20: Move assignment
TEST(World, MoveAssignment) {
    World w1;
    auto e = w1.CreateEntity();
    ASSERT_TRUE(w1.AddComponent<Health>(e, 50).IsOk());

    World w2;
    w2 = std::move(w1);

    ASSERT_TRUE(w2.IsEntityValid(e));
    auto res = w2.GetComponent<Health>(e);
    ASSERT_TRUE(res.IsOk());
    ASSERT_TRUE(res.Unwrap().get().hp == 50);
}

// Test 21: GetEntityCount returns correct count
TEST(World, GetEntityCount) {
    World w;
    ASSERT_TRUE(w.GetEntityCount() == 0);

    auto e1 = w.CreateEntity();
    ASSERT_TRUE(w.GetEntityCount() == 1);

    auto e2 = w.CreateEntity();
    ASSERT_TRUE(w.GetEntityCount() == 2);
    ASSERT_TRUE(w.IsEntityValid(e2));

    (void)w.DestroyEntity(e1);
    ASSERT_TRUE(w.GetEntityCount() == 1);
}

// Test 22: Component data on multiple entities
TEST(World, MultipleEntitiesDifferentComponents) {
    World w;
    auto e1 = w.CreateEntity();
    (void)w.AddComponent<Position>(e1, 0.0f, 0.0f, 0.0f);

    auto e2 = w.CreateEntity();
    (void)w.AddComponent<Position>(e2, 10.0f, 10.0f, 10.0f);
    (void)w.AddComponent<Health>(e2, 200);

    auto pos1 = w.GetComponent<Position>(e1).Unwrap().get();
    ASSERT_TRUE(pos1.x == 0.0f);

    auto pos2 = w.GetComponent<Position>(e2).Unwrap().get();
    ASSERT_TRUE(pos2.x == 10.0f);
    ASSERT_TRUE(w.HasComponent<Health>(e2));
    ASSERT_TRUE(!w.HasComponent<Health>(e1));
}

// Test 23: Const GetComponent returns const reference
TEST(World, ConstGetComponent) {
    World w;
    auto e = w.CreateEntity();
    (void)w.AddComponent<Position>(e, 1.0f, 2.0f, 3.0f);

    const World& cw = w;
    auto res = cw.GetComponent<Position>(e);
    ASSERT_TRUE(res.IsOk());
    const auto& pos = res.Unwrap().get();
    ASSERT_TRUE(pos.x == 1.0f);
    // Would not compile: pos.x = 5.0f;
    (void)pos;
}

// Test 24: Const GetSingleton returns const reference
TEST(World, ConstGetSingleton) {
    World w;
    w.SetSingleton<Health>(100);

    const World& cw = w;
    auto res = cw.GetSingleton<Health>();
    ASSERT_TRUE(res.IsOk());
    const auto& h = res.Unwrap().get();
    ASSERT_TRUE(h.hp == 100);
}

// Test 25: TryGetComponent returns pointer for present component
TEST(World, TryGetComponent) {
    World w;
    auto e = w.CreateEntity();
    (void)w.AddComponent<Position>(e, 1.0f, 2.0f, 3.0f);

    auto* pos = w.TryGetComponent<Position>(e);
    ASSERT_TRUE(pos != nullptr);
    ASSERT_TRUE(pos->x == 1.0f);
    ASSERT_TRUE(pos->y == 2.0f);
    ASSERT_TRUE(pos->z == 3.0f);

    // Modify through pointer
    pos->x = 10.0f;
    auto* pos2 = w.TryGetComponent<Position>(e);
    ASSERT_TRUE(pos2->x == 10.0f);
}

// Test 26: TryGetComponent returns nullptr for missing component
TEST(World, TryGetComponentMissing) {
    World w;
    auto e = w.CreateEntity();

    auto* pos = w.TryGetComponent<Position>(e);
    ASSERT_TRUE(pos == nullptr);
}

// Test 27: TryGetComponent returns nullptr for null handle
TEST(World, TryGetComponentNullHandle) {
    World w;
    auto* pos = w.TryGetComponent<Position>(EntityHandle::Null());
    ASSERT_TRUE(pos == nullptr);
}

// Test 28: TryGetComponent returns nullptr for destroyed entity
TEST(World, TryGetComponentDestroyed) {
    World w;
    auto e = w.CreateEntity();
    (void)w.AddComponent<Position>(e);
    (void)w.DestroyEntity(e);

    auto* pos = w.TryGetComponent<Position>(e);
    ASSERT_TRUE(pos == nullptr);
}

// Test 29: Const TryGetComponent returns const pointer
TEST(World, ConstTryGetComponent) {
    World w;
    auto e = w.CreateEntity();
    (void)w.AddComponent<Position>(e, 1.0f, 2.0f, 3.0f);

    const World& cw = w;
    const auto* pos = cw.TryGetComponent<Position>(e);
    ASSERT_TRUE(pos != nullptr);
    ASSERT_TRUE(pos->x == 1.0f);
}

// Test 30: HasAllComponents returns true when all components present
TEST(World, HasAllComponents) {
    World w;
    auto e = w.CreateEntity();
    (void)w.AddComponent<Position>(e);
    (void)w.AddComponent<Velocity>(e);

    bool hasPosVel = w.HasAllComponents<Position, Velocity>(e);
    ASSERT_TRUE(hasPosVel);
    bool hasPos = w.HasAllComponents<Position>(e);
    ASSERT_TRUE(hasPos);
    bool hasAllThree = w.HasAllComponents<Position, Velocity, Health>(e);
    ASSERT_TRUE(!hasAllThree);
}

// Test 31: HasAllComponents returns false for null/invalid handles
TEST(World, HasAllComponentsNullInvalid) {
    World w;
    auto e = w.CreateEntity();
    (void)w.AddComponent<Position>(e);
    (void)w.DestroyEntity(e);

    bool nullResult = w.HasAllComponents<Position>(EntityHandle::Null());
    ASSERT_TRUE(!nullResult);
    bool destroyedResult = w.HasAllComponents<Position>(e);
    ASSERT_TRUE(!destroyedResult);
}
