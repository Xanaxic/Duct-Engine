#include "engine/serialization/binary_writer.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/reflection_macros.h"

#include <cassert>
#include <cstdint>
#include <string>

using namespace duct;

// ── Component v2 with a newer field ──

struct EvolvedComponent {
    int fieldA = 10;
    float fieldB = 20.0f;
    int fieldC_v2 = 30; // Added in v2

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN(EvolvedComponent)
    DUCT_PROPERTY(fieldA, "Field A")
    DUCT_PROPERTY(fieldB, "Field B")
    DUCT_VERSION(2)
    DUCT_PROPERTY(fieldC_v2, "Field C V2")
DUCT_REFLECT_END()

// Test: Write with v1 schema (first 2 props), read with v2 schema (all 3 props)
static void TestSchemaEvolution() {
    // ---- Setup writer registry with "v1" description ----
    core::TypeRegistry writerRegistry;
    serial::ReflectionRegistry writerRefReg(writerRegistry);
    assert(EvolvedComponent::RegisterReflection(writerRefReg).IsOk());

    // Write an object — it has all 3 fields but the schema version says v2
    // We want to simulate writing with v1, so manually create a v1 description
    core::TypeRegistry v1Registry;
    core::ComponentTypeDesc v1Desc;
    v1Desc.typeHash = EvolvedComponent::StaticTypeHash();
    v1Desc.typeName = "EvolvedComponent";
    v1Desc.size = sizeof(EvolvedComponent);
    v1Desc.alignment = alignof(EvolvedComponent);
    v1Desc.schemaVersion = 1;
    v1Desc.properties.push_back({
        .name = "fieldA",
        .offset = offsetof(EvolvedComponent, fieldA),
        .size = sizeof(int),
        .type = core::PropertyType::Int32,
        .hints = core::PropertyHints::None,
        .version = 1,
    });
    v1Desc.properties.push_back({
        .name = "fieldB",
        .offset = offsetof(EvolvedComponent, fieldB),
        .size = sizeof(float),
        .type = core::PropertyType::Float32,
        .hints = core::PropertyHints::None,
        .version = 1,
    });
    assert(v1Registry.RegisterComponent(std::move(v1Desc)).IsOk());

    // Write with v1 registry
    EvolvedComponent original;
    original.fieldA = 100;
    original.fieldB = 200.0f;
    original.fieldC_v2 = 300; // This won't be serialized (v1 doesn't know about it)

    serial::BinaryWriter writer(v1Registry);
    writer.BeginDocument();
    assert(writer.WriteObject(&original, EvolvedComponent::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument();

    // ---- Read with v2 registry ----
    core::TypeRegistry readerRegistry;
    serial::ReflectionRegistry readerRefReg(readerRegistry);
    assert(EvolvedComponent::RegisterReflection(readerRefReg).IsOk());

    serial::BinaryReader reader(readerRegistry);
    assert(reader.BeginDocument(data).IsOk());
    assert(reader.GetObjectCount() == 1);

    EvolvedComponent restored;
    restored.fieldA = 0;
    restored.fieldB = 0.0f;
    restored.fieldC_v2 = 999; // Default that should survive (v1 didn't write fieldC_v2)

    auto readRes = reader.ReadObject(&restored, EvolvedComponent::StaticTypeHash());
    assert(readRes.IsOk());

    // v1 fields should be restored
    assert(restored.fieldA == 100);
    assert(restored.fieldB == 200.0f);
    // v2-only field should keep its default (not overwritten since it wasn't in v1 data)
    assert(restored.fieldC_v2 == 999);
}

int main() {
    TestSchemaEvolution();
    return 0;
}
