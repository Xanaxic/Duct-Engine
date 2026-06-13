// Unit tests for enum-property reflection (spec §E4-A).
//
// Covers the property-to-enum bridge added for the read-only Inspector:
//   - an enum-typed field declared with DUCT_ENUM_PROPERTY reports
//     PropertyType::Enum and the correct enumHash + underlying size
//   - DUCT_REGISTER_ENUM_BEGIN/VALUE/END registers an EnumTypeDesc whose
//     GetName/GetValue round-trip the enumerators
//   - the stored value (underlying integer) resolves to its name via the
//     property's enumHash -> TypeRegistry::GetEnumType -> GetName chain
//   - enum registration is idempotent for an identical enum

#include "engine/core/reflection/type_registry.h"
#include "engine/serialization/reflection_macros.h"
#include "engine/serialization/reflection_registry.h"

#include <cstdint>
#include <gtest/gtest.h>

using namespace duct;

namespace {

enum class TestProjection : std::uint8_t {
    Perspective = 0,
    Orthographic = 1,
};

#define TEST_PROJECTION_STABLE_NAME "tests::TestProjection"

struct EnumPropComponent {
    TestProjection projection = TestProjection::Perspective;
    float fovY = 1.0F;

    DUCT_REFLECT()
};

} // namespace

DUCT_REFLECT_BEGIN_STABLE(EnumPropComponent, "tests::EnumPropComponent")
DUCT_REGISTER_ENUM_BEGIN(TestProjection, TEST_PROJECTION_STABLE_NAME)
    DUCT_ENUM_VALUE(TestProjection, Perspective)
    DUCT_ENUM_VALUE(TestProjection, Orthographic)
DUCT_REGISTER_ENUM_END(registry);
DUCT_ENUM_PROPERTY(projection, "Projection", TEST_PROJECTION_STABLE_NAME)
DUCT_PROPERTY(fovY, "FOV Y")
DUCT_REFLECT_END()

namespace {

TEST(EnumReflection, EnumPropertyHasEnumTypeAndHash) {
    core::TypeRegistry registry;
    serial::ReflectionRegistry refReg(registry);
    ASSERT_TRUE(EnumPropComponent::RegisterReflection(refReg).IsOk());

    auto typeResult = registry.GetComponentType(EnumPropComponent::StaticTypeHash());
    ASSERT_TRUE(typeResult.IsOk());
    const auto& desc = typeResult.Unwrap().get();

    const core::PropertyInfo* projectionProp = nullptr;
    for (const auto& prop : desc.properties) {
        if (prop.name == "projection") {
            projectionProp = &prop;
        }
    }
    ASSERT_NE(projectionProp, nullptr);
    EXPECT_EQ(projectionProp->type, core::PropertyType::Enum);
    EXPECT_EQ(projectionProp->enumHash, core::StableTypeHash(TEST_PROJECTION_STABLE_NAME));
    // Stored as the underlying integer (uint8_t), not a wide int.
    EXPECT_EQ(projectionProp->size, sizeof(TestProjection));
}

TEST(EnumReflection, NonEnumPropertyHasZeroEnumHash) {
    core::TypeRegistry registry;
    serial::ReflectionRegistry refReg(registry);
    ASSERT_TRUE(EnumPropComponent::RegisterReflection(refReg).IsOk());
    const auto& desc = registry.GetComponentType(EnumPropComponent::StaticTypeHash()).Unwrap().get();

    for (const auto& prop : desc.properties) {
        if (prop.name == "fovY") {
            EXPECT_EQ(prop.type, core::PropertyType::Float32);
            EXPECT_EQ(prop.enumHash, 0u);
        }
    }
}

TEST(EnumReflection, RegisteredEnumRoundTripsNameAndValue) {
    core::TypeRegistry registry;
    serial::ReflectionRegistry refReg(registry);
    ASSERT_TRUE(EnumPropComponent::RegisterReflection(refReg).IsOk());

    auto enumResult = registry.GetEnumType(core::StableTypeHash(TEST_PROJECTION_STABLE_NAME));
    ASSERT_TRUE(enumResult.IsOk());
    const auto& enumDesc = enumResult.Unwrap().get();

    auto name0 = enumDesc.GetName(0);
    ASSERT_TRUE(name0.IsOk());
    EXPECT_EQ(name0.Unwrap(), "Perspective");
    auto name1 = enumDesc.GetName(1);
    ASSERT_TRUE(name1.IsOk());
    EXPECT_EQ(name1.Unwrap(), "Orthographic");

    auto value = enumDesc.GetValue("Orthographic");
    ASSERT_TRUE(value.IsOk());
    EXPECT_EQ(value.Unwrap(), 1);

    // Unregistered integer -> explicit error, not a silent default.
    EXPECT_TRUE(enumDesc.GetName(99).IsErr());
}

TEST(EnumReflection, StoredValueResolvesToNameViaProperty) {
    core::TypeRegistry registry;
    serial::ReflectionRegistry refReg(registry);
    ASSERT_TRUE(EnumPropComponent::RegisterReflection(refReg).IsOk());
    const auto& desc = registry.GetComponentType(EnumPropComponent::StaticTypeHash()).Unwrap().get();

    EnumPropComponent instance;
    instance.projection = TestProjection::Orthographic;

    const core::PropertyInfo* projectionProp = nullptr;
    for (const auto& prop : desc.properties) {
        if (prop.name == "projection") {
            projectionProp = &prop;
        }
    }
    ASSERT_NE(projectionProp, nullptr);

    // Read the underlying integer through the property accessor.
    std::uint8_t raw = 0;
    ASSERT_TRUE(projectionProp->CopyValue(&instance, &raw).IsOk());
    EXPECT_EQ(raw, 1u);

    // Resolve integer -> name via the property's enumHash (the Inspector path).
    auto enumResult = registry.GetEnumType(projectionProp->enumHash);
    ASSERT_TRUE(enumResult.IsOk());
    auto name = enumResult.Unwrap().get().GetName(static_cast<std::int64_t>(raw));
    ASSERT_TRUE(name.IsOk());
    EXPECT_EQ(name.Unwrap(), "Orthographic");
}

TEST(EnumReflection, EnumRegistrationIsIdempotent) {
    core::TypeRegistry registry;
    serial::ReflectionRegistry refReg(registry);
    // Registering the same component (hence the same enum) twice must succeed.
    ASSERT_TRUE(EnumPropComponent::RegisterReflection(refReg).IsOk());
    ASSERT_TRUE(EnumPropComponent::RegisterReflection(refReg).IsOk());
    EXPECT_TRUE(refReg.ContainsEnum(core::StableTypeHash(TEST_PROJECTION_STABLE_NAME)));
}

} // namespace
