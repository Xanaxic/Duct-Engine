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

TEST(ShaderMaterialCapability, MaterialTextureSlotsFollowForwardShaderBindings) {
    auto library = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();

    duct::shader::VariantKey key;
    key.shader = duct::shader::Id{"scene_renderer.forward"};
    key.variant = "standard_pbr";
    key.entryPoint = duct::shader::EntryPointId{"main"};
    auto fragmentPackage = library.Unwrap().FindVariantStage(key, duct::shader::Stage::Fragment,
                                                             duct::rhi::Backend::Vulkan);
    ASSERT_TRUE(fragmentPackage.IsOk()) << fragmentPackage.GetError().Message();
    const auto& resources = fragmentPackage.Unwrap().reflection.resources;

    struct ExpectedSlot {
        duct::resource::MaterialTextureSlot slot;
        std::uint32_t binding;
    };
    const std::array<ExpectedSlot, 5> expected{{
        {duct::resource::MaterialTextureSlot::BaseColor, 1},
        {duct::resource::MaterialTextureSlot::Normal, 2},
        {duct::resource::MaterialTextureSlot::MetallicRoughness, 3},
        {duct::resource::MaterialTextureSlot::Emissive, 4},
        {duct::resource::MaterialTextureSlot::Occlusion, 5},
    }};
    for (const ExpectedSlot& slot : expected) {
        const auto it = std::find_if(resources.begin(), resources.end(),
                                     [&slot](const duct::shader::ResourceBinding& binding) {
                                         return binding.group.value == "Material" &&
                                                binding.slot == slot.binding;
                                     });
        ASSERT_NE(it, resources.end()) << static_cast<std::uint32_t>(slot.slot);
        EXPECT_EQ(it->type, duct::rhi::BindingType::CombinedImageSampler);
    }
}
