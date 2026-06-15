#include "engine/ecs/world.h"
#include "engine/scene/components/velocity.h"

#include <gtest/gtest.h>

using duct::ecs::World;
using duct::scene::Velocity;

TEST(VelocityComponent, DefaultsToZero) {
    Velocity v;
    ASSERT_FLOAT_EQ(v.linear.x, 0.0F);
    ASSERT_FLOAT_EQ(v.linear.y, 0.0F);
    ASSERT_FLOAT_EQ(v.linear.z, 0.0F);
}

TEST(VelocityComponent, AddAndReadBackOnEntity) {
    World world;
    auto entity = world.CreateEntity();

    auto added = world.AddComponent<Velocity>(entity, Velocity{{1.0F, 2.0F, 3.0F}});
    ASSERT_TRUE(added.IsOk());

    auto fetched = world.GetComponent<Velocity>(entity);
    ASSERT_TRUE(fetched.IsOk());
    const Velocity& v = fetched.Unwrap().get();
    ASSERT_FLOAT_EQ(v.linear.x, 1.0F);
    ASSERT_FLOAT_EQ(v.linear.y, 2.0F);
    ASSERT_FLOAT_EQ(v.linear.z, 3.0F);
}
