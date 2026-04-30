#include "engine/ecs/world.h"
#include "engine/serialization/binary_writer.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/reflection_macros.h"

#include <cassert>
#include <string>

using namespace duct;

// ── Component used in the joint test ──

struct PlayerData {
    float health = 100.0f;
    std::int32_t score = 0;
    std::string name{};

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN(PlayerData)
    DUCT_PROPERTY(health, "Health")
    DUCT_PROPERTY(score, "Score")
    DUCT_PROPERTY(name, "Name")
DUCT_REFLECT_END()

// Test: Full pipeline — register, create entity, serialize, deserialize, verify
static void TestEcsSerializationRoundTrip() {
    // Setup type registry and reflection
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    assert(PlayerData::RegisterReflection(refReg).IsOk());

    // Create world and entity with component
    ecs::World world1;
    auto e1 = world1.CreateEntity();
    auto addRes = world1.AddComponent<PlayerData>(e1, 75.0f, 500, "Hero");
    assert(addRes.IsOk());

    // Serialize the component
    auto& comp = addRes.Unwrap().get();
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    assert(writer.WriteObject(&comp, PlayerData::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument();

    // Deserialize into a new component
    PlayerData restored;
    serial::BinaryReader reader(typeRegistry);
    assert(reader.BeginDocument(data).IsOk());
    assert(reader.GetObjectCount() == 1);
    auto readRes = reader.ReadObject(&restored, PlayerData::StaticTypeHash());
    assert(readRes.IsOk());

    // Verify data matches
    assert(restored.health == 75.0f);
    assert(restored.score == 500);
    assert(restored.name == "Hero");

    // Add restored component to a new entity in second world
    ecs::World world2;
    auto e2 = world2.CreateEntity();
    auto addRes2 = world2.AddComponent<PlayerData>(e2, restored.health, restored.score, restored.name);
    assert(addRes2.IsOk());

    auto getRes = world2.GetComponent<PlayerData>(e2);
    assert(getRes.IsOk());
    auto& comp2 = getRes.Unwrap().get();
    assert(comp2.health == 75.0f);
    assert(comp2.score == 500);
    assert(comp2.name == "Hero");
}

int main() {
    TestEcsSerializationRoundTrip();
    return 0;
}
