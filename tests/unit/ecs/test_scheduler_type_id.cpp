#include "engine/ecs/scheduler_type_id.h"

#include <gtest/gtest.h>

using namespace duct::ecs;

namespace {
struct A {};
struct B {};
struct C {};
} // namespace

// Same type always maps to the same component id within a run.
TEST(SchedulerTypeId, SameComponentTypeStableId) {
    EXPECT_EQ(ComponentTypeIdOf<A>(), ComponentTypeIdOf<A>());
    EXPECT_EQ(ComponentTypeIdOf<B>(), ComponentTypeIdOf<B>());
}

// Different component types get different ids.
TEST(SchedulerTypeId, DifferentComponentTypesDistinctIds) {
    EXPECT_NE(ComponentTypeIdOf<A>(), ComponentTypeIdOf<B>());
    EXPECT_NE(ComponentTypeIdOf<B>(), ComponentTypeIdOf<C>());
    EXPECT_NE(ComponentTypeIdOf<A>(), ComponentTypeIdOf<C>());
}

// Resource ids are stable per type as well.
TEST(SchedulerTypeId, SameResourceTypeStableId) {
    EXPECT_EQ(ResourceTypeIdOf<A>(), ResourceTypeIdOf<A>());
    EXPECT_NE(ResourceTypeIdOf<A>(), ResourceTypeIdOf<B>());
}

// Component and resource id spaces are independent: they may overlap numerically
// without being treated as the same identity by the scheduler.
TEST(SchedulerTypeId, ComponentAndResourceDomainsIndependent) {
    // Both domains start their own counter, so the first id in each can be equal
    // numerically; that is fine because they are never compared across domains.
    const ComponentTypeId comp = ComponentTypeIdOf<A>();
    const ResourceTypeId res = ResourceTypeIdOf<A>();
    // No semantic relationship asserted; just confirm both are callable and
    // stable. (Values are process-local and order-dependent.)
    EXPECT_EQ(comp, ComponentTypeIdOf<A>());
    EXPECT_EQ(res, ResourceTypeIdOf<A>());
}
