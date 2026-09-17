#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"
#include "engine/serialization/reflection_macros.h"

#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <string>
#include <utility>

using namespace duct;

// ── Component v2 with a newer field ──

struct EvolvedComponent {
    int fieldA = 10;
    float fieldB = 20.0f;
    int fieldC_v2 = 30; // Added in v2

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(EvolvedComponent, "duct::test::EvolvedComponent")
DUCT_PROPERTY(fieldA, "Field A")
DUCT_PROPERTY(fieldB, "Field B")
DUCT_VERSION(2)
DUCT_PROPERTY(fieldC_v2, "Field C V2")
DUCT_REFLECT_END()

namespace {

// Schema version 1 of the same stable type: only the first two fields.
[[nodiscard]] auto MakeEvolvedV1Description() -> core::ComponentTypeDesc {
    core::ComponentTypeDesc desc;
    desc.typeHash = EvolvedComponent::StaticTypeHash();
    desc.typeName = std::string{EvolvedComponent::StaticTypeName()};
    desc.hasStableTypeName = true;
    desc.size = sizeof(EvolvedComponent);
    desc.alignment = alignof(EvolvedComponent);
    desc.schemaVersion = 1;
    desc.properties.push_back({
        .name = "fieldA",
        .offset = offsetof(EvolvedComponent, fieldA),
        .size = sizeof(int),
        .type = core::PropertyType::Int32,
        .hints = core::PropertyHints::None,
        .version = 1,
        .access = core::PropertyAccessor{.kind = core::PropertyAccessKind::OffsetTrivialCopy},
    });
    desc.properties.push_back({
        .name = "fieldB",
        .offset = offsetof(EvolvedComponent, fieldB),
        .size = sizeof(float),
        .type = core::PropertyType::Float32,
        .hints = core::PropertyHints::None,
        .version = 1,
        .access = core::PropertyAccessor{.kind = core::PropertyAccessKind::OffsetTrivialCopy},
    });
    return desc;
}

} // namespace

// Test: Write with v1 schema (first 2 props), read with v2 schema (all 3 props)
TEST(SchemaEvolution, SchemaEvolution) {
    // ---- Setup writer registry with "v1" description ----
    core::TypeRegistry writerRegistry;
    serial::ReflectionRegistry writerRefReg(writerRegistry);
    ASSERT_TRUE(EvolvedComponent::RegisterReflection(writerRefReg).IsOk());

    // Write an object — it has all 3 fields but the schema version says v2
    // We want to simulate writing with v1, so manually create a v1 description
    core::TypeRegistry v1Registry;
    auto v1Desc = MakeEvolvedV1Description();
    ASSERT_TRUE(v1Registry.RegisterComponent(std::move(v1Desc)).IsOk());

    // Write with v1 registry
    EvolvedComponent original;
    original.fieldA = 100;
    original.fieldB = 200.0f;
    original.fieldC_v2 = 300; // This won't be serialized (v1 doesn't know about it)

    serial::BinaryWriter writer(v1Registry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, EvolvedComponent::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument().Unwrap();

    // ---- Read with v2 registry ----
    core::TypeRegistry readerRegistry;
    serial::ReflectionRegistry readerRefReg(readerRegistry);
    ASSERT_TRUE(EvolvedComponent::RegisterReflection(readerRefReg).IsOk());

    serial::BinaryReader reader(readerRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    ASSERT_TRUE(reader.GetObjectCount() == 1);

    EvolvedComponent restored;
    restored.fieldA = 0;
    restored.fieldB = 0.0f;
    restored.fieldC_v2 = 999; // Default that should survive (v1 didn't write fieldC_v2)

    auto readRes = reader.ReadObject(&restored, EvolvedComponent::StaticTypeHash());
    ASSERT_TRUE(readRes.IsOk());

    // v1 fields should be restored
    ASSERT_TRUE(restored.fieldA == 100);
    ASSERT_TRUE(restored.fieldB == 200.0f);
    // v2-only field should keep its default (not overwritten since it wasn't in v1 data)
    ASSERT_TRUE(restored.fieldC_v2 == 999);
}

// Test: A document stored with a newer schema must be rejected outright. The
// local schema cannot know the newer layout, so decoding a prefix as if it were
// the local layout (or routing it through an unknown-component path) is not an
// option; the reader must return SchemaVersionMismatch.
TEST(SchemaEvolution, StoredNewerSchemaRejected) {
    core::TypeRegistry writerRegistry;
    serial::ReflectionRegistry writerRefReg(writerRegistry);
    ASSERT_TRUE(EvolvedComponent::RegisterReflection(writerRefReg).IsOk());

    EvolvedComponent original;
    original.fieldA = 100;
    original.fieldB = 200.0f;
    original.fieldC_v2 = 300;

    serial::BinaryWriter writer(writerRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, EvolvedComponent::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument().Unwrap();

    // The reader only knows schema v1 of the same stable type; the stored object says v2.
    core::TypeRegistry readerRegistry;
    auto v1Desc = MakeEvolvedV1Description();
    ASSERT_TRUE(readerRegistry.RegisterComponent(std::move(v1Desc)).IsOk());

    EvolvedComponent restored;
    restored.fieldA = 7;
    restored.fieldB = 7.0f;
    restored.fieldC_v2 = 7;

    serial::BinaryReader reader(readerRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    auto readRes = reader.ReadObject(&restored, EvolvedComponent::StaticTypeHash());

    ASSERT_TRUE(readRes.IsErr());
    EXPECT_EQ(readRes.GetError().Code(), ErrorCode::SchemaVersionMismatch);
    EXPECT_NE(std::string(readRes.GetError().Message()).find("newer"), std::string::npos);
    // Rejected before any property was applied.
    EXPECT_EQ(restored.fieldA, 7);
    EXPECT_FLOAT_EQ(restored.fieldB, 7.0F);
    EXPECT_EQ(restored.fieldC_v2, 7);
    EXPECT_FALSE(reader.HasReadAllObjects());
}
