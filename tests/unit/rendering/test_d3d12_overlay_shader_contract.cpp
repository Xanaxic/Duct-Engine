#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/overlays/editor_selection_outline.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <gtest/gtest.h>

#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#ifndef DUCT_SHADER_PACKAGE_ROOT
#define DUCT_SHADER_PACKAGE_ROOT "../../../../shaders"
#endif

namespace {

[[nodiscard]] auto ShaderRoot() -> std::filesystem::path {
    return std::filesystem::path{DUCT_SHADER_PACKAGE_ROOT};
}

[[nodiscard]] auto ReadTextFile(const std::filesystem::path& path) -> std::string {
    std::ifstream input(path, std::ios::binary);
    if (!input.is_open()) {
        return {};
    }
    return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

TEST(D3D12OverlayShaderContract, AcceptsCheckedInAnalyticGridDxilPackages) {
    auto library = duct::shader::ShaderLibrary::LoadFromPackageRoot(ShaderRoot());
    ASSERT_TRUE(library.IsOk()) << std::string(library.GetError().Message());

    duct::shader::ShaderVariantKey key;
    key.shader = duct::shader::ShaderId{duct::render_overlays::kAnalyticGridShaderId};
    key.variant = duct::render_overlays::kAnalyticGridShaderVariant;
    key.entryPoint =
        duct::shader::ShaderEntryPointId{duct::render_overlays::kAnalyticGridShaderEntryPoint};

    auto vertex = library.Unwrap().FindVariantStage(key, duct::shader::ShaderStage::Vertex,
                                                    duct::rhi::Backend::D3D12);
    ASSERT_TRUE(vertex.IsOk()) << vertex.GetError().Message();
    EXPECT_EQ(vertex.Unwrap().bytecode.format, duct::rhi::ShaderBytecodeFormat::Dxil);
    EXPECT_FALSE(vertex.Unwrap().bytecode.bytes.empty());
    EXPECT_NE(vertex.Unwrap().sourcePath.find(".dxil"), std::string::npos);

    auto fragment = library.Unwrap().FindVariantStage(key, duct::shader::ShaderStage::Fragment,
                                                      duct::rhi::Backend::D3D12);
    ASSERT_TRUE(fragment.IsOk()) << fragment.GetError().Message();
    EXPECT_EQ(fragment.Unwrap().bytecode.format, duct::rhi::ShaderBytecodeFormat::Dxil);
    EXPECT_FALSE(fragment.Unwrap().bytecode.bytes.empty());
    EXPECT_NE(fragment.Unwrap().sourcePath.find(".dxil"), std::string::npos);
}

TEST(D3D12OverlayShaderContract, AnalyticGridPushConstantsFollowZeroBindGroupSpace) {
    const std::array shaderPaths{
        ShaderRoot() / "overlays" / "analytic_grid.vert.hlsl",
        ShaderRoot() / "overlays" / "analytic_grid.frag.hlsl",
    };
    for (const auto& shaderPath : shaderPaths) {
        const std::string source = ReadTextFile(shaderPath);
        SCOPED_TRACE(shaderPath.string());
        ASSERT_FALSE(source.empty()) << "Missing analytic grid HLSL source";
        EXPECT_NE(source.find("register(b0, space0)"), std::string::npos);
        EXPECT_EQ(source.find("register(b0, space3)"), std::string::npos);
    }
}

TEST(D3D12OverlayShaderContract, AcceptsCheckedInEditorSelectionDxilPackages) {
    auto library = duct::shader::ShaderLibrary::LoadFromPackageRoot(ShaderRoot());
    ASSERT_TRUE(library.IsOk()) << std::string(library.GetError().Message());

    const std::array shaderIds{
        duct::render_overlays::kEditorSelectionMaskShaderId,
        duct::render_overlays::kEditorSelectionOutlineShaderId,
    };
    for (const auto* shaderId : shaderIds) {
        duct::shader::ShaderVariantKey key;
        key.shader = duct::shader::ShaderId{shaderId};
        key.variant = duct::render_overlays::kEditorSelectionShaderVariant;
        key.entryPoint = duct::shader::ShaderEntryPointId{
            duct::render_overlays::kEditorSelectionShaderEntryPoint};

        for (const auto stage :
             {duct::shader::ShaderStage::Vertex, duct::shader::ShaderStage::Fragment}) {
            auto package = library.Unwrap().FindVariantStage(key, stage, duct::rhi::Backend::D3D12);
            ASSERT_TRUE(package.IsOk()) << package.GetError().Message();
            EXPECT_EQ(package.Unwrap().bytecode.format, duct::rhi::ShaderBytecodeFormat::Dxil);
            EXPECT_FALSE(package.Unwrap().bytecode.bytes.empty());
            EXPECT_NE(package.Unwrap().sourcePath.find(".dxil"), std::string::npos);
        }
    }
}

TEST(D3D12OverlayShaderContract, EditorSelectionBindingsMatchPipelineLayoutSpaces) {
    const std::string maskVertex =
        ReadTextFile(ShaderRoot() / "overlays" / "editor_selection_mask.vert.hlsl");
    ASSERT_FALSE(maskVertex.empty());
    EXPECT_NE(maskVertex.find("register(b0, space0)"), std::string::npos);

    const std::string outlineFragment =
        ReadTextFile(ShaderRoot() / "overlays" / "editor_selection_outline.frag.hlsl");
    ASSERT_FALSE(outlineFragment.empty());
    EXPECT_NE(outlineFragment.find("register(t0, space0)"), std::string::npos);
    EXPECT_NE(outlineFragment.find("register(t1, space0)"), std::string::npos);
    EXPECT_NE(outlineFragment.find("register(t2, space0)"), std::string::npos);
    EXPECT_NE(outlineFragment.find("register(b0, space1)"), std::string::npos);
}

} // namespace
