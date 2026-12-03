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

constexpr auto kSpirvMagicSha256 =
    "b263db113857145cd1ec390021310f185f50bd5e3027f4111c1c5d9b7c0890a4";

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
        std::ofstream manifest(packageRoot / kPackageManifestName);
        manifest
            << "version|2\n"
            << "package|scene_renderer.forward|standard_pbr|1|0|vertex|main|spirv|"
               "forward.vs.spv|glslang-test-spirv-v1|"
            << kSpirvMagicSha256 << "\n"
            << "resource|scene_renderer.forward|standard_pbr|vertex|Frame|SceneFrameUniforms|0|"
               "uniform|vertex\n"
            << "vertex|scene_renderer.forward|standard_pbr|vertex|POSITION|0|float3|0|12\n";
    }

    auto library = Library::LoadFromPackageRoot(packageRoot);
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();

    VariantKey key;
    key.shader = Id{"scene_renderer.forward"};
    key.variant = "standard_pbr";
    key.entryPoint = EntryPointId{"main"};

    auto d3d12Package = library.Unwrap().FindVariantStage(key, Stage::Vertex, rhi::Backend::D3D12);
    ASSERT_TRUE(d3d12Package.IsErr());
    EXPECT_NE(std::string(d3d12Package.GetError().Message()).find("unsupported bytecode"),
              std::string::npos);

    std::filesystem::remove_all(packageRoot);
}

TEST(D3D12ForwardShaderContract, AcceptsCheckedInDxilProductPackages) {
    auto library = Library::LoadFromPackageRoot(RepoShaderRoot());
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();

    struct ExpectedPackage {
        const char* id;
        const char* variant;
        Stage stage;
    };
    const std::array<ExpectedPackage, 39> expected{{
        {"scene_renderer.forward", "standard_pbr", Stage::Vertex},
        {"scene_renderer.forward", "standard_pbr", Stage::Fragment},
        {"scene_renderer.skybox", "default", Stage::Vertex},
        {"scene_renderer.skybox", "default", Stage::Fragment},
        {"postprocess.tonemap", "default", Stage::Vertex},
        {"postprocess.tonemap", "default", Stage::Fragment},
        {"forward.indexed_object_mask", "default", Stage::Vertex},
        {"forward.indexed_object_mask", "default", Stage::Fragment},
        {"scene_renderer.ocean_spectrum_init", "default", Stage::Compute},
        {"scene_renderer.ocean_capillary_init", "default", Stage::Compute},
        {"scene_renderer.ocean_capillary_evolve", "default", Stage::Compute},
        {"scene_renderer.ocean_capillary_fft", "default", Stage::Compute},
        {"scene_renderer.ocean_capillary_assemble", "default", Stage::Compute},
        {"scene_renderer.ocean_capillary_mips_slope", "default", Stage::Compute},
        {"scene_renderer.ocean_capillary_mips_moments", "default", Stage::Compute},
        {"scene_renderer.ocean_macro_clear", "default", Stage::Compute},
        {"scene_renderer.ocean_macro_scatter", "default", Stage::Compute},
        {"scene_renderer.ocean_macro_mips", "default", Stage::Compute},
        {"scene_renderer.ocean_macro_vertices", "default", Stage::Compute},
        {"scene_renderer.ocean_macro_sun", "default", Stage::Compute},
        {"scene_renderer.ocean_macro_sky", "default", Stage::Compute},
        {"scene_renderer.ocean_spectrum_evolve", "default", Stage::Compute},
        {"scene_renderer.ocean_pack_displacement", "default", Stage::Compute},
        {"scene_renderer.ocean_fft_pass", "default", Stage::Compute},
        {"scene_renderer.ocean_assemble", "default", Stage::Compute},
        {"scene_renderer.ocean_foam_initialize", "default", Stage::Compute},
        {"scene_renderer.ocean_foam_source", "default", Stage::Compute},
        {"scene_renderer.ocean_foam", "default", Stage::Compute},
        {"scene_renderer.ocean_mips", "default", Stage::Compute},
        {"scene_renderer.ocean_mips_slope", "default", Stage::Compute},
        {"scene_renderer.ocean_mips_foam", "default", Stage::Compute},
        {"scene_renderer.ocean_surface", "default", Stage::Vertex},
        {"scene_renderer.ocean_surface", "default", Stage::Fragment},
        {"scene_renderer.ocean_surface", "froxel", Stage::Vertex},
        {"scene_renderer.ocean_surface", "froxel", Stage::Fragment},
        {"scene_renderer.ocean_horizon", "default", Stage::Vertex},
        {"scene_renderer.ocean_horizon", "default", Stage::Fragment},
        {"scene_renderer.ocean_horizon", "froxel", Stage::Vertex},
        {"scene_renderer.ocean_horizon", "froxel", Stage::Fragment},
    }};

    for (const ExpectedPackage& expectedPackage : expected) {
        VariantKey key;
        key.shader = Id{expectedPackage.id};
        key.variant = expectedPackage.variant;
        key.entryPoint = EntryPointId{"main"};

        auto package =
            library.Unwrap().FindVariantStage(key, expectedPackage.stage, rhi::Backend::D3D12);
        ASSERT_TRUE(package.IsOk()) << package.GetError().Message();
        EXPECT_EQ(package.Unwrap().bytecode.format, rhi::ShaderBytecodeFormat::Dxil);
        EXPECT_FALSE(package.Unwrap().bytecode.bytes.empty());
        EXPECT_NE(package.Unwrap().sourcePath.find(".dxil"), std::string::npos);
        const auto& compilerVersion = package.Unwrap().compilerVersion;
        EXPECT_TRUE(compilerVersion.starts_with("dxc-") || compilerVersion.starts_with("dxc."))
            << compilerVersion;
    }
}

TEST(D3D12ForwardShaderContract, ProductVertexShadersAdaptDuctYDownClipSpace) {
    const std::filesystem::path shaderRoot = RepoShaderRoot() / "src";
    const std::filesystem::path adapterPath = shaderRoot / "common" / "duct_d3d12_clip_space.hlsli";
    const std::string adapter = ReadTextFile(adapterPath);
    ASSERT_FALSE(adapter.empty()) << "Missing D3D12 clip-space adapter: " << adapterPath.string();
    EXPECT_NE(adapter.find("DuctLogicalClipToD3D12NativeClip"), std::string::npos);
    EXPECT_NE(adapter.find("logicalClip.y = -logicalClip.y"), std::string::npos);
    EXPECT_NE(adapter.find("#ifdef __spirv__\n    return logicalClip;\n#else\n"
                           "    return DuctLogicalClipToD3D12NativeClip(logicalClip);"),
              std::string::npos);

    const std::array dualTargetVertexSources{
        "imgui/imgui.vert.hlsl",
        "scene_renderer/sky/skybox.vert.hlsl",
        "postprocess/tonemap.vert.hlsl",
        "overlays/analytic_grid.vert.hlsl",
        "overlays/editor_selection_outline.vert.hlsl",
        "overlays/world_line.vert.hlsl",
        "pipelines/forward/indexed_object_mask.vert.hlsl",
        "scene_renderer/probes/irradiance_probe_preview.vert.hlsl",
        "scene_renderer/probes/reflection_probe_preview.vert.hlsl",
        "scene_renderer/wireframe/wireframe.vert.hlsl",
    };
    for (const char* relativePath : dualTargetVertexSources) {
        const std::filesystem::path sourcePath = shaderRoot / relativePath;
        const std::string source = ReadTextFile(sourcePath);
        SCOPED_TRACE(sourcePath.string());
        ASSERT_FALSE(source.empty()) << "Missing product D3D12 vertex shader";
        EXPECT_NE(source.find("DuctLogicalClipToNativeClip("), std::string::npos)
            << "Migrated vertex shaders must cross the one shared clip-space boundary";
    }
    const auto forward = ReadTextFile(shaderRoot / "scene_renderer/forward/scene_vertex.hlsli");
    EXPECT_NE(forward.find("DuctLogicalClipToD3D12NativeClip"), std::string::npos);
}

} // namespace
