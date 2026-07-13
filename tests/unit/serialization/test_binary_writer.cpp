#include "engine/serialization/binary_writer.h"
#include "engine/serialization/reflection_macros.h"

#include <cstdint>
#include <cstring>
#include <gtest/gtest.h>
#include <limits>
#include <string>
#include <utility>

using namespace duct;

// ── Test components ──

struct SimpleComponent {
    float value = 0.0f;
    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(SimpleComponent, "duct::test::SimpleComponent")
DUCT_PROPERTY(value, "Value")
DUCT_REFLECT_END()

struct MultiPropComponent {
    std::int32_t id = 0;
    float score = 0.0f;
    std::string name{};
    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(MultiPropComponent, "duct::test::MultiPropComponent")
DUCT_PROPERTY(id, "ID")
DUCT_PROPERTY(score, "Score")
DUCT_PROPERTY(name, "Name")
DUCT_REFLECT_END()

// Test 1: Serialize a simple component (one float property)
TEST(BinaryWriter, SerializeSimpleComponent) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(SimpleComponent::RegisterReflection(refReg).IsOk());

    SimpleComponent obj;
    obj.value = 3.14f;

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    auto writeRes = writer.WriteObject(&obj, SimpleComponent::StaticTypeHash());
    ASSERT_TRUE(writeRes.IsOk()) << writeRes.GetError().Message();

    auto data = writer.EndDocument().Unwrap();
    // Header(32) + typeTable(u32 + u64 + u16 + name + ...) + objectCount(u32) + object fields
    ASSERT_TRUE(data.size() > sizeof(serial::BinaryHeader) + 8); // at minimum
}

// Test 2: Serialize a component with multiple property types
TEST(BinaryWriter, SerializeMultiProp) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(MultiPropComponent::RegisterReflection(refReg).IsOk());

    MultiPropComponent obj;
    obj.id = 42;
    obj.score = 9.5f;
    obj.name = "TestName";

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&obj, MultiPropComponent::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument().Unwrap();
    ASSERT_TRUE(!data.empty());

    // Verify header magic
    serial::BinaryHeader header{};
    std::memcpy(&header, data.data(), sizeof(header));
    ASSERT_TRUE(header.magic == serial::kBinaryMagic);
    ASSERT_TRUE(header.version == serial::kBinaryFormatVersion);
}

// Test 3: WriteObject with nullptr returns error
TEST(BinaryWriter, WriteNullObject) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(SimpleComponent::RegisterReflection(refReg).IsOk());

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    auto res = writer.WriteObject(nullptr, SimpleComponent::StaticTypeHash());
    ASSERT_TRUE(res.IsErr());
    ASSERT_TRUE(res.GetError().Code() == ErrorCode::InvalidData);
}

// Test 4: WriteObject with unregistered typeHash returns error
TEST(BinaryWriter, WriteUnregisteredType) {
    core::TypeRegistry typeRegistry;
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    auto res = writer.WriteObject(&typeRegistry, 0xDEADBEEF);
    ASSERT_TRUE(res.IsErr());
    ASSERT_TRUE(res.GetError().Code() == ErrorCode::ComponentTypeNotFound);
}

// Test 5: Verify EndDocument produces valid header
TEST(BinaryWriter, EndDocumentHeader) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(SimpleComponent::RegisterReflection(refReg).IsOk());

    SimpleComponent obj{42.0f};
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&obj, SimpleComponent::StaticTypeHash()).IsOk());
    auto dataResult = writer.EndDocument();
    ASSERT_TRUE(dataResult.IsOk()) << dataResult.GetError().Message();
    auto data = dataResult.Unwrap();

    serial::BinaryHeader header{};
    std::memcpy(&header, data.data(), sizeof(header));
    ASSERT_TRUE(header.magic == serial::kBinaryMagic);
    ASSERT_TRUE(header.version == serial::kBinaryFormatVersion);
    ASSERT_TRUE(header.flags == 0);
}

TEST(BinaryWriter, WriteObjectWithoutBeginReturnsErr) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(SimpleComponent::RegisterReflection(refReg).IsOk());

    SimpleComponent obj{1.0f};
    serial::BinaryWriter writer(typeRegistry);

    auto result = writer.WriteObject(&obj, SimpleComponent::StaticTypeHash());
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidState);
}

TEST(BinaryWriter, EndDocumentWithoutBeginReturnsErr) {
    core::TypeRegistry typeRegistry;
    serial::BinaryWriter writer(typeRegistry);

    auto result = writer.EndDocument();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidState);
}

TEST(BinaryWriter, EndDocumentTwiceReturnsErr) {
    core::TypeRegistry typeRegistry;
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();

    auto first = writer.EndDocument();
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();

    auto second = writer.EndDocument();
    ASSERT_TRUE(second.IsErr());
    EXPECT_EQ(second.GetError().Code(), ErrorCode::InvalidState);
}

TEST(BinaryWriter, WriteAfterEndReturnsErr) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(SimpleComponent::RegisterReflection(refReg).IsOk());

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.EndDocument().IsOk());

    SimpleComponent obj{2.0f};
    auto result = writer.WriteObject(&obj, SimpleComponent::StaticTypeHash());
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidState);
}

TEST(BinaryWriter, ObjectPayloadLimitReturnsErrBeforeWritingBadSize) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(SimpleComponent::RegisterReflection(refReg).IsOk());

    serial::BinaryWriterLimits limits;
    limits.maxObjectPayloadBytes = sizeof(float) - 1U;
    serial::BinaryWriter writer(typeRegistry, limits);
    writer.BeginDocument();

    SimpleComponent obj{3.0f};
    auto result = writer.WriteObject(&obj, SimpleComponent::StaticTypeHash());
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
}

TEST(BinaryWriter, ObjectCountLimitReturnsErrBeforeOverflow) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(SimpleComponent::RegisterReflection(refReg).IsOk());

    serial::BinaryWriterLimits limits;
    limits.maxObjectCount = 1;
    serial::BinaryWriter writer(typeRegistry, limits);
    writer.BeginDocument();

    SimpleComponent first{1.0f};
    SimpleComponent second{2.0f};
    ASSERT_TRUE(writer.WriteObject(&first, SimpleComponent::StaticTypeHash()).IsOk());

    auto result = writer.WriteObject(&second, SimpleComponent::StaticTypeHash());
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
}

TEST(BinaryWriter, WriteObjectRejectsTypeNamesThatCannotBeEncoded) {
    core::TypeRegistry typeRegistry;
    core::ComponentTypeDesc desc;
    desc.typeHash = 0x12345678ULL;
    desc.typeName =
        std::string(static_cast<std::size_t>(std::numeric_limits<std::uint16_t>::max()) + 1U, 'x');
    desc.hasStableTypeName = true;
    desc.size = sizeof(std::uint32_t);
    desc.alignment = alignof(std::uint32_t);
    ASSERT_TRUE(typeRegistry.RegisterComponent(std::move(desc)).IsOk());

    std::uint32_t object = 0;
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();

    auto writeResult = writer.WriteObject(&object, 0x12345678ULL);
    ASSERT_TRUE(writeResult.IsErr());
    EXPECT_TRUE(writeResult.GetError().Code() == ErrorCode::InvalidData);
}
