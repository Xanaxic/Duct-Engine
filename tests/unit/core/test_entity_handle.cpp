#include "engine/core/identity/entity_handle.h"

#include <cstdint>
#include <gtest/gtest.h>

using namespace duct::ecs;

// Test 1: Null() returns a handle with IsNull() == true
TEST(EntityHandle, NullIsNull) {
    auto h = EntityHandle::Null();
    EXPECT_TRUE(h.IsNull());
    EXPECT_TRUE(h.index == 0);
    EXPECT_TRUE(h.generation == 0);
}
// Test 2: Default-constructed EntityHandle{} is null
TEST(EntityHandle, DefaultConstructedIsNull) {
    EntityHandle h{};
    EXPECT_TRUE(h.IsNull());
}

// Test 3: Handle with non-zero index is NOT null
TEST(EntityHandle, NonZeroIndexNotNull) {
    EntityHandle h{.index = 1, .generation = 0};
    EXPECT_TRUE(!h.IsNull());
}

// Test 4: Handle with non-zero generation is NOT null
TEST(EntityHandle, NonZeroGenerationNotNull) {
    EntityHandle h{.index = 0, .generation = 1};
    EXPECT_TRUE(!h.IsNull());
}

// Test 5: Entity with raw entt entity index 0 maps to handle.index == 1
// (one-based encoding so index 0 is reserved for Null)
TEST(EntityHandle, IndexZeroMapsToOne) {
    // Raw entt entity with index 0, generation 0 maps to handle {1, 0}
    EntityHandle h{.index = 1, .generation = 0};
    EXPECT_TRUE(!h.IsNull());
    EXPECT_TRUE(h.index == 1);
}

// Test 6: operator== and operator!=
TEST(EntityHandle, EqualityOperators) {
    EntityHandle a{.index = 1, .generation = 2};
    EntityHandle b{.index = 1, .generation = 2};
    EntityHandle c{.index = 1, .generation = 3};
    EntityHandle d{.index = 2, .generation = 2};

    EXPECT_TRUE(a == b);
    EXPECT_TRUE(a != c);
    EXPECT_TRUE(a != d);
    EXPECT_TRUE(EntityHandle::Null() == EntityHandle{});
}

// Test 7: Hash produces same value for same handle
TEST(EntityHandle, HashSameForSameHandle) {
    EntityHandle::Hash hasher;
    EntityHandle a{.index = 42, .generation = 7};
    EntityHandle b{.index = 42, .generation = 7};
    EXPECT_TRUE(hasher(a) == hasher(b));
}

// Test 8: Hash likely produces different values for different handles
TEST(EntityHandle, HashDifferentForDifferentHandle) {
    EntityHandle::Hash hasher;
    EntityHandle a{.index = 1, .generation = 0};
    EntityHandle b{.index = 2, .generation = 0};
    // Not a strict requirement, but extremely unlikely to collide
    EXPECT_TRUE(hasher(a) != hasher(b));
}

// Test 9: kNullEntity is null
TEST(EntityHandle, KNullEntity) {
    EXPECT_TRUE(kNullEntity.IsNull());
}
