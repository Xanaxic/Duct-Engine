#include "engine/core/identity/asset_id.h"
#include "engine/serialization/reflection_macros.h"

#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <string>
#include <utility>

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

struct MathFloat2Component {
    duct::math::float2 uv{};

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(MathFloat2Component, "tests::MathFloat2Component")
DUCT_PROPERTY(uv, "UV")
DUCT_REFLECT_END()

struct MathFloat4Component {
    duct::math::float4 color{};

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(MathFloat4Component, "tests::MathFloat4Component")
DUCT_PROPERTY(color, "Color")
DUCT_REFLECT_END()

struct StableMacroComponent {
    int value = 7;

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(StableMacroComponent, "tests::StableMacroComponent")
DUCT_PROPERTY(value, "Value")
DUCT_REFLECT_END()

static_assert(duct::serial::detail::IsNonEmptyStableName("tests::StableMacroComponent"));
static_assert(!duct::serial::detail::IsNonEmptyStableName(""));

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

struct ShadowBaseComponent {
    int value = 1;

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN(ShadowBaseComponent)
DUCT_PROPERTY(value, "Base Value")
DUCT_REFLECT_END()

struct ShadowDerivedComponent : ShadowBaseComponent {
    int value = 2;

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN(ShadowDerivedComponent)
DUCT_BASE_CLASS(ShadowBaseComponent)
DUCT_PROPERTY(value, "Derived Value")
DUCT_REFLECT_END()

// ── Tests ──

// Test 1: Explicit registration succeeds
TEST(ReflectionMacros, RegisterReflection) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    auto result = TestComponentA::RegisterReflection(registry);
    ASSERT_TRUE(result.IsOk());
}

// Test 2: Registered type can be queried by hash
TEST(ReflectionMacros, QueryByHash) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    ASSERT_TRUE(TestComponentA::RegisterReflection(registry).IsOk());

    auto hash = TestComponentA::StaticTypeHash();
    auto typeRes = registry.GetType(hash);
    ASSERT_TRUE(typeRes.IsOk());
    const auto& desc = typeRes.Unwrap().get();
    ASSERT_TRUE(desc.typeName == "TestComponentA");
    ASSERT_TRUE(desc.size == sizeof(TestComponentA));
    ASSERT_TRUE(desc.alignment == alignof(TestComponentA));
}

// Test 3: Registered properties have correct names and types
TEST(ReflectionMacros, PropertiesCorrect) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    ASSERT_TRUE(TestComponentA::RegisterReflection(registry).IsOk());

    auto typeRes = registry.GetType(TestComponentA::StaticTypeHash());
    ASSERT_TRUE(typeRes.IsOk());
    const auto& desc = typeRes.Unwrap().get();

    ASSERT_TRUE(desc.properties.size() == 3);
    const TestComponentA sample{};

    // Properties should be sorted by offset
    ASSERT_TRUE(desc.properties[0].name == "value");
    ASSERT_TRUE(desc.properties[0].offset == RuntimeMemberOffset(sample, sample.value));
    ASSERT_TRUE(desc.properties[0].size == sizeof(int));
    ASSERT_TRUE(desc.properties[0].type == core::PropertyType::Int32);

    ASSERT_TRUE(desc.properties[1].name == "scale");
    ASSERT_TRUE(desc.properties[1].offset == RuntimeMemberOffset(sample, sample.scale));
    ASSERT_TRUE(desc.properties[1].type == core::PropertyType::Float32);

    ASSERT_TRUE(desc.properties[2].name == "name");
    ASSERT_TRUE(desc.properties[2].type == core::PropertyType::String);
}

// Test 4: DeducePropertyType works for common types
TEST(ReflectionMacros, DeducePropertyType) {
    using serial::DeducePropertyType;

    ASSERT_TRUE(DeducePropertyType<bool>() == core::PropertyType::Bool);
    ASSERT_TRUE(DeducePropertyType<std::int32_t>() == core::PropertyType::Int32);
    ASSERT_TRUE(DeducePropertyType<std::uint32_t>() == core::PropertyType::Uint32);
    ASSERT_TRUE(DeducePropertyType<float>() == core::PropertyType::Float32);
    ASSERT_TRUE(DeducePropertyType<double>() == core::PropertyType::Float64);
    ASSERT_TRUE(DeducePropertyType<std::string>() == core::PropertyType::String);
    ASSERT_TRUE(DeducePropertyType<ecs::EntityHandle>() == core::PropertyType::EntityHandle);
    ASSERT_TRUE(DeducePropertyType<duct::math::float2>() == core::PropertyType::Float2);
    ASSERT_TRUE(DeducePropertyType<duct::math::float3>() == core::PropertyType::Float3);
    ASSERT_TRUE(DeducePropertyType<duct::math::float4>() == core::PropertyType::Float4);
    ASSERT_TRUE(DeducePropertyType<duct::math::Quat>() == core::PropertyType::Quat);
    ASSERT_TRUE(DeducePropertyType<core::AssetId>() == core::PropertyType::AssetId);
}

// Test 5: StableTypeHash produces consistent results
TEST(ReflectionMacros, StableTypeHash) {
    auto h1 = serial::StableTypeHash(std::string_view("TestType"));
    auto h2 = serial::StableTypeHash(std::string_view("TestType"));
    auto h3 = serial::StableTypeHash(std::string_view("DifferentType"));

    ASSERT_TRUE(h1 == h2);
    ASSERT_TRUE(h1 != h3);
    ASSERT_TRUE(h1 != 0);
}

// Test 6: Repeated registration is idempotent
TEST(ReflectionMacros, IdempotentRegistration) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    auto r1 = TestComponentB::RegisterReflection(registry);
    ASSERT_TRUE(r1.IsOk());

    auto r2 = TestComponentB::RegisterReflection(registry);
    ASSERT_TRUE(r2.IsOk()); // Should succeed, not return AlreadyExists

    // Verify only one entry exists
    int count = 0;
    typeRegistry.ForEachComponent([&count](const core::ComponentTypeDesc&) { ++count; });
    ASSERT_TRUE(count == 1);
}

// Test 7: Different component types register independently
TEST(ReflectionMacros, MultipleComponentTypes) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    ASSERT_TRUE(TestComponentA::RegisterReflection(registry).IsOk());
    ASSERT_TRUE(TestComponentB::RegisterReflection(registry).IsOk());

    int count = 0;
    typeRegistry.ForEachComponent([&count](const core::ComponentTypeDesc&) { ++count; });
    ASSERT_TRUE(count == 2);
}

// Test 8: Namespaced types use fully qualified names and distinct hashes
TEST(ReflectionMacros, NamespacedTypeNamesAreQualified) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    ASSERT_TRUE(NamespaceA::SharedName::RegisterReflection(registry).IsOk());
    ASSERT_TRUE(NamespaceB::SharedName::RegisterReflection(registry).IsOk());

    auto typeA = registry.GetType(NamespaceA::SharedName::StaticTypeHash());
    auto typeB = registry.GetType(NamespaceB::SharedName::StaticTypeHash());
    ASSERT_TRUE(typeA.IsOk());
    ASSERT_TRUE(typeB.IsOk());

    ASSERT_TRUE(typeA.Unwrap().get().typeName == "NamespaceA::SharedName");
    ASSERT_TRUE(typeB.Unwrap().get().typeName == "NamespaceB::SharedName");
    ASSERT_TRUE(NamespaceA::SharedName::StaticTypeHash() !=
                NamespaceB::SharedName::StaticTypeHash());
}

// Test 8: DUCT_BASE_CLASS merges base class properties
TEST(ReflectionMacros, BaseClassInheritance) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    ASSERT_TRUE(DerivedComponent::RegisterReflection(registry).IsOk());

    auto typeRes = registry.GetType(DerivedComponent::StaticTypeHash());
    ASSERT_TRUE(typeRes.IsOk());
    const auto& desc = typeRes.Unwrap().get();

    // Should have base properties + derived properties = 2
    ASSERT_TRUE(desc.properties.size() == 2);

    DUCT_DETAIL_BEGIN_OFFSETOF();
    const std::size_t baseOffset = offsetof(DerivedComponent, baseValue);
    const std::size_t derivedOffset = offsetof(DerivedComponent, derivedValue);
    DUCT_DETAIL_END_OFFSETOF();

    // Base properties come first (inserted at beginning)
    ASSERT_TRUE(desc.properties[0].name == "baseValue");
    ASSERT_TRUE(desc.properties[0].offset == baseOffset);

    ASSERT_TRUE(desc.properties[1].name == "derivedValue");
    ASSERT_TRUE(desc.properties[1].offset == derivedOffset);
}

TEST(ReflectionMacros, MathFloat2AndFloat4PropertiesRegister) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    ASSERT_TRUE(MathFloat2Component::RegisterReflection(registry).IsOk());
    ASSERT_TRUE(MathFloat4Component::RegisterReflection(registry).IsOk());

    auto float2Type = registry.GetType(MathFloat2Component::StaticTypeHash());
    ASSERT_TRUE(float2Type.IsOk());
    const auto& float2Desc = float2Type.Unwrap().get();

    ASSERT_TRUE(float2Desc.properties.size() == 1);
    EXPECT_TRUE(float2Desc.properties[0].name == "uv");
    EXPECT_TRUE(float2Desc.properties[0].type == core::PropertyType::Float2);
    EXPECT_TRUE(float2Desc.properties[0].access.kind == core::PropertyAccessKind::Callback);

    auto float4Type = registry.GetType(MathFloat4Component::StaticTypeHash());
    ASSERT_TRUE(float4Type.IsOk());
    const auto& float4Desc = float4Type.Unwrap().get();

    ASSERT_TRUE(float4Desc.properties.size() == 1);
    EXPECT_TRUE(float4Desc.properties[0].name == "color");
    EXPECT_TRUE(float4Desc.properties[0].type == core::PropertyType::Float4);
    EXPECT_TRUE(float4Desc.properties[0].access.kind == core::PropertyAccessKind::Callback);
}

TEST(ReflectionMacros, BaseMergeRejectsDuplicatePropertyName) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    auto result = ShadowDerivedComponent::RegisterReflection(registry);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::AlreadyExists);
}

// Test 9: DUCT_VERSION sets property version
TEST(ReflectionMacros, VersionedComponent) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    ASSERT_TRUE(TestComponentVersioned::RegisterReflection(registry).IsOk());

    auto typeRes = registry.GetType(TestComponentVersioned::StaticTypeHash());
    ASSERT_TRUE(typeRes.IsOk());
    const auto& desc = typeRes.Unwrap().get();

    ASSERT_TRUE(desc.properties.size() == 2);
    // Properties sorted by offset
    ASSERT_TRUE(desc.properties[0].version == 1); // oldField
    ASSERT_TRUE(desc.properties[1].version == 2); // newFieldV2

    // schemaVersion should be max of property versions = 2
    ASSERT_TRUE(desc.schemaVersion == 2);
}

// Test 10: ComponentTypeDesc schemaVersion defaults to 1 (no properties)
struct TestEmptyComponent {
    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN(TestEmptyComponent)
DUCT_REFLECT_END()

TEST(ReflectionMacros, EmptyComponentSchemaVersion) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    ASSERT_TRUE(TestEmptyComponent::RegisterReflection(registry).IsOk());

    auto typeRes = registry.GetType(TestEmptyComponent::StaticTypeHash());
    ASSERT_TRUE(typeRes.IsOk());
    const auto& desc = typeRes.Unwrap().get();

    ASSERT_TRUE(desc.properties.empty());
    ASSERT_TRUE(desc.schemaVersion == 1);
}

TEST(ReflectionMacros, StableMacroUsesLiteralHash) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    ASSERT_TRUE(StableMacroComponent::StaticTypeName() == "tests::StableMacroComponent");
    ASSERT_TRUE(StableMacroComponent::StaticTypeHash() ==
                duct::core::StableTypeHash("tests::StableMacroComponent"));
    ASSERT_TRUE(StableMacroComponent::RegisterReflection(registry).IsOk());
    auto typeRes = registry.GetType(StableMacroComponent::StaticTypeHash());
    ASSERT_TRUE(typeRes.IsOk());
    const auto& desc = typeRes.Unwrap().get();
    ASSERT_TRUE(desc.typeName == "tests::StableMacroComponent");
    ASSERT_TRUE(desc.typeHash == duct::core::StableTypeHash("tests::StableMacroComponent"));
}

TEST(ReflectionMacros, StableMacroRejectsHashCollisionWithDifferentName) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);

    core::ComponentTypeDesc collidingDesc;
    collidingDesc.typeHash = StableMacroComponent::StaticTypeHash();
    collidingDesc.typeName = "tests::DifferentStableName";
    collidingDesc.size = sizeof(StableMacroComponent);
    collidingDesc.alignment = alignof(StableMacroComponent);
    ASSERT_TRUE(typeRegistry.RegisterComponent(std::move(collidingDesc)).IsOk());

    auto result = StableMacroComponent::RegisterReflection(registry);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == duct::ErrorCode::AlreadyExists);
}
