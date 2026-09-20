#include "engine/replication/replication_component_set.h"
#include "engine/replication/replication_schema.h"
#include "engine/scene/components/transform.h"
#include "engine/serialization/reflection_registry.h"

#include <gtest/gtest.h>

#include <string>

using duct::core::PropertyHints;
using duct::core::TypeRegistry;
using duct::replication::BuildSchema;
using duct::replication::ComponentSet;
using duct::scene::Transform;
using duct::serial::ReflectionRegistry;

namespace {

void RegisterTransform(TypeRegistry& typeRegistry) {
    ReflectionRegistry reflection(typeRegistry);
    ASSERT_TRUE(Transform::RegisterReflection(reflection).IsOk());
}

} // namespace

TEST(ReplicationSchema, ComponentSetRequiresExplicitRegistration) {
    ComponentSet set;
    ASSERT_TRUE(set.RegisterComponent<Transform>().IsOk());
    EXPECT_TRUE(set.Contains(Transform::StaticTypeHash()));
    EXPECT_EQ(set.RegisteredTypeHashes().size(), 1U);
    EXPECT_EQ(set.RegisterComponent<Transform>().GetError().Code(), duct::ErrorCode::AlreadyExists);
}

TEST(ReplicationSchema, BuildSelectsReplicatedTransformPropertiesOnly) {
    TypeRegistry typeRegistry;
    RegisterTransform(typeRegistry);
    ComponentSet set;
    ASSERT_TRUE(set.RegisterComponent<Transform>().IsOk());

    auto schemaResult = BuildSchema(typeRegistry, set);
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
    ComponentSet emptySet;

    auto schemaResult = BuildSchema(typeRegistry, emptySet);
    ASSERT_TRUE(schemaResult.IsErr());
    EXPECT_EQ(schemaResult.GetError().Code(), duct::ErrorCode::ComponentTypeNotFound);
    const std::string message{schemaResult.GetError().Message()};
    EXPECT_NE(message.find("Transform"), std::string::npos);
    EXPECT_NE(message.find("typeHash"), std::string::npos);
}

TEST(ReplicationSchema, EmptyComponentSetIsInvalidEvenWithoutReplicatedMetadata) {
    TypeRegistry typeRegistry;
    ComponentSet emptySet;

    auto schemaResult = BuildSchema(typeRegistry, emptySet);
    ASSERT_TRUE(schemaResult.IsErr());
    EXPECT_EQ(schemaResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ReplicationSchema, RejectsReplicatedPropertiesThatCannotBeWritten) {
    TypeRegistry source;
    RegisterTransform(source);
    const auto original = source.GetComponentType(Transform::StaticTypeHash());
    ASSERT_TRUE(original.IsOk());
    ComponentSet set;
    ASSERT_TRUE(set.RegisterComponent<Transform>().IsOk());

    for (const auto restriction : {PropertyHints::ReadOnly, PropertyHints::Hidden}) {
        auto desc = original.Unwrap().get();
        auto& property = desc.properties.front();
        ASSERT_TRUE(property.HasHint(PropertyHints::Replicated));
        property.hints = property.hints | restriction;
        TypeRegistry registry;
        ASSERT_TRUE(registry.RegisterComponent(std::move(desc)).IsOk());

        const auto schema = BuildSchema(registry, set);
        ASSERT_TRUE(schema.IsErr());
        EXPECT_EQ(schema.GetError().Code(), duct::ErrorCode::InvalidData);
        EXPECT_NE(std::string(schema.GetError().Message()).find("position"), std::string::npos);
    }
}

TEST(ReplicationSchema, RejectsReplicatedPropertiesWithoutWriteAccess) {
    TypeRegistry source;
    RegisterTransform(source);
    const auto original = source.GetComponentType(Transform::StaticTypeHash());
    ASSERT_TRUE(original.IsOk());
    ComponentSet set;
    ASSERT_TRUE(set.RegisterComponent<Transform>().IsOk());

    for (const auto kind :
         {duct::core::PropertyAccessKind::None, duct::core::PropertyAccessKind::Callback}) {
        auto desc = original.Unwrap().get();
        auto& property = desc.properties.front();
        property.access.kind = kind;
        if (kind == duct::core::PropertyAccessKind::Callback) {
            TypeRegistry writable;
            ASSERT_TRUE(writable.RegisterComponent(desc).IsOk());
            EXPECT_TRUE(BuildSchema(writable, set).IsOk());
        }
        property.access.setter = nullptr;
        ASSERT_TRUE(property.CanWrite());
        TypeRegistry registry;
        ASSERT_TRUE(registry.RegisterComponent(std::move(desc)).IsOk());

        const auto schema = BuildSchema(registry, set);
        EXPECT_TRUE(schema.IsErr()) << "Missing write access was accepted: " << int(kind);
        if (schema.IsErr()) {
            EXPECT_EQ(schema.GetError().Code(), duct::ErrorCode::InvalidData);
            EXPECT_NE(std::string(schema.GetError().Message()).find("position"), std::string::npos);
        }
    }
}
