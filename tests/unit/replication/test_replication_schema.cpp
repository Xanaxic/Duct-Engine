#include "engine/replication/replication_component_set.h"
#include "engine/replication/replication_schema.h"
#include "engine/scene/components/transform.h"
#include "engine/serialization/reflection_registry.h"

#include <gtest/gtest.h>

#include <string>

using duct::core::PropertyHints;
using duct::core::TypeRegistry;
using duct::replication::BuildReplicationSchema;
using duct::replication::ReplicationComponentSet;
using duct::scene::Transform;
using duct::serial::ReflectionRegistry;

namespace {

auto RegisterTransform(TypeRegistry& typeRegistry) -> void {
    ReflectionRegistry reflection(typeRegistry);
    ASSERT_TRUE(Transform::RegisterReflection(reflection).IsOk());
}

} // namespace

TEST(ReplicationSchema, ComponentSetRequiresExplicitRegistration) {
    ReplicationComponentSet set;
    ASSERT_TRUE(set.RegisterReplicatedComponent<Transform>().IsOk());
    EXPECT_TRUE(set.Contains(Transform::StaticTypeHash()));
    EXPECT_EQ(set.RegisteredTypeHashes().size(), 1U);
    EXPECT_EQ(set.RegisterReplicatedComponent<Transform>().GetError().Code(), duct::ErrorCode::AlreadyExists);
}

TEST(ReplicationSchema, BuildSelectsReplicatedTransformPropertiesOnly) {
    TypeRegistry typeRegistry;
    RegisterTransform(typeRegistry);
    ReplicationComponentSet set;
    ASSERT_TRUE(set.RegisterReplicatedComponent<Transform>().IsOk());

    auto schemaResult = BuildReplicationSchema(typeRegistry, set);
    ASSERT_TRUE(schemaResult.IsOk()) << schemaResult.GetError().Message();
    const auto& components = schemaResult.Unwrap().Components();
    ASSERT_EQ(components.size(), 1U);
    const auto& transform = components[0];

    ASSERT_EQ(transform.typeHash, Transform::StaticTypeHash());
    ASSERT_EQ(transform.properties.size(), 2U);
    EXPECT_EQ(transform.properties[0].name, "position");
    EXPECT_EQ(transform.properties[0].wireSize, 12U);
    EXPECT_TRUE(transform.properties[0].property->HasHint(PropertyHints::Replicated));
    EXPECT_EQ(transform.properties[1].name, "rotation");
    EXPECT_EQ(transform.properties[1].wireSize, 16U);
    EXPECT_EQ(transform.schemaHash, 0xf4e11c922c16a1f7ULL);
}

TEST(ReplicationSchema, ReplicatedMetadataWithoutComponentSetRegistrationFailsAudit) {
    TypeRegistry typeRegistry;
    RegisterTransform(typeRegistry);
    ReplicationComponentSet emptySet;

    auto schemaResult = BuildReplicationSchema(typeRegistry, emptySet);
    ASSERT_TRUE(schemaResult.IsErr());
    EXPECT_EQ(schemaResult.GetError().Code(), duct::ErrorCode::ComponentTypeNotFound);
    const std::string message{schemaResult.GetError().Message()};
    EXPECT_NE(message.find("Transform"), std::string::npos);
    EXPECT_NE(message.find("typeHash"), std::string::npos);
}

TEST(ReplicationSchema, EmptyComponentSetIsInvalidEvenWithoutReplicatedMetadata) {
    TypeRegistry typeRegistry;
    ReplicationComponentSet emptySet;

    auto schemaResult = BuildReplicationSchema(typeRegistry, emptySet);
    ASSERT_TRUE(schemaResult.IsErr());
    EXPECT_EQ(schemaResult.GetError().Code(), duct::ErrorCode::InvalidData);
}
