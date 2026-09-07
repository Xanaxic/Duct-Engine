#include "engine/rendering/shader_system/shader_library.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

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

[[nodiscard]] auto MakeTestSpirvBytes() -> std::array<std::byte, 4> {
    std::array<std::byte, 4> bytes{};
    const std::uint32_t magic = 0x07230203;
    std::memcpy(bytes.data(), &magic, sizeof(magic));
    return bytes;
}

[[nodiscard]] auto ReadTextFile(const std::filesystem::path& path) -> std::string {
    std::ifstream input(path, std::ios::binary);
    if (!input.is_open()) {
        return {};
    }
    return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

TEST(D3D12ForwardShaderContract, RejectsSpirvOnlyPackageWithoutFallback) {
    const std::filesystem::path packageRoot =
        std::filesystem::path{::testing::TempDir()} / "duct_d3d12_spirv_only_package";
    std::filesystem::remove_all(packageRoot);
    std::filesystem::create_directories(packageRoot);

    const auto spirvBytes = MakeTestSpirvBytes();
    {
        std::ofstream artifact(packageRoot / "forward.vs.spv", std::ios::binary);
        artifact.write(reinterpret_cast<const char*>(spirvBytes.data()),
                       static_cast<std::streamsize>(spirvBytes.size()));
    }
    {
        std::ofstream manifest(packageRoot / "shader_packages.ductshader");
        manifest << "version|1\n"
                 << "package|scene_renderer.forward|standard_pbr|1|0|vertex|main|spirv|"
                    "forward.vs.spv|glslang-test-spirv-v1\n"
                 << "resource|scene_renderer.forward|standard_pbr|vertex|Frame|PerFrame|0|"
                    "uniform|vertex\n"
                 << "vertex|scene_renderer.forward|standard_pbr|vertex|POSITION|0|float3|0|12\n";
    }

    auto library = ShaderLibrary::LoadFromPackageRoot(packageRoot);
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();

    ShaderVariantKey key;
    key.shader = ShaderId{"scene_renderer.forward"};
    key.variant = "standard_pbr";
    key.entryPoint = ShaderEntryPointId{"main"};

    auto d3d12Package =
        library.Unwrap().FindVariantStage(key, ShaderStage::Vertex, rhi::Backend::D3D12);
    ASSERT_TRUE(d3d12Package.IsErr());
    EXPECT_NE(std::string(d3d12Package.GetError().Message()).find("unsupported bytecode"),
              std::string::npos);

    std::filesystem::remove_all(packageRoot);
}

TEST(D3D12ForwardShaderContract, AcceptsCheckedInDxilProductPackages) {
    auto library = ShaderLibrary::LoadFromPackageRoot(RepoShaderRoot());
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();

    struct ExpectedPackage {
        const char* id;
        const char* variant;
        ShaderStage stage;
    };
    const std::array<ExpectedPackage, 8> expected{{
        {"scene_renderer.forward", "standard_pbr", ShaderStage::Vertex},
        {"scene_renderer.forward", "standard_pbr", ShaderStage::Fragment},
        {"scene_renderer.skybox", "default", ShaderStage::Vertex},
        {"scene_renderer.skybox", "default", ShaderStage::Fragment},
        {"postprocess.tonemap", "default", ShaderStage::Vertex},
        {"postprocess.tonemap", "default", ShaderStage::Fragment},
        {"forward.indexed_object_mask", "default", ShaderStage::Vertex},
        {"forward.indexed_object_mask", "default", ShaderStage::Fragment},
    }};

    for (const ExpectedPackage& expectedPackage : expected) {
        ShaderVariantKey key;
        key.shader = ShaderId{expectedPackage.id};
        key.variant = expectedPackage.variant;
        key.entryPoint = ShaderEntryPointId{"main"};

        auto package =
            library.Unwrap().FindVariantStage(key, expectedPackage.stage, rhi::Backend::D3D12);
        ASSERT_TRUE(package.IsOk()) << package.GetError().Message();
        EXPECT_EQ(package.Unwrap().bytecode.format, rhi::ShaderBytecodeFormat::Dxil);
        EXPECT_FALSE(package.Unwrap().bytecode.bytes.empty());
        EXPECT_NE(package.Unwrap().sourcePath.find(".dxil"), std::string::npos);
        EXPECT_NE(package.Unwrap().compilerVersion.find("dxc-"), std::string::npos);
    }
}

TEST(D3D12ForwardShaderContract, ProductVertexShadersAdaptDuctYDownClipSpace) {
    const std::filesystem::path shaderRoot = RepoShaderRoot();
    const std::filesystem::path adapterPath = shaderRoot / "common" / "duct_d3d12_clip_space.hlsli";
    const std::string adapter = ReadTextFile(adapterPath);
    ASSERT_FALSE(adapter.empty()) << "Missing D3D12 clip-space adapter: " << adapterPath.string();
    EXPECT_NE(adapter.find("DuctLogicalClipToD3D12NativeClip"), std::string::npos);
    EXPECT_NE(adapter.find("logicalClip.y = -logicalClip.y"), std::string::npos);

    const std::array productVertexSources{
        "imgui/imgui.vert.hlsl",
        "scene_renderer/scene.vert.hlsl",
        "scene_renderer/skybox.vert.hlsl",
        "postprocess/tonemap.vert.hlsl",
        "overlays/analytic_grid.vert.hlsl",
        "pipelines/forward/indexed_object_mask.vert.hlsl",
    };
    for (const char* relativePath : productVertexSources) {
        const std::filesystem::path sourcePath = shaderRoot / relativePath;
        const std::string source = ReadTextFile(sourcePath);
        SCOPED_TRACE(sourcePath.string());
        ASSERT_FALSE(source.empty()) << "Missing product D3D12 vertex shader";
        EXPECT_NE(source.find("DuctLogicalClipToD3D12NativeClip"), std::string::npos)
            << "Every product D3D12 vertex shader must adapt Duct logical clip space";
    }
}

} // namespace
