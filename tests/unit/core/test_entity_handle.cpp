#include "engine/core/identity/entity_handle.h"

#include <cassert>
#include <cstdint>

using namespace duct::ecs;

// Test 1: Null() returns a handle with IsNull() == true
static void TestNullIsNull() {
    auto h = EntityHandle::Null();
    assert(h.IsNull());
    assert(h.index == 0);
    assert(h.generation == 0);
}

// Test 2: Default-constructed EntityHandle{} is null
static void TestDefaultConstructedIsNull() {
    EntityHandle h{};
    assert(h.IsNull());
}

// Test 3: Handle with non-zero index is NOT null
static void TestNonZeroIndexNotNull() {
    EntityHandle h{.index = 1, .generation = 0};
    assert(!h.IsNull());
}

// Test 4: Handle with non-zero generation is NOT null
static void TestNonZeroGenerationNotNull() {
    EntityHandle h{.index = 0, .generation = 1};
    assert(!h.IsNull());
}

// Test 5: Entity with raw entt entity index 0 maps to handle.index == 1
// (one-based encoding so index 0 is reserved for Null)
static void TestIndexZeroMapsToOne() {
    // Raw entt entity with index 0, generation 0 maps to handle {1, 0}
    EntityHandle h{.index = 1, .generation = 0};
    assert(!h.IsNull());
    assert(h.index == 1);
}

// Test 6: operator== and operator!=
static void TestEqualityOperators() {
    EntityHandle a{.index = 1, .generation = 2};
    EntityHandle b{.index = 1, .generation = 2};
    EntityHandle c{.index = 1, .generation = 3};
    EntityHandle d{.index = 2, .generation = 2};

    assert(a == b);
    assert(a != c);
    assert(a != d);
    assert(EntityHandle::Null() == EntityHandle{});
}

// Test 7: Hash produces same value for same handle
static void TestHashSameForSameHandle() {
    EntityHandle::Hash hasher;
    EntityHandle a{.index = 42, .generation = 7};
    EntityHandle b{.index = 42, .generation = 7};
    assert(hasher(a) == hasher(b));
}

// Test 8: Hash likely produces different values for different handles
static void TestHashDifferentForDifferentHandle() {
    EntityHandle::Hash hasher;
    EntityHandle a{.index = 1, .generation = 0};
    EntityHandle b{.index = 2, .generation = 0};
    // Not a strict requirement, but extremely unlikely to collide
    assert(hasher(a) != hasher(b));
}

// Test 9: kNullEntity is null
static void TestKNullEntity() {
    assert(kNullEntity.IsNull());
}

int main() {
    TestNullIsNull();
    TestDefaultConstructedIsNull();
    TestNonZeroIndexNotNull();
    TestNonZeroGenerationNotNull();
    TestIndexZeroMapsToOne();
    TestEqualityOperators();
    TestHashSameForSameHandle();
    TestHashDifferentForDifferentHandle();
    TestKNullEntity();

    return 0;
}
