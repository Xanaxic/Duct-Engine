#include "engine/ecs/world.h"

#include <cassert>
#include <limits>
#include <string>

using namespace duct::ecs;
using duct::ErrorCode;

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
static void TestCreateEntity() {
    World w;
    auto e = w.CreateEntity();
    assert(!e.IsNull());
    assert(e.index >= 1);
}

// Test 2: Created entity is valid
static void TestEntityValidAfterCreate() {
    World w;
    auto e = w.CreateEntity();
    assert(w.IsEntityValid(e));
}

// Test 3: Destroyed entity is invalid
static void TestEntityInvalidAfterDestroy() {
    World w;
    auto e = w.CreateEntity();
    assert(w.DestroyEntity(e).IsOk());
    assert(!w.IsEntityValid(e));
}

// Test 4: Add and get component
static void TestAddGetComponent() {
    World w;
    auto e = w.CreateEntity();

    auto res = w.AddComponent<Position>(e, 1.0f, 2.0f, 3.0f);
    assert(res.IsOk());

    auto getRes = w.GetComponent<Position>(e);
    assert(getRes.IsOk());
    auto& pos = getRes.Unwrap().get();
    assert(pos.x == 1.0f);
    assert(pos.y == 2.0f);
    assert(pos.z == 3.0f);
}

// Test 5: HasComponent returns correct results
static void TestHasComponent() {
    World w;
    auto e = w.CreateEntity();
    assert(!w.HasComponent<Position>(e));

    assert(w.AddComponent<Position>(e).IsOk());
    assert(w.HasComponent<Position>(e));
    assert(!w.HasComponent<Velocity>(e));
}

// Test 6: Remove component
static void TestRemoveComponent() {
    World w;
    auto e = w.CreateEntity();
    assert(w.AddComponent<Position>(e).IsOk());
    assert(w.HasComponent<Position>(e));

    assert(w.RemoveComponent<Position>(e).IsOk());
    assert(!w.HasComponent<Position>(e));
}

// Test 7: GetComponent returns error when component missing
static void TestGetMissingComponent() {
    World w;
    auto e = w.CreateEntity();
    auto res = w.GetComponent<Position>(e);
    assert(res.IsErr());
    assert(res.GetError() == ErrorCode::ComponentRequired);
}

// Test 8: AddComponent returns error for duplicate
static void TestAddDuplicateComponent() {
    World w;
    auto e = w.CreateEntity();
    assert(w.AddComponent<Position>(e).IsOk());
    auto res = w.AddComponent<Position>(e);
    assert(res.IsErr());
    assert(res.GetError() == ErrorCode::AlreadyExists);
}

// Test 9: Operations on Null entity return errors
static void TestNullEntityOperations() {
    World w;
    auto nullH = EntityHandle::Null();

    auto destroyRes = w.DestroyEntity(nullH);
    assert(destroyRes.IsErr());
    assert(destroyRes.GetError() == ErrorCode::EntityNotFound);

    auto addRes = w.AddComponent<Position>(nullH, 0.0f, 0.0f, 0.0f);
    assert(addRes.IsErr());
    assert(addRes.GetError() == ErrorCode::EntityNotFound);

    auto getRes = w.GetComponent<Position>(nullH);
    assert(getRes.IsErr());
    assert(getRes.GetError() == ErrorCode::EntityNotFound);

    auto removeRes = w.RemoveComponent<Position>(nullH);
    assert(removeRes.IsErr());
    assert(removeRes.GetError() == ErrorCode::EntityNotFound);

    assert(!w.IsEntityValid(nullH));
    assert(!w.HasComponent<Position>(nullH));
}

// Test 10: Operations on destroyed entity return errors
static void TestDestroyedEntityOperations() {
    World w;
    auto e = w.CreateEntity();
    assert(w.DestroyEntity(e).IsOk());

    auto addRes = w.AddComponent<Position>(e, 0.0f, 0.0f, 0.0f);
    assert(addRes.IsErr());
    assert(addRes.GetError() == ErrorCode::EntityNotFound);

    auto getRes = w.GetComponent<Position>(e);
    assert(getRes.IsErr());
    assert(getRes.GetError() == ErrorCode::EntityNotFound);

    auto destroyRes = w.DestroyEntity(e);
    assert(destroyRes.IsErr());
    assert(destroyRes.GetError() == ErrorCode::EntityNotFound);

    assert(!w.IsEntityValid(e));
}

// Test 11: Remove non-existent component returns error
static void TestRemoveMissingComponent() {
    World w;
    auto e = w.CreateEntity();
    auto res = w.RemoveComponent<Position>(e);
    assert(res.IsErr());
    assert(res.GetError() == ErrorCode::ComponentRequired);
}

// Test 12: Index 0 entity with generation > 0 is treated as invalid
static void TestIndexZeroWithGeneration() {
    World w;
    EntityHandle h{.index = 0, .generation = 5};
    assert(!w.IsEntityValid(h));

    auto res = w.DestroyEntity(h);
    assert(res.IsErr());
    assert(res.GetError() == ErrorCode::EntityNotFound);
}

// Test 13: Out-of-range handle bits do not alias a live EnTT entity
static void TestOutOfRangeHandleDoesNotAliasLiveEntity() {
    World w;
    auto e = w.CreateEntity();
    assert(w.AddComponent<Position>(e, 1.0f, 2.0f, 3.0f).IsOk());

    using Traits = entt::entt_traits<entt::entity>;

    constexpr auto kMaxHandleIndex =
        static_cast<std::uint64_t>(Traits::entity_mask) + 1ULL;
    if constexpr (kMaxHandleIndex <
                  static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max())) {
        EntityHandle invalidIndex{
            .index = static_cast<std::uint32_t>(kMaxHandleIndex + 1ULL),
            .generation = e.generation,
        };
        assert(!w.IsEntityValid(invalidIndex));
        auto res = w.GetComponent<Position>(invalidIndex);
        assert(res.IsErr());
        assert(res.GetError() == ErrorCode::EntityNotFound);
    }

    constexpr auto kMaxGeneration = static_cast<std::uint64_t>(Traits::version_mask);
    if constexpr (kMaxGeneration <
                  static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max())) {
        EntityHandle invalidGeneration{
            .index = e.index,
            .generation = static_cast<std::uint32_t>(kMaxGeneration + 1ULL),
        };
        assert(!w.IsEntityValid(invalidGeneration));
        auto res = w.GetComponent<Position>(invalidGeneration);
        assert(res.IsErr());
        assert(res.GetError() == ErrorCode::EntityNotFound);
    }
}

// Test 13: Singleton set and get
static void TestSingleton() {
    World w;
    auto& config = w.SetSingleton<Health>(200);
    assert(config.hp == 200);

    auto getRes = w.GetSingleton<Health>();
    assert(getRes.IsOk());
    assert(getRes.Unwrap().get().hp == 200);

    // Modify singleton
    getRes.Unwrap().get().hp = 300;

    auto getRes2 = w.GetSingleton<Health>();
    assert(getRes2.Unwrap().get().hp == 300);
}

// Test 14: SetSingleton overwrites existing singleton
static void TestSetSingletonOverwrite() {
    World w;
    auto& first = w.SetSingleton<Health>(100);
    assert(first.hp == 100);

    // Re-set should overwrite, not keep old value
    auto& second = w.SetSingleton<Health>(200);
    assert(second.hp == 200);

    // Verify through GetSingleton
    auto getRes = w.GetSingleton<Health>();
    assert(getRes.IsOk());
    assert(getRes.Unwrap().get().hp == 200);
}

// Test 15: GetSingleton on missing singleton returns error
static void TestGetMissingSingleton() {
    World w;
    auto res = w.GetSingleton<Health>();
    assert(res.IsErr());
    assert(res.GetError() == ErrorCode::ComponentRequired);
}

// Test 15: ForEach iterates entities with components
static void TestForEach() {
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
    w.ForEach<Position, Velocity>([&count](EntityHandle e, Position& /*pos*/, Velocity& /*vel*/) {
        assert(!e.IsNull());
        assert(e.index >= 1);
        ++count;
    });
    assert(count == 2);
}

// Test 16: ForEach const version
static void TestForEachConst() {
    World w;
    auto e = w.CreateEntity();
    (void)w.AddComponent<Position>(e,1.0f, 2.0f, 3.0f);

    const World& cw = w;
    int count = 0;
    cw.ForEach<const Position>([&count](EntityHandle /*e*/, const Position& pos) {
        assert(pos.x == 1.0f);
        ++count;
    });
    assert(count == 1);
}

// Test 17: ForEach callback receives EntityHandle not entt::entity
static void TestForEachCallbackReceivesEntityHandle() {
    World w;
    auto e = w.CreateEntity();
    (void)w.AddComponent<Position>(e,5.0f, 0.0f, 0.0f);

    w.ForEach<Position>([](EntityHandle h, Position&) {
        static_assert(std::is_same_v<decltype(h), EntityHandle>,
            "ForEach callback must receive EntityHandle, not entt::entity");
        assert(h.index >= 1);
    });
}

// Test 18: Clear removes all entities
static void TestClear() {
    World w;
    auto e1 = w.CreateEntity();
    auto e2 = w.CreateEntity();
    assert(w.GetEntityCount() == 2);

    w.Clear();
    assert(w.GetEntityCount() == 0);
    assert(!w.IsEntityValid(e1));
    assert(!w.IsEntityValid(e2));
}

// Test 19: Move construction
static void TestMoveConstruction() {
    World w1;
    auto e = w1.CreateEntity();
    assert(w1.AddComponent<Position>(e, 1.0f, 2.0f, 3.0f).IsOk());

    World w2(std::move(w1));
    // w2 should still have the entity
    assert(w2.IsEntityValid(e));
    auto res = w2.GetComponent<Position>(e);
    assert(res.IsOk());
    assert(res.Unwrap().get().x == 1.0f);
}

// Test 20: Move assignment
static void TestMoveAssignment() {
    World w1;
    auto e = w1.CreateEntity();
    assert(w1.AddComponent<Health>(e, 50).IsOk());

    World w2;
    w2 = std::move(w1);

    assert(w2.IsEntityValid(e));
    auto res = w2.GetComponent<Health>(e);
    assert(res.IsOk());
    assert(res.Unwrap().get().hp == 50);
}

// Test 21: GetEntityCount returns correct count
static void TestGetEntityCount() {
    World w;
    assert(w.GetEntityCount() == 0);

    auto e1 = w.CreateEntity();
    assert(w.GetEntityCount() == 1);

    auto e2 = w.CreateEntity();
    assert(w.GetEntityCount() == 2);

    (void)w.DestroyEntity(e1);
    assert(w.GetEntityCount() == 1);
}

// Test 22: Component data on multiple entities
static void TestMultipleEntitiesDifferentComponents() {
    World w;
    auto e1 = w.CreateEntity();
    (void)w.AddComponent<Position>(e1, 0.0f, 0.0f, 0.0f);

    auto e2 = w.CreateEntity();
    (void)w.AddComponent<Position>(e2, 10.0f, 10.0f, 10.0f);
    (void)w.AddComponent<Health>(e2, 200);

    auto pos1 = w.GetComponent<Position>(e1).Unwrap().get();
    assert(pos1.x == 0.0f);

    auto pos2 = w.GetComponent<Position>(e2).Unwrap().get();
    assert(pos2.x == 10.0f);
    assert(w.HasComponent<Health>(e2));
    assert(!w.HasComponent<Health>(e1));
}

// Test 23: Const GetComponent returns const reference
static void TestConstGetComponent() {
    World w;
    auto e = w.CreateEntity();
    (void)w.AddComponent<Position>(e,1.0f, 2.0f, 3.0f);

    const World& cw = w;
    auto res = cw.GetComponent<Position>(e);
    assert(res.IsOk());
    const auto& pos = res.Unwrap().get();
    assert(pos.x == 1.0f);
    // Would not compile: pos.x = 5.0f;
    (void)pos;
}

// Test 24: Const GetSingleton returns const reference
static void TestConstGetSingleton() {
    World w;
    w.SetSingleton<Health>(100);

    const World& cw = w;
    auto res = cw.GetSingleton<Health>();
    assert(res.IsOk());
    const auto& h = res.Unwrap().get();
    assert(h.hp == 100);
}

int main() {
    TestCreateEntity();
    TestEntityValidAfterCreate();
    TestEntityInvalidAfterDestroy();
    TestAddGetComponent();
    TestHasComponent();
    TestRemoveComponent();
    TestGetMissingComponent();
    TestAddDuplicateComponent();
    TestNullEntityOperations();
    TestDestroyedEntityOperations();
    TestRemoveMissingComponent();
    TestIndexZeroWithGeneration();
    TestOutOfRangeHandleDoesNotAliasLiveEntity();
    TestSingleton();
    TestSetSingletonOverwrite();
    TestGetMissingSingleton();
    TestForEach();
    TestForEachConst();
    TestForEachCallbackReceivesEntityHandle();
    TestClear();
    TestMoveConstruction();
    TestMoveAssignment();
    TestGetEntityCount();
    TestMultipleEntitiesDifferentComponents();
    TestConstGetComponent();
    TestConstGetSingleton();

    return 0;
}
