#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/name_tag.h"
#include "engine/scene/components/transform.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"

#include <gtest/gtest.h>

using namespace duct;

TEST(SceneComponents, TransformDefaults) {
    scene::Transform t;
    ASSERT_TRUE(t.position.x == 0.0F);
    ASSERT_TRUE(t.position.y == 0.0F);
    ASSERT_TRUE(t.position.z == 0.0F);
    ASSERT_TRUE(t.rotation.x == 0.0F);
    ASSERT_TRUE(t.rotation.y == 0.0F);
    ASSERT_TRUE(t.rotation.z == 0.0F);
    ASSERT_TRUE(t.rotation.w == 1.0F);
    ASSERT_TRUE(t.scale.x == 1.0F);
    ASSERT_TRUE(t.scale.y == 1.0F);
    ASSERT_TRUE(t.scale.z == 1.0F);
}

TEST(SceneComponents, LocalToWorldDefaults) {
    scene::LocalToWorld ltw;
    auto identity = duct::math::float4x4::Identity();
    ASSERT_TRUE(ltw.matrix == identity);
}

TEST(SceneComponents, ParentDefaults) {
    scene::Parent p;
    ASSERT_TRUE(p.entity.IsNull());
}

TEST(SceneComponents, ChildrenDefaults) {
    scene::Children c;
    ASSERT_TRUE(c.entities.empty());
}

TEST(SceneComponents, NameDefaults) {
    scene::Name n;
    ASSERT_TRUE(n.value.empty());
}

TEST(SceneComponents, TagDefaults) {
    scene::Tag t;
    ASSERT_TRUE(t.value.empty());
}

TEST(SceneComponents, TransformReflection) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);
    ASSERT_TRUE(scene::Transform::RegisterReflection(registry).IsOk());

    auto typeRes = registry.GetType(scene::Transform::StaticTypeHash());
    ASSERT_TRUE(typeRes.IsOk());
    const auto& desc = typeRes.Unwrap().get();

    ASSERT_TRUE(desc.properties.size() == 3);
    ASSERT_TRUE(desc.properties[0].name == "position");
    ASSERT_TRUE(desc.properties[0].type == core::PropertyType::Float3);
    ASSERT_TRUE(desc.properties[0].HasHint(core::PropertyHints::Replicated));
    ASSERT_TRUE(desc.properties[1].name == "rotation");
    ASSERT_TRUE(desc.properties[1].type == core::PropertyType::Quat);
    ASSERT_TRUE(desc.properties[1].HasHint(core::PropertyHints::Replicated));
    ASSERT_TRUE(desc.properties[2].name == "scale");
    ASSERT_TRUE(desc.properties[2].type == core::PropertyType::Float3);
    ASSERT_FALSE(desc.properties[2].HasHint(core::PropertyHints::Replicated));
}

TEST(SceneComponents, TransformBinaryRoundTrip) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);
    ASSERT_TRUE(scene::Transform::RegisterReflection(registry).IsOk());

    scene::Transform original;
    original.position = duct::math::float3{1.0F, 2.0F, 3.0F};
    original.rotation = duct::math::Quat{0.1F, 0.2F, 0.3F, 0.4F};
    original.scale = duct::math::float3{2.0F, 2.0F, 2.0F};

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, scene::Transform::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument().Unwrap();

    serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());

    scene::Transform restored;
    ASSERT_TRUE(reader.ReadObject(&restored, scene::Transform::StaticTypeHash()).IsOk());

    ASSERT_TRUE(restored.position.x == original.position.x);
    ASSERT_TRUE(restored.position.y == original.position.y);
    ASSERT_TRUE(restored.position.z == original.position.z);
    ASSERT_TRUE(restored.rotation.x == original.rotation.x);
    ASSERT_TRUE(restored.rotation.y == original.rotation.y);
    ASSERT_TRUE(restored.rotation.z == original.rotation.z);
    ASSERT_TRUE(restored.rotation.w == original.rotation.w);
    ASSERT_TRUE(restored.scale.x == original.scale.x);
    ASSERT_TRUE(restored.scale.y == original.scale.y);
    ASSERT_TRUE(restored.scale.z == original.scale.z);
}
