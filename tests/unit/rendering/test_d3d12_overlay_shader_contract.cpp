#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <gtest/gtest.h>

#include <string>

#ifndef DUCT_SHADER_PACKAGE_ROOT
#define DUCT_SHADER_PACKAGE_ROOT "../../../../shaders"
#endif

namespace {

TEST(D3D12OverlayShaderContract, AcceptsCheckedInAnalyticGridDxilPackages) {
    auto library = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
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

} // namespace
