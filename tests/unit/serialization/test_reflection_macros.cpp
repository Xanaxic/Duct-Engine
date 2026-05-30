#include "engine/core/identity/asset_id.h"
#include "engine/serialization/reflection_macros.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <string>

using namespace duct;

template <typename T, typename Member>
static auto RuntimeMemberOffset(const T& object, const Member& member) -> std::size_t {
    const auto* objectBytes = reinterpret_cast<const char*>(&object);
    const auto* memberBytes = reinterpret_cast<const char*>(&member);
    return static_cast<std::size_t>(memberBytes - objectBytes);
}

// ── Test component definitions ──

struct TestComponentA {
    int value = 42;
    float scale = 1.0f;
    std::string name{};

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN(TestComponentA)
DUCT_PROPERTY(value, "Value")
DUCT_PROPERTY(scale, "Scale")
DUCT_PROPERTY(name, "Name")
DUCT_REFLECT_END()

struct TestComponentB {
    std::uint64_t id = 0;
    double weight = 0.0;

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN(TestComponentB)
DUCT_PROPERTY(id, "ID")
DUCT_PROPERTY(weight, "Weight")
DUCT_REFLECT_END()

namespace NamespaceA {

struct SharedName {
    int value = 1;

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN(SharedName)
DUCT_PROPERTY(value, "Value")
DUCT_REFLECT_END()

} // namespace NamespaceA

namespace NamespaceB {

struct SharedName {
    int value = 2;

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN(SharedName)
DUCT_PROPERTY(value, "Value")
DUCT_REFLECT_END()

} // namespace NamespaceB

// Component with DUCT_VERSION
struct TestComponentVersioned {
    int oldField = 1;
    int newFieldV2 = 2;

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN(TestComponentVersioned)
DUCT_PROPERTY(oldField, "Old Field")
DUCT_VERSION(2)
DUCT_PROPERTY(newFieldV2, "New Field V2")
DUCT_REFLECT_END()

// Base class for inheritance test
struct BaseComponent {
    int baseValue = 100;

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN(BaseComponent)
DUCT_PROPERTY(baseValue, "Base Value")
DUCT_REFLECT_END()

// Derived class inheriting from BaseComponent
struct DerivedComponent : BaseComponent {
    int derivedValue = 200;

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN(DerivedComponent)
DUCT_BASE_CLASS(BaseComponent)
DUCT_PROPERTY(derivedValue, "Derived Value")
DUCT_REFLECT_END()

// ── Tests ──

// Test 1: Explicit registration succeeds
static void TestRegisterReflection() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    auto result = TestComponentA::RegisterReflection(registry);
    assert(result.IsOk());
}

// Test 2: Registered type can be queried by hash
static void TestQueryByHash() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    assert(TestComponentA::RegisterReflection(registry).IsOk());

    auto hash = TestComponentA::StaticTypeHash();
    auto typeRes = registry.GetType(hash);
    assert(typeRes.IsOk());
    const auto& desc = typeRes.Unwrap().get();
    assert(desc.typeName == "TestComponentA");
    assert(desc.size == sizeof(TestComponentA));
    assert(desc.alignment == alignof(TestComponentA));
}

// Test 3: Registered properties have correct names and types
static void TestPropertiesCorrect() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    assert(TestComponentA::RegisterReflection(registry).IsOk());

    auto typeRes = registry.GetType(TestComponentA::StaticTypeHash());
    assert(typeRes.IsOk());
    const auto& desc = typeRes.Unwrap().get();

    assert(desc.properties.size() == 3);
    const TestComponentA sample{};

    // Properties should be sorted by offset
    assert(desc.properties[0].name == "value");
    assert(desc.properties[0].offset == RuntimeMemberOffset(sample, sample.value));
    assert(desc.properties[0].size == sizeof(int));
    assert(desc.properties[0].type == core::PropertyType::Int32);

    assert(desc.properties[1].name == "scale");
    assert(desc.properties[1].offset == RuntimeMemberOffset(sample, sample.scale));
    assert(desc.properties[1].type == core::PropertyType::Float32);

    assert(desc.properties[2].name == "name");
    assert(desc.properties[2].type == core::PropertyType::String);
}

// Test 4: DeducePropertyType works for common types
static void TestDeducePropertyType() {
    using serial::DeducePropertyType;

    assert(DeducePropertyType<bool>() == core::PropertyType::Bool);
    assert(DeducePropertyType<std::int32_t>() == core::PropertyType::Int32);
    assert(DeducePropertyType<std::uint32_t>() == core::PropertyType::Uint32);
    assert(DeducePropertyType<float>() == core::PropertyType::Float32);
    assert(DeducePropertyType<double>() == core::PropertyType::Float64);
    assert(DeducePropertyType<std::string>() == core::PropertyType::String);
    assert(DeducePropertyType<ecs::EntityHandle>() == core::PropertyType::EntityHandle);
    assert(DeducePropertyType<math::float3>() == core::PropertyType::Float3);
    assert(DeducePropertyType<math::Quat>() == core::PropertyType::Quat);
    assert(DeducePropertyType<core::AssetId>() == core::PropertyType::AssetId);
}

// Test 5: StableTypeHash produces consistent results
static void TestStableTypeHash() {
    auto h1 = serial::StableTypeHash(std::string_view("TestType"));
    auto h2 = serial::StableTypeHash(std::string_view("TestType"));
    auto h3 = serial::StableTypeHash(std::string_view("DifferentType"));

    assert(h1 == h2);
    assert(h1 != h3);
    assert(h1 != 0);
}

// Test 6: Repeated registration is idempotent
static void TestIdempotentRegistration() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    auto r1 = TestComponentB::RegisterReflection(registry);
    assert(r1.IsOk());

    auto r2 = TestComponentB::RegisterReflection(registry);
    assert(r2.IsOk()); // Should succeed, not return AlreadyExists

    // Verify only one entry exists
    int count = 0;
    typeRegistry.ForEachComponent([&count](const core::ComponentTypeDesc&) { ++count; });
    assert(count == 1);
}

// Test 7: Different component types register independently
static void TestMultipleComponentTypes() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    assert(TestComponentA::RegisterReflection(registry).IsOk());
    assert(TestComponentB::RegisterReflection(registry).IsOk());

    int count = 0;
    typeRegistry.ForEachComponent([&count](const core::ComponentTypeDesc&) { ++count; });
    assert(count == 2);
}

// Test 8: Namespaced types use fully qualified names and distinct hashes
static void TestNamespacedTypeNamesAreQualified() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    assert(NamespaceA::SharedName::RegisterReflection(registry).IsOk());
    assert(NamespaceB::SharedName::RegisterReflection(registry).IsOk());

    auto typeA = registry.GetType(NamespaceA::SharedName::StaticTypeHash());
    auto typeB = registry.GetType(NamespaceB::SharedName::StaticTypeHash());
    assert(typeA.IsOk());
    assert(typeB.IsOk());

    assert(typeA.Unwrap().get().typeName == "NamespaceA::SharedName");
    assert(typeB.Unwrap().get().typeName == "NamespaceB::SharedName");
    assert(NamespaceA::SharedName::StaticTypeHash() != NamespaceB::SharedName::StaticTypeHash());
}

// Test 8: DUCT_BASE_CLASS merges base class properties
static void TestBaseClassInheritance() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    assert(DerivedComponent::RegisterReflection(registry).IsOk());

    auto typeRes = registry.GetType(DerivedComponent::StaticTypeHash());
    assert(typeRes.IsOk());
    const auto& desc = typeRes.Unwrap().get();

    // Should have base properties + derived properties = 2
    assert(desc.properties.size() == 2);

    DUCT_DETAIL_BEGIN_OFFSETOF();
    const std::size_t baseOffset = offsetof(DerivedComponent, baseValue);
    const std::size_t derivedOffset = offsetof(DerivedComponent, derivedValue);
    DUCT_DETAIL_END_OFFSETOF();

    // Base properties come first (inserted at beginning)
    assert(desc.properties[0].name == "baseValue");
    assert(desc.properties[0].offset == baseOffset);

    assert(desc.properties[1].name == "derivedValue");
    assert(desc.properties[1].offset == derivedOffset);
}

// Test 9: DUCT_VERSION sets property version
static void TestVersionedComponent() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    assert(TestComponentVersioned::RegisterReflection(registry).IsOk());

    auto typeRes = registry.GetType(TestComponentVersioned::StaticTypeHash());
    assert(typeRes.IsOk());
    const auto& desc = typeRes.Unwrap().get();

    assert(desc.properties.size() == 2);
    // Properties sorted by offset
    assert(desc.properties[0].version == 1); // oldField
    assert(desc.properties[1].version == 2); // newFieldV2

    // schemaVersion should be max of property versions = 2
    assert(desc.schemaVersion == 2);
}

// Test 10: ComponentTypeDesc schemaVersion defaults to 1 (no properties)
struct TestEmptyComponent {
    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN(TestEmptyComponent)
DUCT_REFLECT_END()

static void TestEmptyComponentSchemaVersion() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    assert(TestEmptyComponent::RegisterReflection(registry).IsOk());

    auto typeRes = registry.GetType(TestEmptyComponent::StaticTypeHash());
    assert(typeRes.IsOk());
    const auto& desc = typeRes.Unwrap().get();

    assert(desc.properties.empty());
    assert(desc.schemaVersion == 1);
}

int main() {
    TestRegisterReflection();
    TestQueryByHash();
    TestPropertiesCorrect();
    TestDeducePropertyType();
    TestStableTypeHash();
    TestIdempotentRegistration();
    TestMultipleComponentTypes();
    TestNamespacedTypeNamesAreQualified();
    TestBaseClassInheritance();
    TestVersionedComponent();
    TestEmptyComponentSchemaVersion();

    return 0;
}
