#include "engine/core/identity/asset_id.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"

#include <algorithm>
#include <gtest/gtest.h>
#include <limits>

TEST(EnvironmentComponent, DefaultsToActiveNullEnvironment) {
    duct::scene::EnvironmentComponent environment;

    ASSERT_TRUE(environment.environment.IsNull());
    ASSERT_TRUE(environment.isActive);
}

TEST(EnvironmentComponent, AmbientOcclusionDefaultsToEnabledContactOcclusion) {
    const auto ao = duct::scene::EnvironmentComponent{}.AmbientOcclusion();
    EXPECT_TRUE(ao.enabled);
    EXPECT_FLOAT_EQ(ao.radius, 0.45F);
    EXPECT_FLOAT_EQ(ao.intensity, 1.0F);
}

TEST(EnvironmentComponent, EnabledAmbientOcclusionValidatesFiniteAuthoredValues) {
    using namespace duct::scene;
    using Issue = AmbientOcclusionFieldIssue;
    EXPECT_EQ(ValidateAmbientOcclusionFields({.radius = 0.05F, .intensity = 0.0F}), Issue::None);
    EXPECT_EQ(ValidateAmbientOcclusionFields({.radius = 1.0F, .intensity = 1.0F}), Issue::None);
    EXPECT_EQ(ValidateAmbientOcclusionFields({.radius = 0.04F}), Issue::Radius);
    EXPECT_EQ(ValidateAmbientOcclusionFields({.radius = 1.01F}), Issue::Radius);
    EXPECT_EQ(ValidateAmbientOcclusionFields({.intensity = -0.01F}), Issue::Intensity);
    EXPECT_EQ(ValidateAmbientOcclusionFields({.intensity = 1.01F}), Issue::Intensity);
    EXPECT_EQ(ValidateAmbientOcclusionFields({.radius = std::numeric_limits<float>::quiet_NaN()}),
              Issue::Radius);
    EXPECT_EQ(ValidateAmbientOcclusionFields({.intensity = std::numeric_limits<float>::infinity()}),
              Issue::Intensity);
    EXPECT_EQ(
        ValidateAmbientOcclusionFields({.enabled = false, .radius = 0.0F, .intensity = -1.0F}),
        Issue::None);
}

TEST(EnvironmentComponent, EnabledBloomValidatesAuthoredEndpointsAndRejectsNonFiniteValues) {
    using namespace duct::scene;
    using Issue = BloomFieldIssue;
    EXPECT_EQ(EnvironmentComponent{}.Bloom(), (BloomSettings{false, 0.08F, 1.0F, 0.5F, 1.0F}));
    EXPECT_EQ(ValidateBloomFields({true, 0.0F, 0.0F, 0.0F, 0.25F}), Issue::None);
    EXPECT_EQ(ValidateBloomFields({true, 4.0F, 16.0F, 1.0F, 2.0F}), Issue::None);
    EXPECT_EQ(ValidateBloomFields({.enabled = true, .intensity = -0.001F}), Issue::Intensity);
    EXPECT_EQ(ValidateBloomFields({.enabled = true, .threshold = 16.001F}), Issue::Threshold);
    EXPECT_EQ(ValidateBloomFields({.enabled = true, .softKnee = 1.001F}), Issue::SoftKnee);
    EXPECT_EQ(ValidateBloomFields({.enabled = true, .filterRadius = 0.249F}), Issue::FilterRadius);
    EXPECT_EQ(
        ValidateBloomFields({.enabled = true, .threshold = std::numeric_limits<float>::infinity()}),
        Issue::Threshold);
    EXPECT_EQ(ValidateBloomFields(
                  {.enabled = true, .filterRadius = std::numeric_limits<float>::quiet_NaN()}),
              Issue::FilterRadius);
}

TEST(EnvironmentComponent, AntiAliasingDefaultsOffAndRejectsUnknownModes) {
    using namespace duct::scene;
    EXPECT_EQ(EnvironmentComponent{}.AntiAliasing().mode, AntiAliasingMode::Off);
    EXPECT_EQ(ValidateAntiAliasingFields({AntiAliasingMode::Off}), AntiAliasingFieldIssue::None);
    EXPECT_EQ(ValidateAntiAliasingFields({AntiAliasingMode::TAA}), AntiAliasingFieldIssue::None);
    EXPECT_EQ(ValidateAntiAliasingFields({static_cast<AntiAliasingMode>(255)}),
              AntiAliasingFieldIssue::Mode);
}

TEST(EnvironmentComponent, ReflectionExposesEnvironmentRefAsAssetId) {
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(duct::scene::EnvironmentComponent::RegisterReflection(refReg).IsOk());

    auto typeResult =
        typeRegistry.GetComponentType(duct::scene::EnvironmentComponent::StaticTypeHash());
    ASSERT_TRUE(typeResult.IsOk());
    const auto& properties = typeResult.Unwrap().get().properties;
    auto environmentIt = std::find_if(
        properties.begin(), properties.end(),
        [](const duct::core::PropertyInfo& property) { return property.name == "environment"; });
    ASSERT_TRUE(environmentIt != properties.end());

    ASSERT_TRUE(environmentIt->type == duct::core::PropertyType::AssetId);
    ASSERT_TRUE(environmentIt->size == sizeof(duct::core::AssetId));
    ASSERT_TRUE(environmentIt->access.kind == duct::core::PropertyAccessKind::Callback);
}

TEST(EnvironmentComponent, BinaryRoundTripOmitsTheCachedResourceHandle) {
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(duct::scene::EnvironmentComponent::RegisterReflection(refReg).IsOk());

    duct::scene::EnvironmentComponent original;
    original.environment.assetId = duct::core::AssetId{0x1010U, 0x2020U};
    original.environment.CacheHandle({42, 5});
    original.isActive = false;

    duct::serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(
        writer.WriteObject(&original, duct::scene::EnvironmentComponent::StaticTypeHash()).IsOk());
    auto blob = writer.EndDocument().Unwrap();

    duct::serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(blob).IsOk());
    ASSERT_TRUE(reader.ValidateChecksum().IsOk());

    duct::scene::EnvironmentComponent loaded;
    loaded.environment.CacheHandle({99, 7});
    ASSERT_TRUE(
        reader.ReadObject(&loaded, duct::scene::EnvironmentComponent::StaticTypeHash()).IsOk());

    ASSERT_TRUE((loaded.environment.assetId == duct::core::AssetId{0x1010U, 0x2020U}));
    ASSERT_TRUE(loaded.environment.GetCachedHandle().IsNull());
    ASSERT_TRUE(!loaded.isActive);
}

TEST(EnvironmentComponent, ExposureEVControlsLinearMultiplierInStops) {
    using duct::scene::ComputeExposureMultiplier;
    EXPECT_EQ(ComputeExposureMultiplier(0, 0), 1.0F);
    EXPECT_EQ(ComputeExposureMultiplier(2, 0), 0.25F);
    EXPECT_EQ(ComputeExposureMultiplier(-2, 0), 4.0F);
    EXPECT_EQ(ComputeExposureMultiplier(0, 1), 2.0F);
    EXPECT_EQ(ComputeExposureMultiplier(2, 1), 0.5F);
    EXPECT_EQ(ComputeExposureMultiplier(-2, 1), 8.0F);
}

TEST(EnvironmentComponent, ExposureRejectsValuesOutsideTheAuthoredDomain) {
    using namespace duct::scene;
    using Issue = ExposureFieldIssue;
    EXPECT_EQ(ValidateExposureFields({}), Issue::None);
    EXPECT_EQ(ValidateExposureFields({.exposureMode = static_cast<ExposureMode>(2)}), Issue::Mode);
    EXPECT_EQ(ValidateExposureFields({.manualEV = std::numeric_limits<float>::quiet_NaN()}),
              Issue::ManualEV);
    EXPECT_EQ(ValidateExposureFields({.compensationEV = 8.01F}), Issue::Compensation);
    EXPECT_EQ(ValidateExposureFields({.minEV = 2, .maxEV = 1}), Issue::EVRange);
    EXPECT_EQ(ValidateExposureFields({.minEV = 2, .maxEV = 2}), Issue::None);
    EXPECT_EQ(ValidateExposureFields({.lowPercent = 90, .highPercent = 90}), Issue::Percentiles);
    EXPECT_EQ(ValidateExposureFields({.highPercent = 101}), Issue::Percentiles);
    EXPECT_EQ(ValidateExposureFields({.speedUp = 0.09F}), Issue::Speed);
    EXPECT_EQ(ValidateExposureFields({.speedDown = 16.01F}), Issue::Speed);
    EXPECT_EQ(ValidateExposureFields({.speedDown = std::numeric_limits<float>::infinity()}),
              Issue::Speed);
}

TEST(EnvironmentComponent, ExposurePercentilesMustEncloseAtLeastOneBasisPoint) {
    using duct::scene::ExposurePercentToBasisPoints;
    using Issue = duct::scene::ExposureFieldIssue;
    using duct::scene::ValidateExposureFields;
    EXPECT_EQ(ValidateExposureFields({.lowPercent = 49.999F, .highPercent = 50.001F}),
              Issue::Percentiles);
    EXPECT_EQ(ValidateExposureFields({.lowPercent = 49.99F, .highPercent = 50.00F}), Issue::None);
    EXPECT_EQ(ExposurePercentToBasisPoints(49.99F), 4999U);
    EXPECT_EQ(ExposurePercentToBasisPoints(50.00F), 5000U);
}
