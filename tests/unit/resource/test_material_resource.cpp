#include "engine/core/identity/asset_id.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"

#include <cmath>
#include <gtest/gtest.h>
#include <utility>

TEST(MaterialResource, MaterialResourceDefaults) {
    duct::resource::MaterialResource mat;

    const auto& albedo = mat.GetBaseColorFactor();
    EXPECT_TRUE(albedo.x == 1.0f);
    EXPECT_TRUE(albedo.y == 1.0f);
    EXPECT_TRUE(albedo.z == 1.0f);
    EXPECT_TRUE(albedo.w == 1.0f);
    EXPECT_TRUE(mat.GetMetallicFactor() == 0.0f);
    EXPECT_TRUE(mat.GetRoughnessFactor() == 0.5f);
    EXPECT_TRUE(mat.GetNormalScale() == 1.0f);
    EXPECT_TRUE(mat.GetSchemaVersion() == duct::resource::MaterialSchemaVersion::Current);
    EXPECT_TRUE(mat.GetMaterialModel() == duct::resource::MaterialModelId::StandardPBR);
    EXPECT_TRUE(mat.GetAlphaMode() == duct::resource::MaterialAlphaMode::Opaque);
    EXPECT_TRUE(mat.GetAlphaCutoff() == 0.5f);
    EXPECT_FALSE(mat.IsDoubleSided());

    const auto& emissive = mat.GetEmissiveFactor();
    EXPECT_TRUE(emissive.x == 0.0f);
    EXPECT_TRUE(emissive.y == 0.0f);
    EXPECT_TRUE(emissive.z == 0.0f);
}

TEST(MaterialResource, MaterialResourceParameterized) {
    duct::math::float4 albedo{0.5f, 0.5f, 0.5f, 1.0f};
    duct::math::float3 emissive{1.0f, 0.0f, 0.0f};
    duct::resource::MaterialResource mat(albedo, 0.8f, 0.3f, 2.0f, emissive);

    const auto& a = mat.GetBaseColorFactor();
    EXPECT_TRUE(a.x == 0.5f);
    EXPECT_TRUE(a.y == 0.5f);
    EXPECT_TRUE(a.z == 0.5f);
    EXPECT_TRUE(a.w == 1.0f);
    EXPECT_TRUE(mat.GetMetallicFactor() == 0.8f);
    EXPECT_TRUE(mat.GetRoughnessFactor() == 0.3f);
    EXPECT_TRUE(mat.GetNormalScale() == 2.0f);

    const auto& e = mat.GetEmissiveFactor();
    EXPECT_TRUE(e.x == 1.0f);
    EXPECT_TRUE(e.y == 0.0f);
    EXPECT_TRUE(e.z == 0.0f);
}

TEST(MaterialResource, MaterialResourceMove) {
    duct::math::float4 albedo{0.2f, 0.3f, 0.4f, 1.0f};
    duct::resource::MaterialResource original(albedo, 0.5f, 0.6f);
    duct::resource::MaterialResource moved(std::move(original));

    const auto& a = moved.GetBaseColorFactor();
    EXPECT_TRUE(a.x == 0.2f);
    EXPECT_TRUE(a.y == 0.3f);
    EXPECT_TRUE(a.z == 0.4f);
    EXPECT_TRUE(moved.GetMetallicFactor() == 0.5f);
    EXPECT_TRUE(moved.GetRoughnessFactor() == 0.6f);
    EXPECT_TRUE(moved.GetState() == duct::resource::State::NotLoaded);
    EXPECT_TRUE(moved.GetRefCount() == 0);
}

TEST(MaterialResource, MaterialResourceTraits) {
    auto hash = duct::resource::Traits<duct::resource::MaterialResource>::GetTypeHash();
    EXPECT_TRUE(hash == duct::resource::TypeHash("duct.resource.MaterialResource"));

    auto name = duct::resource::Traits<duct::resource::MaterialResource>::GetTypeName();
    EXPECT_TRUE(name == "duct.resource.MaterialResource");
}

TEST(MaterialResource, MaterialResourceTextureSlots) {
    // Default slots are null
    duct::resource::MaterialResource mat;
    EXPECT_TRUE(mat.GetBaseColorMap().IsNull());
    EXPECT_TRUE(mat.GetNormalMap().IsNull());
    EXPECT_TRUE(mat.GetMetallicRoughnessMap().IsNull());
    EXPECT_TRUE(mat.GetEmissiveMap().IsNull());

    // Construct with non-null slots
    duct::resource::MaterialTextureSlots slots;
    slots.baseColorMap.texture.assetId = duct::core::AssetId{1, 0};
    slots.normalMap.texture.assetId = duct::core::AssetId{2, 0};
    slots.metallicRoughnessMap.texture.assetId = duct::core::AssetId{3, 0};
    slots.emissiveMap.texture.assetId = duct::core::AssetId{4, 0};

    duct::resource::MaterialResource mat2(duct::math::float4{1.0f, 1.0f, 1.0f, 1.0f}, 0.0f, 0.5f,
                                          1.0f, duct::math::float3{0.0f, 0.0f, 0.0f},
                                          std::move(slots));

    EXPECT_TRUE((mat2.GetBaseColorMap().assetId == duct::core::AssetId{1, 0}));
    EXPECT_TRUE((mat2.GetNormalMap().assetId == duct::core::AssetId{2, 0}));
    EXPECT_TRUE((mat2.GetMetallicRoughnessMap().assetId == duct::core::AssetId{3, 0}));
    EXPECT_TRUE((mat2.GetEmissiveMap().assetId == duct::core::AssetId{4, 0}));
}

TEST(MaterialResource, MaterialResourceLoadFromBytesError) {
    std::byte dummy[1] = {};
    auto result = duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(dummy);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(MaterialResource, ValidateMaterialRejectsInvalidFactors) {
    auto valid = duct::resource::MaterialResource{};
    auto validResult = duct::resource::ValidateMaterial(valid);
    EXPECT_TRUE(validResult.IsOk());

    auto badMetallic =
        duct::resource::MaterialResource(duct::math::float4{1.0f, 1.0f, 1.0f, 1.0f}, 1.5f, 0.5f);
    EXPECT_TRUE(duct::resource::ValidateMaterial(badMetallic).IsErr());

    auto badRoughness =
        duct::resource::MaterialResource(duct::math::float4{1.0f, 1.0f, 1.0f, 1.0f}, 0.0f, -0.1f);
    EXPECT_TRUE(duct::resource::ValidateMaterial(badRoughness).IsErr());

    auto badNormal = duct::resource::MaterialResource(duct::math::float4{1.0f, 1.0f, 1.0f, 1.0f},
                                                      0.0f, 0.5f, 3.0f);
    EXPECT_TRUE(duct::resource::ValidateMaterial(badNormal).IsErr());

    auto badEmissive =
        duct::resource::MaterialResource(duct::math::float4{1.0f, 1.0f, 1.0f, 1.0f}, 0.0f, 0.5f,
                                         1.0f, duct::math::float3{-1.0f, 0.0f, 0.0f});
    EXPECT_TRUE(duct::resource::ValidateMaterial(badEmissive).IsErr());

    auto badAlbedo = duct::resource::MaterialResource(
        duct::math::float4{std::nanf(""), 1.0f, 1.0f, 1.0f}, 0.0f, 0.5f);
    EXPECT_TRUE(duct::resource::ValidateMaterial(badAlbedo).IsErr());

    auto alphaBlend = duct::resource::MaterialResource(
        duct::math::float4{1.0f, 1.0f, 1.0f, 1.0f}, 0.0f, 0.5f, 1.0f,
        duct::math::float3{0.0f, 0.0f, 0.0f}, {}, duct::resource::MaterialAlphaMode::Blend);
    EXPECT_TRUE(duct::resource::ValidateMaterial(alphaBlend).IsOk());

    auto invalidAlphaMode =
        duct::resource::MaterialResource(duct::math::float4{1.0f, 1.0f, 1.0f, 1.0f}, 0.0f, 0.5f,
                                         1.0f, duct::math::float3{0.0f, 0.0f, 0.0f}, {},
                                         static_cast<duct::resource::MaterialAlphaMode>(255));
    EXPECT_TRUE(duct::resource::ValidateMaterial(invalidAlphaMode).IsErr());

    auto doubleSided =
        duct::resource::MaterialResource(duct::math::float4{1.0f, 1.0f, 1.0f, 1.0f}, 0.0f, 0.5f,
                                         1.0f, duct::math::float3{0.0f, 0.0f, 0.0f}, {},
                                         duct::resource::MaterialAlphaMode::Opaque, 0.5f, true);
    EXPECT_TRUE(duct::resource::ValidateMaterial(doubleSided).IsOk());
}

TEST(MaterialResource, OnlyOpaqueAndMaskedMaterialsCastShadows) {
    using duct::resource::MaterialAlphaMode;
    for (const auto mode :
         {MaterialAlphaMode::Opaque, MaterialAlphaMode::Mask, MaterialAlphaMode::Blend}) {
        const duct::resource::MaterialResource material({1, 1, 1, 1}, 0, 0.5F, 1, {}, {}, mode);
        EXPECT_EQ(material.IsShadowCaster(), mode != MaterialAlphaMode::Blend);
    }
}
