#include "engine/rendering/pipelines/forward/forward_material_support.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/resource_types/material_resource.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>

TEST(ShaderMaterialCapability, CurrentForwardContractSupportsOnlyStandardPBR) {
    duct::resource::MaterialResource material;
    auto validation = duct::render_pipeline_forward::ValidateStandardPBRMaterial(material);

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

        auto validation = duct::render_pipeline_forward::ValidateStandardPBRMaterial(material);

        EXPECT_TRUE(validation.IsOk()) << validation.GetError().Message();
    }
}

TEST(ShaderMaterialCapability, DoubleSidedMaterialsAreSupported) {
    duct::resource::MaterialResource doubleSided(duct::math::float4{1.0f, 1.0f, 1.0f, 1.0f}, 0.0f,
                                                 0.5f, 1.0f, duct::math::float3{0.0f, 0.0f, 0.0f},
                                                 {}, duct::resource::MaterialAlphaMode::Opaque,
                                                 0.5f, true);
    EXPECT_TRUE(duct::resource::ValidateMaterial(doubleSided).IsOk());
    EXPECT_TRUE(duct::render_pipeline_forward::ValidateStandardPBRMaterial(doubleSided).IsOk());
}

TEST(ShaderMaterialCapability, ForwardColorVariantsDeclareTheIndexedMaterialAbi) {
    using namespace duct;
    auto library = shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();

    std::size_t fragments = 0;
    for (const auto& package : library.Unwrap().Packages()) {
        if (package.id.value != "scene_renderer.forward" ||
            package.stage != shader::Stage::Fragment)
            continue;
        SCOPED_TRACE(package.variant);
        ++fragments;
        EXPECT_TRUE(package.featureSet.indexedMaterialTable);
        EXPECT_TRUE(shader::HasSceneResourcesAbi(package.reflection.resources));
        EXPECT_TRUE(std::ranges::none_of(package.reflection.resources, [](const auto& binding) {
            return binding.group.value == "Material";
        }));
    }
    EXPECT_EQ(fragments, 56U);
}
