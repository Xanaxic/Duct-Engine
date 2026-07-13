#include "engine/rendering/render_assets/material/standard_pbr_material.h"
#include "engine/resource/resource_types/material_resource.h"

#include <gtest/gtest.h>

TEST(ShaderMaterialCapability, CurrentForwardContractSupportsOnlyStandardPBR) {
    duct::resource::MaterialResource material;
    auto validation = duct::render_assets::material::ValidateForwardStandardPBRMaterial(material);

    ASSERT_TRUE(validation.IsOk()) << validation.GetError().Message();
    EXPECT_TRUE(material.GetMaterialModel() == duct::resource::MaterialModelId::StandardPBR);
}

TEST(ShaderMaterialCapability, ForwardContractAcceptsBaselineAlphaModes) {
    for (const auto alphaMode :
         {duct::resource::MaterialAlphaMode::Opaque, duct::resource::MaterialAlphaMode::Mask,
          duct::resource::MaterialAlphaMode::Blend}) {
        duct::resource::MaterialResource material(duct::math::float4{1.0f, 1.0f, 1.0f, 1.0f}, 0.0f,
                                                  0.5f, 1.0f, duct::math::float3{0.0f, 0.0f, 0.0f},
                                                  {}, alphaMode);

        auto validation =
            duct::render_assets::material::ValidateForwardStandardPBRMaterial(material);

        EXPECT_TRUE(validation.IsOk()) << validation.GetError().Message();
    }
}

TEST(ShaderMaterialCapability, UnsupportedAlphaAndDoubleSidedModesFailBeforePipelineUse) {
    duct::resource::MaterialResource doubleSided(duct::math::float4{1.0f, 1.0f, 1.0f, 1.0f}, 0.0f,
                                                 0.5f, 1.0f, duct::math::float3{0.0f, 0.0f, 0.0f},
                                                 {}, duct::resource::MaterialAlphaMode::Opaque,
                                                 0.5f, true);
    EXPECT_TRUE(duct::resource::ValidateMaterial(doubleSided).IsOk());
    EXPECT_TRUE(
        duct::render_assets::material::ValidateForwardStandardPBRMaterial(doubleSided).IsErr());
}
