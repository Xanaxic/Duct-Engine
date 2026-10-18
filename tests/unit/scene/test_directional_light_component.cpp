#include "engine/core/math/epsilon.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/scene/components/light.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"

#include <gtest/gtest.h>

using namespace duct;

TEST(DirectionalLightComponent, DirectionalLightDefaults) {
    scene::DirectionalLight light;
    ASSERT_TRUE(light.directionTowardLight.x == 0.0F);
    ASSERT_TRUE(light.directionTowardLight.y == 1.0F);
    ASSERT_TRUE(light.directionTowardLight.z == 0.0F);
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

    ASSERT_TRUE(desc.properties.size() == 7);
    ASSERT_TRUE(desc.properties[0].name == "directionTowardLight");
    ASSERT_TRUE(desc.properties[0].type == core::PropertyType::Float3);
    ASSERT_TRUE(desc.properties[1].name == "color");
    ASSERT_TRUE(desc.properties[1].type == core::PropertyType::Float3);
    ASSERT_TRUE(desc.properties[2].name == "intensity");
    ASSERT_TRUE(desc.properties[2].type == core::PropertyType::Float32);
    ASSERT_TRUE(desc.properties[3].name == "ambientStrength");
    ASSERT_TRUE(desc.properties[3].type == core::PropertyType::Float32);
}

TEST(DirectionalLightComponent, DirectionalLightBinaryRoundTrip) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);
    ASSERT_TRUE(scene::DirectionalLight::RegisterReflection(registry).IsOk());

    scene::DirectionalLight original;
    original.directionTowardLight = duct::math::float3{0.0F, -1.0F, 0.5F};
    original.color = duct::math::float3{0.75F, 0.8F, 1.0F};
    original.intensity = 3.5F;
    original.ambientStrength = 0.08F;
    original.castsShadow = true;
    original.shadowDepthBias = 0.75F;
    original.shadowNormalOffset = 1.75F;

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, scene::DirectionalLight::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument().Unwrap();

    serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    ASSERT_TRUE(reader.ValidateChecksum().IsOk());

    scene::DirectionalLight restored;
    ASSERT_TRUE(reader.ReadObject(&restored, scene::DirectionalLight::StaticTypeHash()).IsOk());

    ASSERT_TRUE(
        duct::math::NearlyEqual(restored.directionTowardLight, original.directionTowardLight));
    ASSERT_TRUE(duct::math::NearlyEqual(restored.color, original.color));
    ASSERT_TRUE(duct::math::NearlyEqual(restored.intensity, original.intensity));
    ASSERT_TRUE(duct::math::NearlyEqual(restored.ambientStrength, original.ambientStrength));
    EXPECT_TRUE(restored.castsShadow);
    EXPECT_FLOAT_EQ(restored.shadowDepthBias, original.shadowDepthBias);
    EXPECT_FLOAT_EQ(restored.shadowNormalOffset, original.shadowNormalOffset);
}

TEST(DirectionalLightComponent, ShadowsRequireExplicitEnablement) {
    const scene::DirectionalLight light;
    EXPECT_FALSE(light.castsShadow);
    EXPECT_FLOAT_EQ(light.shadowDepthBias, 1.0F);
    EXPECT_FLOAT_EQ(light.shadowNormalOffset, 1.0F);
}
