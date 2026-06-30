#include "engine/rendering/shader_system/shader_library.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

namespace {

using namespace duct;
using namespace duct::shader;

[[nodiscard]] auto RepoShaderRoot() -> std::filesystem::path {
#ifdef DUCT_SHADER_PACKAGE_ROOT
    return std::filesystem::path{DUCT_SHADER_PACKAGE_ROOT};
#else
    return std::filesystem::path{"shaders"};
#endif
}

TEST(D3D12ForwardShaderContract, RejectsCheckedInSpirvPackageWithoutFallback) {
    auto library = ShaderLibrary::LoadFromPackageRoot(RepoShaderRoot());
    ASSERT_TRUE(library.IsOk()) << library.GetMessage();

    ShaderVariantKey key;
    key.shader = ShaderId{"scene_renderer.forward"};
    key.variant = "standard_pbr";
    key.entryPoint = ShaderEntryPointId{"main"};

    auto d3d12Package =
        library.Unwrap().FindVariantStage(key, ShaderStage::Vertex, rhi::Backend::D3D12);
    ASSERT_TRUE(d3d12Package.IsErr());
    EXPECT_NE(std::string(d3d12Package.GetMessage()).find("unsupported bytecode"),
              std::string::npos);
}

TEST(D3D12ForwardShaderContract, AcceptsDxilForwardPackageContract) {
    const std::filesystem::path packageRoot =
        std::filesystem::path{::testing::TempDir()} / "duct_d3d12_forward_package";
    std::filesystem::remove_all(packageRoot);
    std::filesystem::create_directories(packageRoot);

    {
        std::ofstream artifact(packageRoot / "forward.vs.dxil", std::ios::binary);
        artifact.write("DXBCduct-forward-test", 21);
    }
    {
        std::ofstream manifest(packageRoot / "shader_packages.ductshader");
        manifest << "version|1\n"
                 << "package|scene_renderer.forward|standard_pbr|1|0|vertex|main|dxil|"
                    "forward.vs.dxil|dxc-forward-contract-v1\n"
                 << "resource|scene_renderer.forward|standard_pbr|vertex|Frame|PerFrame|0|"
                    "uniform|vertex\n"
                 << "vertex|scene_renderer.forward|standard_pbr|vertex|POSITION|0|float3|0|12\n";
    }

    auto library = ShaderLibrary::LoadFromPackageRoot(packageRoot);
    ASSERT_TRUE(library.IsOk()) << library.GetMessage();

    ShaderVariantKey key;
    key.shader = ShaderId{"scene_renderer.forward"};
    key.variant = "standard_pbr";
    key.entryPoint = ShaderEntryPointId{"main"};

    auto package = library.Unwrap().FindVariantStage(key, ShaderStage::Vertex, rhi::Backend::D3D12);
    ASSERT_TRUE(package.IsOk()) << package.GetMessage();
    EXPECT_EQ(package.Unwrap().bytecode.format, rhi::ShaderBytecodeFormat::Dxil);
    EXPECT_EQ(package.Unwrap().compilerVersion, "dxc-forward-contract-v1");

    std::filesystem::remove_all(packageRoot);
}

} // namespace
