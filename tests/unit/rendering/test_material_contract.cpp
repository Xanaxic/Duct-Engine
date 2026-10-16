#include "engine/rendering/render_assets/material/standard_pbr_material.h"
#include "engine/resource/resource_types/material_resource.h"

#include <gtest/gtest.h>

TEST(MaterialContract, StandardPBRSchemaDeclaresRequiredSlotsAndParameters) {
    duct::resource::MaterialAsset asset;

    EXPECT_TRUE(asset.schemaVersion == duct::resource::MaterialSchemaVersion::Current);
    EXPECT_TRUE(asset.materialModel == duct::resource::MaterialModelId::StandardPBR);
    EXPECT_TRUE(asset.parameters.alphaMode == duct::resource::MaterialAlphaMode::Opaque);
    EXPECT_FALSE(asset.parameters.doubleSided);
    EXPECT_TRUE(asset.textureSetSchema.baseColorColorSpace ==
                duct::resource::MaterialColorSpace::SRGB);
    EXPECT_TRUE(asset.textureSetSchema.normalColorSpace ==
                duct::resource::MaterialColorSpace::Normal);
    EXPECT_TRUE(asset.textureSetSchema.metallicRoughnessColorSpace ==
                duct::resource::MaterialColorSpace::Data);
    EXPECT_TRUE(asset.textureSetSchema.emissiveColorSpace ==
                duct::resource::MaterialColorSpace::SRGB);
}

TEST(MaterialContract, StandardPBRColorSpacePolicy) {
    auto baseColor = duct::render_assets::material::ExpectedStandardPBRTextureColorSpace(
        duct::resource::MaterialTextureSlot::BaseColor);
    ASSERT_TRUE(baseColor.IsOk());
    EXPECT_TRUE(baseColor.Unwrap() == duct::resource::MaterialColorSpace::SRGB);

    auto normal = duct::render_assets::material::ExpectedStandardPBRTextureColorSpace(
        duct::resource::MaterialTextureSlot::Normal);
    ASSERT_TRUE(normal.IsOk());
    EXPECT_TRUE(normal.Unwrap() == duct::resource::MaterialColorSpace::Normal);

    auto metallicRoughness = duct::render_assets::material::ExpectedStandardPBRTextureColorSpace(
        duct::resource::MaterialTextureSlot::MetallicRoughness);
    ASSERT_TRUE(metallicRoughness.IsOk());
    EXPECT_TRUE(metallicRoughness.Unwrap() == duct::resource::MaterialColorSpace::Data);
}

TEST(MaterialContract, MaterialGraphProvenanceIsRepresentedWithoutRuntimeHandles) {
    duct::resource::MaterialGraphAsset graph;
    graph.sourceId.value = "project:/materials/test";
    graph.graphHash.value = "sha256:test";
    graph.generatedShader.generatorName = "duct-material-cook";
    graph.generatedShader.generatorVersion = "1";
    graph.generatedShader.graphHash = graph.graphHash.value;

    EXPECT_TRUE(graph.schemaVersion == duct::resource::MaterialSchemaVersion::Current);
    EXPECT_TRUE(graph.nodeAbiVersion == 1U);
    EXPECT_TRUE(graph.generatedShader.graphHash == "sha256:test");
}

TEST(MaterialContract, MissingEmissiveTexturePreservesTheEmissionFactor) {
    auto texture = duct::render_assets::material::MakeStandardPBRFallbackTexture(
        duct::resource::MaterialTextureSlot::Emissive);
    ASSERT_TRUE(texture.IsOk());
    const auto pixel = texture.Unwrap().GetData();
    ASSERT_EQ(pixel.size(), 4U);
    EXPECT_EQ(pixel[0], std::byte{255});
    EXPECT_EQ(pixel[1], std::byte{255});
    EXPECT_EQ(pixel[2], std::byte{255});
}
