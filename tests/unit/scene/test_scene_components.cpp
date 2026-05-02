#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/name_tag.h"
#include "engine/scene/components/transform.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"

#include <cassert>

using namespace duct;

static void TestTransformDefaults() {
    scene::Transform t;
    assert(t.position.x == 0.0F);
    assert(t.position.y == 0.0F);
    assert(t.position.z == 0.0F);
    assert(t.rotation.x == 0.0F);
    assert(t.rotation.y == 0.0F);
    assert(t.rotation.z == 0.0F);
    assert(t.rotation.w == 1.0F);
    assert(t.scale.x == 1.0F);
    assert(t.scale.y == 1.0F);
    assert(t.scale.z == 1.0F);
}

static void TestLocalToWorldDefaults() {
    scene::LocalToWorld ltw;
    auto identity = math::float4x4::Identity();
    assert(ltw.matrix == identity);
}

static void TestParentDefaults() {
    scene::Parent p;
    assert(p.entity.IsNull());
}

static void TestChildrenDefaults() {
    scene::Children c;
    assert(c.entities.empty());
}

static void TestNameDefaults() {
    scene::Name n;
    assert(n.value.empty());
}

static void TestTagDefaults() {
    scene::Tag t;
    assert(t.value.empty());
}

static void TestTransformReflection() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);
    assert(scene::Transform::RegisterReflection(registry).IsOk());

    auto typeRes = registry.GetType(scene::Transform::StaticTypeHash());
    assert(typeRes.IsOk());
    const auto& desc = typeRes.Unwrap().get();

    assert(desc.properties.size() == 3);
    assert(desc.properties[0].name == "position");
    assert(desc.properties[0].type == core::PropertyType::Float3);
    assert(desc.properties[1].name == "rotation");
    assert(desc.properties[1].type == core::PropertyType::Quat);
    assert(desc.properties[2].name == "scale");
    assert(desc.properties[2].type == core::PropertyType::Float3);
}

static void TestTransformBinaryRoundTrip() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);
    assert(scene::Transform::RegisterReflection(registry).IsOk());

    scene::Transform original;
    original.position = math::float3{1.0F, 2.0F, 3.0F};
    original.rotation = math::Quat{0.1F, 0.2F, 0.3F, 0.4F};
    original.scale = math::float3{2.0F, 2.0F, 2.0F};

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    assert(writer.WriteObject(&original, scene::Transform::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument();

    serial::BinaryReader reader(typeRegistry);
    assert(reader.BeginDocument(data).IsOk());

    scene::Transform restored;
    assert(reader.ReadObject(&restored, scene::Transform::StaticTypeHash()).IsOk());

    assert(restored.position.x == original.position.x);
    assert(restored.position.y == original.position.y);
    assert(restored.position.z == original.position.z);
    assert(restored.rotation.x == original.rotation.x);
    assert(restored.rotation.y == original.rotation.y);
    assert(restored.rotation.z == original.rotation.z);
    assert(restored.rotation.w == original.rotation.w);
    assert(restored.scale.x == original.scale.x);
    assert(restored.scale.y == original.scale.y);
    assert(restored.scale.z == original.scale.z);
}

int main() {
    TestTransformDefaults();
    TestLocalToWorldDefaults();
    TestParentDefaults();
    TestChildrenDefaults();
    TestNameDefaults();
    TestTagDefaults();
    TestTransformReflection();
    TestTransformBinaryRoundTrip();

    return 0;
}
