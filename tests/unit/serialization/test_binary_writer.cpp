#include "engine/serialization/binary_writer.h"
#include "engine/serialization/reflection_macros.h"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <string>

using namespace duct;

// ── Test components ──

struct SimpleComponent {
    float value = 0.0f;
    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN(SimpleComponent)
    DUCT_PROPERTY(value, "Value")
DUCT_REFLECT_END()

struct MultiPropComponent {
    std::int32_t id = 0;
    float score = 0.0f;
    std::string name{};
    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN(MultiPropComponent)
    DUCT_PROPERTY(id, "ID")
    DUCT_PROPERTY(score, "Score")
    DUCT_PROPERTY(name, "Name")
DUCT_REFLECT_END()

// Test 1: Serialize a simple component (one float property)
static void TestSerializeSimpleComponent() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    assert(SimpleComponent::RegisterReflection(refReg).IsOk());

    SimpleComponent obj;
    obj.value = 3.14f;

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    auto writeRes = writer.WriteObject(&obj, SimpleComponent::StaticTypeHash());
    assert(writeRes.IsOk());

    auto data = writer.EndDocument();
    // Header(32) + typeTable(u32 + u64 + u16 + name + ...) + objectCount(u32) + object fields
    assert(data.size() > sizeof(serial::BinaryHeader) + 8); // at minimum
}

// Test 2: Serialize a component with multiple property types
static void TestSerializeMultiProp() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    assert(MultiPropComponent::RegisterReflection(refReg).IsOk());

    MultiPropComponent obj;
    obj.id = 42;
    obj.score = 9.5f;
    obj.name = "TestName";

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    assert(writer.WriteObject(&obj, MultiPropComponent::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument();
    assert(!data.empty());

    // Verify header magic
    serial::BinaryHeader header{};
    std::memcpy(&header, data.data(), sizeof(header));
    assert(header.magic == serial::kBinaryMagic);
    assert(header.version == serial::kBinaryFormatVersion);
}

// Test 3: WriteObject with nullptr returns error
static void TestWriteNullObject() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    assert(SimpleComponent::RegisterReflection(refReg).IsOk());

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    auto res = writer.WriteObject(nullptr, SimpleComponent::StaticTypeHash());
    assert(res.IsErr());
    assert(res.GetError() == ErrorCode::InvalidData);
}

// Test 4: WriteObject with unregistered typeHash returns error
static void TestWriteUnregisteredType() {
    core::TypeRegistry typeRegistry;
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    auto res = writer.WriteObject(&typeRegistry, 0xDEADBEEF);
    assert(res.IsErr());
    assert(res.GetError() == ErrorCode::ComponentTypeNotFound);
}

// Test 5: Verify EndDocument produces valid header
static void TestEndDocumentHeader() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    assert(SimpleComponent::RegisterReflection(refReg).IsOk());

    SimpleComponent obj{42.0f};
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    assert(writer.WriteObject(&obj, SimpleComponent::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument();

    serial::BinaryHeader header{};
    std::memcpy(&header, data.data(), sizeof(header));
    assert(header.magic == serial::kBinaryMagic);
    assert(header.version == serial::kBinaryFormatVersion);
    assert(header.flags == 0);
}

int main() {
    TestSerializeSimpleComponent();
    TestSerializeMultiProp();
    TestWriteNullObject();
    TestWriteUnregisteredType();
    TestEndDocumentHeader();

    return 0;
}
