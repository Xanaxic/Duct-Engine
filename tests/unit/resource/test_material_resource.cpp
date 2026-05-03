#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"

#include <cassert>
#include <utility>

static void TestMaterialResourceDefaults() {
    duct::resource::MaterialResource mat;

    const auto& albedo = mat.GetAlbedoFactor();
    assert(albedo.x == 1.0f);
    assert(albedo.y == 1.0f);
    assert(albedo.z == 1.0f);
    assert(albedo.w == 1.0f);
    assert(mat.GetMetallicFactor() == 0.0f);
    assert(mat.GetRoughnessFactor() == 0.5f);
    assert(mat.GetNormalScale() == 1.0f);

    const auto& emissive = mat.GetEmissiveFactor();
    assert(emissive.x == 0.0f);
    assert(emissive.y == 0.0f);
    assert(emissive.z == 0.0f);
}

static void TestMaterialResourceParameterized() {
    duct::math::float4 albedo{0.5f, 0.5f, 0.5f, 1.0f};
    duct::math::float3 emissive{1.0f, 0.0f, 0.0f};
    duct::resource::MaterialResource mat(albedo, 0.8f, 0.3f, 2.0f, emissive);

    const auto& a = mat.GetAlbedoFactor();
    assert(a.x == 0.5f);
    assert(a.y == 0.5f);
    assert(a.z == 0.5f);
    assert(a.w == 1.0f);
    assert(mat.GetMetallicFactor() == 0.8f);
    assert(mat.GetRoughnessFactor() == 0.3f);
    assert(mat.GetNormalScale() == 2.0f);

    const auto& e = mat.GetEmissiveFactor();
    assert(e.x == 1.0f);
    assert(e.y == 0.0f);
    assert(e.z == 0.0f);
}

static void TestMaterialResourceMove() {
    duct::math::float4 albedo{0.2f, 0.3f, 0.4f, 1.0f};
    duct::resource::MaterialResource original(albedo, 0.5f, 0.6f);
    duct::resource::MaterialResource moved(std::move(original));

    const auto& a = moved.GetAlbedoFactor();
    assert(a.x == 0.2f);
    assert(a.y == 0.3f);
    assert(a.z == 0.4f);
    assert(moved.GetMetallicFactor() == 0.5f);
    assert(moved.GetRoughnessFactor() == 0.6f);
    assert(moved.GetState() == duct::resource::ResourceState::NotLoaded);
    assert(moved.GetRefCount() == 0);
}

static void TestMaterialResourceTraits() {
    auto hash = duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeHash();
    assert(hash == duct::resource::ResourceTypeHash("duct.resource.MaterialResource"));

    auto name = duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName();
    assert(name == "duct.resource.MaterialResource");
}

static void TestMaterialResourceLoadFromBytesError() {
    std::byte dummy[1] = {};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(dummy);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

int main() {
    TestMaterialResourceDefaults();
    TestMaterialResourceParameterized();
    TestMaterialResourceMove();
    TestMaterialResourceTraits();
    TestMaterialResourceLoadFromBytesError();
    return 0;
}
