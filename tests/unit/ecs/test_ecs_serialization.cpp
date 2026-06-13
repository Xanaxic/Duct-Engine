#include "engine/ecs/world.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"
#include "engine/serialization/reflection_macros.h"

#include <gtest/gtest.h>
#include <string>

using namespace duct;

// ── Component used in the joint test ──

struct PlayerData {
    float health = 100.0f;
    std::int32_t score = 0;
    std::string name{};

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(PlayerData, "duct::test::PlayerData")
DUCT_PROPERTY(health, "Health")
DUCT_PROPERTY(score, "Score")
DUCT_PROPERTY(name, "Name")
DUCT_REFLECT_END()

// Test: Full pipeline — register, create entity, serialize, deserialize, verify
TEST(EcsSerialization, EcsSerializationRoundTrip) {
    // Setup type registry and reflection
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(PlayerData::RegisterReflection(refReg).IsOk());

    // Create world and entity with component
    ecs::World world1;
    auto e1 = world1.CreateEntity();
    auto addRes = world1.AddComponent<PlayerData>(e1, 75.0f, 500, "Hero");
    ASSERT_TRUE(addRes.IsOk());

    // Serialize the component
    auto& comp = addRes.Unwrap().get();
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&comp, PlayerData::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument().Unwrap();

    // Deserialize into a new component
    PlayerData restored;
    serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    ASSERT_TRUE(reader.GetObjectCount() == 1);
    auto readRes = reader.ReadObject(&restored, PlayerData::StaticTypeHash());
    ASSERT_TRUE(readRes.IsOk());

    // Verify data matches
    ASSERT_TRUE(restored.health == 75.0f);
    ASSERT_TRUE(restored.score == 500);
    ASSERT_TRUE(restored.name == "Hero");

    // Add restored component to a new entity in second world
    ecs::World world2;
    auto e2 = world2.CreateEntity();
    auto addRes2 =
        world2.AddComponent<PlayerData>(e2, restored.health, restored.score, restored.name);
    ASSERT_TRUE(addRes2.IsOk());

    auto getRes = world2.GetComponent<PlayerData>(e2);
    ASSERT_TRUE(getRes.IsOk());
    auto& comp2 = getRes.Unwrap().get();
    ASSERT_TRUE(comp2.health == 75.0f);
    ASSERT_TRUE(comp2.score == 500);
    ASSERT_TRUE(comp2.name == "Hero");
}
