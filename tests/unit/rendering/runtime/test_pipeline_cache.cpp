#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/shader_system/pipeline_cache.h"

#include <gtest/gtest.h>

namespace {
using namespace duct;
using namespace duct::rhi;

struct Recipes {
    FeatureProfile features;
    std::array<BindGroupLayoutEntry, 1> bindings{
        BindGroupLayoutEntry{.binding = 1,
                             .type = BindingType::SampledTexture,
                             .stages = ShaderStageMask::Fragment,
                             .count = 16,
                             .sampledView = SampledViewClass::Float2D}};
    BindGroupLayoutDesc group{.bindings = bindings};
    std::array<PushConstantRange, 1> push{PushConstantRange{ShaderStageMask::Vertex, 0, 16}};
    std::array<VertexAttributeDesc, 1> attributes{VertexAttributeDesc{10, VertexFormat::UInt32, 4}};
    std::array<VertexBufferLayoutDesc, 1> buffers{
        VertexBufferLayoutDesc{.binding = 1,
                               .stride = 16,
                               .attributes = attributes,
                               .stepMode = VertexStepMode::PerVertex}};
    GraphicsPipelineDesc graphics{
        .colorAttachmentFormat = Format::R16G16B16A16_SFloat,
        .vertexBuffers = buffers,
        .depthStencil = {true, true, CompareOp::Less, Format::D32_SFloat}};
    PipelineShaderRecipe vs{ShaderStage::Vertex, ShaderBytecodeFormat::Spirv, {}, "main"};
    PipelineShaderRecipe ps{ShaderStage::Fragment, ShaderBytecodeFormat::Spirv, {}, "main"};
    std::optional<core::Sha256Digest> root;

    auto Signature(const PipelineShaderRecipe* fragment) const -> PipelineRecipeSignature {
        const auto groups = std::array{DescribeBindGroupLayout(group)};
        auto key = BeginPipelineRecipe(
            features.backend, PipelineDomain::Graphics, PipelineProfileDigest(features, 1),
            DescribePipelineLayout(groups, push, root ? &*root : nullptr), vs, fragment);
        AppendGraphicsRecipe(key, graphics);
        return key.Signature();
    }
    auto Signature() const -> PipelineRecipeSignature { return Signature(&ps); }
};

TEST(PipelineRecipe, ShaderContentFormatEntryAndOptionalFragmentAffectTheSignature) {
    Recipes recipe;
    const auto baseline = recipe.Signature();
    EXPECT_NE(recipe.Signature(nullptr), baseline);
    recipe.vs.bytecode.bytes[0] = std::byte{3};
    EXPECT_NE(recipe.Signature(), baseline);
    recipe.vs.bytecode = {};
    recipe.ps.entry = "other";
    EXPECT_NE(recipe.Signature(), baseline);
    recipe.ps.entry = "main";
    recipe.ps.format = ShaderBytecodeFormat::Dxil;
    EXPECT_NE(recipe.Signature(), baseline);
    recipe.ps.format = ShaderBytecodeFormat::Spirv;
    recipe.features.supportsIndexedMaterialTable = true;
    EXPECT_NE(recipe.Signature(), baseline);
}

TEST(PipelineRecipe, BindingsPushConstantsAndSerializedRootAffectTheSignature) {
    Recipes recipe;
    const auto baseline = recipe.Signature();
    const auto change = [&](auto& field, auto value) {
        const auto before = std::exchange(field, value);
        EXPECT_NE(recipe.Signature(), baseline);
        field = before;
    };
    change(recipe.group.mode, DescriptorLayoutMode::Indexed);
    change(recipe.bindings[0].binding, 3U);
    change(recipe.bindings[0].type, BindingType::UniformBuffer);
    change(recipe.bindings[0].sampledView, SampledViewClass::Unspecified);
    change(recipe.bindings[0].stages, ShaderStageMask::Compute);
    change(recipe.bindings[0].count, 32U);
    change(recipe.push[0].stages, ShaderStageMask::Vertex | ShaderStageMask::Fragment);
    change(recipe.push[0].offset, 4U);
    change(recipe.push[0].size, 32U);
    recipe.root.emplace();
    EXPECT_NE(recipe.Signature(), baseline);
    const auto withRoot = recipe.Signature();
    recipe.root->bytes[3] = std::byte{1};
    EXPECT_NE(recipe.Signature(), withRoot);
}

TEST(PipelineRecipe, GraphicsDescriptorIncludesFormatsFixedFunctionAndAllVertexStreams) {
    Recipes recipe;
    const auto baseline = recipe.Signature();
    const auto change = [&](auto& field, auto value) {
        const auto before = std::exchange(field, value);
        EXPECT_NE(recipe.Signature(), baseline);
        field = before;
    };
    auto& desc = recipe.graphics;
    change(desc.topology, PrimitiveTopology::LineList);
    change(desc.colorAttachmentFormat, Format::Undefined);
    change(desc.depthStencil.depthAttachmentFormat, Format::Undefined);
    change(desc.depthStencil.depthTestEnable, false);
    change(desc.depthStencil.depthWriteEnable, false);
    change(desc.depthStencil.depthCompareOp, CompareOp::Greater);
    change(desc.fillMode, FillMode::Wireframe);
    change(desc.cullMode, CullMode::Back);
    change(desc.frontFace, FrontFace::Clockwise);
    change(desc.colorBlend.blendEnable, true);
    change(desc.colorBlend.srcColorBlendFactor, BlendFactor::SrcAlpha);
    change(desc.colorBlend.dstColorBlendFactor, BlendFactor::DstAlpha);
    change(desc.colorBlend.colorBlendOp, BlendOp::Max);
    change(desc.colorBlend.srcAlphaBlendFactor, BlendFactor::OneMinusDstAlpha);
    change(desc.colorBlend.dstAlphaBlendFactor, BlendFactor::One);
    change(desc.colorBlend.alphaBlendOp, BlendOp::Subtract);
    change(recipe.buffers[0].binding, 2U);
    change(recipe.buffers[0].stride, 32U);
    change(recipe.buffers[0].stepMode, VertexStepMode::PerInstance);
    change(recipe.attributes[0].location, 2U);
    change(recipe.attributes[0].format, VertexFormat::Float32x2);
    change(recipe.attributes[0].offset, 8U);
}

TEST(PipelineRecipe, DebugLabelsHandleGenerationsAndArrayAddressesAreNotIdentity) {
    Recipes recipe;
    const auto baseline = recipe.Signature();
    const std::string name = "test only";
    auto attributes = recipe.attributes;
    auto buffers = recipe.buffers;
    buffers[0].attributes = attributes;
    recipe.graphics.vertexBuffers = buffers;
    recipe.graphics.vertexShader = ShaderHandle{4, 7};
    recipe.graphics.fragmentShader = ShaderHandle{2, 8};
    recipe.graphics.pipelineLayout = PipelineHandle{3, 1};
    recipe.graphics.debugName = name.c_str();
    recipe.group.debugName = "texture set";
    EXPECT_EQ(recipe.Signature(), baseline);
}

TEST(PipelineCacheCompatibility, DiskCompatibilityAndRecipeEquivalenceAreSeparate) {
    shader::PipelineCacheKey stored;
    stored.recipe = Recipes{}.Signature();
    auto requested = stored;
    requested.recipe.bytes[0] ^= std::byte{1};
    auto report = shader::CheckPipelineCacheCompatibility(stored, requested);
    EXPECT_TRUE(report.fileCompatible);
    EXPECT_FALSE(report.recipeEquivalent);
    requested = stored;
    requested.device.driverVersion = 2;
    report = shader::CheckPipelineCacheCompatibility(stored, requested);
    EXPECT_FALSE(report.fileCompatible);
    EXPECT_TRUE(report.recipeEquivalent);
    requested = stored;
    requested.schema = 2;
    report = shader::CheckPipelineCacheCompatibility(stored, requested);
    EXPECT_FALSE(report.fileCompatible);
    EXPECT_FALSE(report.recipeEquivalent);
}

} // namespace
