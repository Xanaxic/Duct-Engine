#include "engine/core/math/epsilon.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/scene/components/light.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"

#include <cassert>

using namespace duct;

static void TestDirectionalLightDefaults() {
    scene::DirectionalLight light;
    assert(light.directionTowardLight.x == 0.0F);
    assert(light.directionTowardLight.y == 1.0F);
    assert(light.directionTowardLight.z == 0.0F);
    assert(light.color.x == 1.0F);
    assert(light.color.y == 1.0F);
    assert(light.color.z == 1.0F);
    assert(light.intensity == 1.0F);
    assert(math::NearlyEqual(light.ambientStrength, 0.03F));
}

static void TestDirectionalLightReflection() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);
    assert(scene::DirectionalLight::RegisterReflection(registry).IsOk());

    auto typeRes = registry.GetType(scene::DirectionalLight::StaticTypeHash());
    assert(typeRes.IsOk());
    const auto& desc = typeRes.Unwrap().get();

    assert(desc.properties.size() == 4);
    assert(desc.properties[0].name == "directionTowardLight");
    assert(desc.properties[0].type == core::PropertyType::Float3);
    assert(desc.properties[1].name == "color");
    assert(desc.properties[1].type == core::PropertyType::Float3);
    assert(desc.properties[2].name == "intensity");
    assert(desc.properties[2].type == core::PropertyType::Float32);
    assert(desc.properties[3].name == "ambientStrength");
    assert(desc.properties[3].type == core::PropertyType::Float32);
}

static void TestDirectionalLightBinaryRoundTrip() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry registry(typeRegistry);
    assert(scene::DirectionalLight::RegisterReflection(registry).IsOk());

    scene::DirectionalLight original;
    original.directionTowardLight = math::float3{0.0F, -1.0F, 0.5F};
    original.color = math::float3{0.75F, 0.8F, 1.0F};
    original.intensity = 3.5F;
    original.ambientStrength = 0.08F;

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    assert(writer.WriteObject(&original, scene::DirectionalLight::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument();

    serial::BinaryReader reader(typeRegistry);
    assert(reader.BeginDocument(data).IsOk());
    assert(reader.ValidateChecksum().IsOk());

    scene::DirectionalLight restored;
    assert(reader.ReadObject(&restored, scene::DirectionalLight::StaticTypeHash()).IsOk());

    assert(math::NearlyEqual(restored.directionTowardLight, original.directionTowardLight));
    assert(math::NearlyEqual(restored.color, original.color));
    assert(math::NearlyEqual(restored.intensity, original.intensity));
    assert(math::NearlyEqual(restored.ambientStrength, original.ambientStrength));
}

int main() {
    TestDirectionalLightDefaults();
    TestDirectionalLightReflection();
    TestDirectionalLightBinaryRoundTrip();
    return 0;
}
