#include "engine/core/identity/asset_id.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"

#include <algorithm>
#include <gtest/gtest.h>

TEST(EnvironmentComponent, DefaultsToActiveNullEnvironment) {
    duct::scene::EnvironmentComponent environment;

    ASSERT_TRUE(environment.environment.IsNull());
    ASSERT_TRUE(environment.isActive);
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

TEST(EnvironmentComponent, BinaryRoundTripStoresAssetIdOnly) {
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
