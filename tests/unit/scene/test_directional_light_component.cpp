#include "engine/core/math/epsilon.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/scene/components/light.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"

#include <array>
#include <gtest/gtest.h>
#include <ranges>
#include <string_view>

using namespace duct;

TEST(DirectionalLightComponent, DirectionalLightDefaults) {
    scene::DirectionalLight light;
    ASSERT_TRUE(light.color.x == 1.0F);
    ASSERT_TRUE(light.color.y == 1.0F);
    ASSERT_TRUE(light.color.z == 1.0F);
    ASSERT_TRUE(light.intensity == 1.0F);
    ASSERT_TRUE(duct::math::NearlyEqual(light.ambientStrength, 0.03F));
}

TEST(DirectionalLightComponent, DirectionalLightReflection) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);
    ASSERT_TRUE(scene::DirectionalLight::RegisterReflection(registry).IsOk());

    auto typeRes = registry.GetType(scene::DirectionalLight::StaticTypeHash());
    ASSERT_TRUE(typeRes.IsOk());
    const auto& desc = typeRes.Unwrap().get();

    EXPECT_EQ(desc.schemaVersion, 7U);
    constexpr std::array<std::string_view, 11> names{"color",
                                                     "intensity",
                                                     "ambientStrength",
                                                     "shadowDepthBias",
                                                     "shadowNormalOffset",
                                                     "shadowDistance",
                                                     "castsShadow",
                                                     "angularDiameter",
                                                     "volumetricScattering",
                                                     "contactShadowLength",
                                                     "lightShaftIntensity"};
    ASSERT_EQ(desc.properties.size(), names.size());
    for (const auto name : names) {
        const auto property = std::ranges::find(desc.properties, name, &core::PropertyInfo::name);
        ASSERT_NE(property, desc.properties.end()) << name;
        EXPECT_EQ(property->type, name == "color"         ? core::PropertyType::Float3
                                  : name == "castsShadow" ? core::PropertyType::Bool
                                                          : core::PropertyType::Float32)
            << name;
    }
    EXPECT_EQ(desc.properties.back().name, "lightShaftIntensity");
}

TEST(DirectionalLightComponent, DirectionalLightBinaryRoundTrip) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);
    ASSERT_TRUE(scene::DirectionalLight::RegisterReflection(registry).IsOk());

    scene::DirectionalLight original;
    original.color = duct::math::float3{0.75F, 0.8F, 1.0F};
    original.intensity = 3.5F;
    original.ambientStrength = 0.08F;
    original.castsShadow = true;
    original.shadowDepthBias = 0.75F;
    original.shadowNormalOffset = 1.75F;
    original.shadowDistance = 75.0F;
    original.angularDiameter = 0.035F;
    original.contactShadowLength = 0.27F;
    original.lightShaftIntensity = 0.64F;

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, scene::DirectionalLight::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument().Unwrap();

    serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    ASSERT_TRUE(reader.ValidateChecksum().IsOk());

    scene::DirectionalLight restored;
    ASSERT_TRUE(reader.ReadObject(&restored, scene::DirectionalLight::StaticTypeHash()).IsOk());

    ASSERT_TRUE(duct::math::NearlyEqual(restored.color, original.color));
    ASSERT_TRUE(duct::math::NearlyEqual(restored.intensity, original.intensity));
    ASSERT_TRUE(duct::math::NearlyEqual(restored.ambientStrength, original.ambientStrength));
    EXPECT_TRUE(restored.castsShadow);
    EXPECT_FLOAT_EQ(restored.shadowDepthBias, original.shadowDepthBias);
    EXPECT_FLOAT_EQ(restored.shadowNormalOffset, original.shadowNormalOffset);
    EXPECT_FLOAT_EQ(restored.shadowDistance, original.shadowDistance);
    EXPECT_FLOAT_EQ(restored.angularDiameter, original.angularDiameter);
    EXPECT_FLOAT_EQ(restored.contactShadowLength, original.contactShadowLength);
    EXPECT_FLOAT_EQ(restored.lightShaftIntensity, original.lightShaftIntensity);
}

TEST(DirectionalLightComponent, ShadowsRequireExplicitEnablement) {
    const scene::DirectionalLight light;
    EXPECT_FALSE(light.castsShadow);
    EXPECT_FLOAT_EQ(light.shadowDepthBias, 1.0F);
    EXPECT_FLOAT_EQ(light.shadowNormalOffset, 1.0F);
    EXPECT_FLOAT_EQ(light.shadowDistance, 100.0F);
    EXPECT_FLOAT_EQ(light.angularDiameter * (180.0F / math::kPi), 0.53F);
}
