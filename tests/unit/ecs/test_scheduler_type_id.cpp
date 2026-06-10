#include "engine/ecs/scheduler_type_id.h"

#include <algorithm>
#include <array>
#include <gtest/gtest.h>
#include <thread>
#include <vector>

using namespace duct::ecs;

namespace {
struct A {};
struct B {};
struct C {};
struct ThreadedA {};
struct ThreadedB {};
struct ThreadedC {};
struct ThreadedD {};
struct ThreadedE {};
struct ThreadedF {};
struct ThreadedG {};
struct ThreadedH {};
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

TEST(SchedulerTypeId, ConcurrentFirstUseGetsDistinctComponentIds) {
    std::array<ComponentTypeId, 8> ids{};
    std::vector<std::thread> threads;
    threads.emplace_back([&]() { ids[0] = ComponentTypeIdOf<ThreadedA>(); });
    threads.emplace_back([&]() { ids[1] = ComponentTypeIdOf<ThreadedB>(); });
    threads.emplace_back([&]() { ids[2] = ComponentTypeIdOf<ThreadedC>(); });
    threads.emplace_back([&]() { ids[3] = ComponentTypeIdOf<ThreadedD>(); });
    threads.emplace_back([&]() { ids[4] = ComponentTypeIdOf<ThreadedE>(); });
    threads.emplace_back([&]() { ids[5] = ComponentTypeIdOf<ThreadedF>(); });
    threads.emplace_back([&]() { ids[6] = ComponentTypeIdOf<ThreadedG>(); });
    threads.emplace_back([&]() { ids[7] = ComponentTypeIdOf<ThreadedH>(); });

    for (auto& thread : threads) {
        thread.join();
    }

    std::sort(ids.begin(), ids.end());
    EXPECT_EQ(std::unique(ids.begin(), ids.end()), ids.end());
}
