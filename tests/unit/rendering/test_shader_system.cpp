#include "engine/rendering/shader_system/shader_library.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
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

[[nodiscard]] auto MakeTestSpirvBytes() -> std::array<std::byte, 4> {
    std::array<std::byte, 4> bytes{};
    const std::uint32_t magic = 0x07230203;
    std::memcpy(bytes.data(), &magic, sizeof(magic));
    return bytes;
}

TEST(ShaderLibrary, RejectsAmbiguousVariantLookupWithoutStage) {
    auto library = ShaderLibrary::LoadFromPackageRoot(RepoShaderRoot());
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();

    ShaderVariantKey key;
    key.shader = ShaderId{"scene_renderer.forward"};
    key.variant = "standard_pbr";
    key.entryPoint = ShaderEntryPointId{"main"};

    auto package = library.Unwrap().FindVariant(key, rhi::Backend::Vulkan);
    ASSERT_TRUE(package.IsErr());
    EXPECT_NE(std::string(package.GetError().Message()).find("multiple stages"), std::string::npos);
}

TEST(ShaderLibrary, LooksUpSpecificStageWithoutPathContract) {
    auto library = ShaderLibrary::LoadFromPackageRoot(RepoShaderRoot());
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();

    ShaderVariantKey key;
    key.shader = ShaderId{"scene_renderer.forward"};
    key.variant = "standard_pbr";
    key.entryPoint = ShaderEntryPointId{"main"};

    auto vertexPackage =
        library.Unwrap().FindVariantStage(key, ShaderStage::Vertex, rhi::Backend::Vulkan);
    ASSERT_TRUE(vertexPackage.IsOk()) << vertexPackage.GetError().Message();
    EXPECT_EQ(vertexPackage.Unwrap().stage, ShaderStage::Vertex);
    EXPECT_EQ(vertexPackage.Unwrap().packageVersion.major, 1U);
    EXPECT_EQ(vertexPackage.Unwrap().bytecode.format, rhi::ShaderBytecodeFormat::Spirv);
    EXPECT_FALSE(vertexPackage.Unwrap().bytecode.bytes.empty());
    EXPECT_FALSE(vertexPackage.Unwrap().reflection.resources.empty());
    EXPECT_FALSE(vertexPackage.Unwrap().compilerVersion.empty());

    auto fragmentPackage =
        library.Unwrap().FindVariantStage(key, ShaderStage::Fragment, rhi::Backend::Vulkan);
    ASSERT_TRUE(fragmentPackage.IsOk()) << fragmentPackage.GetError().Message();
    EXPECT_EQ(fragmentPackage.Unwrap().stage, ShaderStage::Fragment);
    EXPECT_NE(vertexPackage.Unwrap().bytecode.contentHash,
              fragmentPackage.Unwrap().bytecode.contentHash);
}

TEST(ShaderLibrary, LoadsD3D12DxilPackageWithoutVulkanFallback) {
    const std::filesystem::path packageRoot =
        std::filesystem::path{::testing::TempDir()} / "duct_shader_system_dxil_package";
    std::filesystem::remove_all(packageRoot);
    std::filesystem::create_directories(packageRoot);

    const auto spirvBytes = MakeTestSpirvBytes();
    {
        std::ofstream artifact(packageRoot / "vulkan_forward.vs.spv", std::ios::binary);
        artifact.write(reinterpret_cast<const char*>(spirvBytes.data()),
                       static_cast<std::streamsize>(spirvBytes.size()));
    }
    {
        std::ofstream artifact(packageRoot / "d3d12_forward.vs.dxil", std::ios::binary);
        artifact.write("DXBCduct-test", 13);
    }
    {
        std::ofstream manifest(packageRoot / "shader_packages.ductshader");
        manifest << "version|1\n"
                 << "package|d3d12.forward|standard_pbr|1|0|vertex|main|spirv|"
                    "vulkan_forward.vs.spv|glslang-test-spirv-v1\n"
                 << "resource|d3d12.forward|standard_pbr|vertex|Frame|PerFrame|0|uniform|vertex\n"
                 << "vertex|d3d12.forward|standard_pbr|vertex|POSITION|0|float3|0|12\n"
                 << "package|d3d12.forward|standard_pbr|1|0|vertex|main|dxil|"
                    "d3d12_forward.vs.dxil|dxc-test-dxil-v1\n";
    }

    auto library = ShaderLibrary::LoadFromPackageRoot(packageRoot);
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();

    ShaderVariantKey key;
    key.shader = ShaderId{"d3d12.forward"};
    key.variant = "standard_pbr";
    key.entryPoint = ShaderEntryPointId{"main"};

    auto d3d12Package =
        library.Unwrap().FindVariantStage(key, ShaderStage::Vertex, rhi::Backend::D3D12);
    ASSERT_TRUE(d3d12Package.IsOk()) << d3d12Package.GetError().Message();
    EXPECT_EQ(d3d12Package.Unwrap().bytecode.format, rhi::ShaderBytecodeFormat::Dxil);
    EXPECT_EQ(d3d12Package.Unwrap().compilerVersion, "dxc-test-dxil-v1");
    EXPECT_FALSE(d3d12Package.Unwrap().reflection.resources.empty());
    EXPECT_FALSE(d3d12Package.Unwrap().reflection.vertexInput.attributes.empty());

    auto vulkanPackage =
        library.Unwrap().FindVariantStage(key, ShaderStage::Vertex, rhi::Backend::Vulkan);
    ASSERT_TRUE(vulkanPackage.IsOk()) << vulkanPackage.GetError().Message();
    EXPECT_EQ(vulkanPackage.Unwrap().bytecode.format, rhi::ShaderBytecodeFormat::Spirv);
    EXPECT_EQ(vulkanPackage.Unwrap().compilerVersion, "glslang-test-spirv-v1");

    std::filesystem::remove_all(packageRoot);
}

TEST(ShaderLibrary, LoadsCrLfManifestWithoutPollutingPackageFields) {
    const std::filesystem::path packageRoot =
        std::filesystem::path{::testing::TempDir()} / "duct_shader_system_crlf_package";
    std::filesystem::remove_all(packageRoot);
    std::filesystem::create_directories(packageRoot);

    const auto spirvBytes = MakeTestSpirvBytes();
    {
        std::ofstream artifact(packageRoot / "crlf.vs.spv", std::ios::binary);
        artifact.write(reinterpret_cast<const char*>(spirvBytes.data()),
                       static_cast<std::streamsize>(spirvBytes.size()));
    }
    {
        std::ofstream manifest(packageRoot / "shader_packages.ductshader", std::ios::binary);
        manifest << "version|1\r\n"
                 << "package|crlf.shader|standard|1|0|vertex|main|spirv|crlf.vs.spv|"
                    "glslang-test-crlf-v1\r\n";
    }

    auto library = ShaderLibrary::LoadFromPackageRoot(packageRoot);
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();

    ShaderVariantKey key;
    key.shader = ShaderId{"crlf.shader"};
    key.variant = "standard";
    key.entryPoint = ShaderEntryPointId{"main"};
    auto package =
        library.Unwrap().FindVariantStage(key, ShaderStage::Vertex, rhi::Backend::Vulkan);
    ASSERT_TRUE(package.IsOk()) << package.GetError().Message();
    EXPECT_EQ(package.Unwrap().compilerVersion, "glslang-test-crlf-v1");

    std::filesystem::remove_all(packageRoot);
}

TEST(ShaderLibrary, MissingPackageAndVariantAreDiagnosticErrors) {
    auto library = ShaderLibrary::LoadFromPackageRoot(RepoShaderRoot());
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();

    ShaderVariantKey missingPackage;
    missingPackage.shader = ShaderId{"missing.package"};
    missingPackage.variant = "standard_pbr";
    missingPackage.entryPoint = ShaderEntryPointId{"main"};
    auto missingPackageResult = library.Unwrap().FindVariant(missingPackage, rhi::Backend::Vulkan);
    EXPECT_TRUE(missingPackageResult.IsErr());
    EXPECT_NE(std::string(missingPackageResult.GetError().Message()).find("missing shader package"),
              std::string::npos);

    ShaderVariantKey missingVariant;
    missingVariant.shader = ShaderId{"scene_renderer.forward"};
    missingVariant.variant = "not_a_variant";
    missingVariant.entryPoint = ShaderEntryPointId{"main"};
    auto missingVariantResult = library.Unwrap().FindVariant(missingVariant, rhi::Backend::Vulkan);
    EXPECT_TRUE(missingVariantResult.IsErr());
    EXPECT_NE(std::string(missingVariantResult.GetError().Message()).find("missing shader variant"),
              std::string::npos);
}

TEST(ShaderLibrary, BackendBytecodeFormatMismatchFailsWithoutFallback) {
    ShaderPackage dxilPackage;
    dxilPackage.id = ShaderId{"d3d12.forward"};
    dxilPackage.packageVersion = ShaderPackageVersion{1, 0};
    dxilPackage.variant = "standard_pbr";
    dxilPackage.entryPoint = ShaderEntryPointId{"main"};
    dxilPackage.stage = ShaderStage::Vertex;
    dxilPackage.bytecode.format = rhi::ShaderBytecodeFormat::Dxil;
    dxilPackage.bytecode.bytes = {std::byte{'D'}, std::byte{'X'}, std::byte{'B'}, std::byte{'C'}};

    auto vulkanResult = ValidatePackageForBackend(dxilPackage, rhi::Backend::Vulkan);
    EXPECT_TRUE(vulkanResult.IsErr());
    EXPECT_NE(std::string(vulkanResult.GetError().Message()).find("unsupported bytecode"),
              std::string::npos);

    auto d3d12Result = ValidatePackageForBackend(dxilPackage, rhi::Backend::D3D12);
    EXPECT_TRUE(d3d12Result.IsOk()) << d3d12Result.GetError().Message();

    ShaderPackage spirvPackage = dxilPackage;
    spirvPackage.bytecode.format = rhi::ShaderBytecodeFormat::Spirv;
    const auto spirvBytes = MakeTestSpirvBytes();
    spirvPackage.bytecode.bytes.assign(spirvBytes.begin(), spirvBytes.end());

    auto d3d12SpirvResult = ValidatePackageForBackend(spirvPackage, rhi::Backend::D3D12);
    EXPECT_TRUE(d3d12SpirvResult.IsErr());
    EXPECT_NE(std::string(d3d12SpirvResult.GetError().Message()).find("unsupported bytecode"),
              std::string::npos);

    auto vulkanSpirvResult = ValidatePackageForBackend(spirvPackage, rhi::Backend::Vulkan);
    EXPECT_TRUE(vulkanSpirvResult.IsOk()) << vulkanSpirvResult.GetError().Message();

    auto unsupportedBackendResult =
        ValidatePackageForBackend(dxilPackage, static_cast<rhi::Backend>(0xFF));
    EXPECT_TRUE(unsupportedBackendResult.IsErr());
    EXPECT_NE(std::string(unsupportedBackendResult.GetError().Message()).find("unsupported RHI backend"),
              std::string::npos);
}

TEST(ShaderReflection, RejectsPipelineLayoutMismatch) {
    ShaderReflection reflection;
    reflection.resources.push_back(ShaderResourceBinding{
        .group = BindingGroupId{"Frame"},
        .name = "PerFrame",
        .slot = 0,
        .type = rhi::BindingType::UniformBuffer,
        .stages = rhi::ShaderStageMask::Vertex | rhi::ShaderStageMask::Fragment,
        .count = 1,
    });

    PipelineLayoutDescriptor layout;
    layout.groups.push_back(PipelineLayoutGroup{
        .group = BindingGroupId{"Frame"},
        .resources = {ShaderResourceBinding{
            .group = BindingGroupId{"Frame"},
            .name = "PerFrame",
            .slot = 0,
            .type = rhi::BindingType::CombinedImageSampler,
            .stages = rhi::ShaderStageMask::Fragment,
            .count = 1,
        }},
    });

    auto report = ValidatePipelineLayoutCompatibility(reflection, layout);
    EXPECT_FALSE(report.compatible);
    EXPECT_NE(report.diagnostics.front().find("reflection/resource binding mismatch"),
              std::string::npos);
}

TEST(ShaderReflection, ValidatesNamedBindlessLayoutRolesAndNumbering) {
    PipelineLayoutDescriptor layout;
    layout.groups.push_back(PipelineLayoutGroup{
        .group = BindingGroupId{"GlobalFrame"},
        .resources = {ShaderResourceBinding{
            .group = BindingGroupId{"GlobalFrame"},
            .name = "PerFrame",
            .slot = 0,
            .type = rhi::BindingType::UniformBuffer,
            .stages = rhi::ShaderStageMask::Vertex | rhi::ShaderStageMask::Fragment,
            .count = 1,
        }},
    });
    layout.groups.push_back(PipelineLayoutGroup{
        .group = BindingGroupId{"BindlessSampledTextures"},
        .resources = {ShaderResourceBinding{
            .group = BindingGroupId{"BindlessSampledTextures"},
            .name = "MaterialTextures",
            .slot = 0,
            .type = rhi::BindingType::CombinedImageSampler,
            .stages = rhi::ShaderStageMask::Fragment,
            .count = 4096,
        }},
    });

    auto report = ValidatePipelineLayoutRoles(layout);
    EXPECT_TRUE(report.compatible) << report.diagnostics.front();

    auto globalNumbering =
        ResolveShaderVisibleLayoutNumbering(PipelineLayoutGroupRole::GlobalFrame);
    ASSERT_TRUE(globalNumbering.IsOk()) << globalNumbering.GetError().Message();
    EXPECT_EQ(globalNumbering.Unwrap().vulkanSet, 0u);
    EXPECT_EQ(globalNumbering.Unwrap().d3d12RegisterSpace, 0u);
    EXPECT_TRUE(globalNumbering.Unwrap().conventionallyBound);

    auto bindlessNumbering =
        ResolveShaderVisibleLayoutNumbering(PipelineLayoutGroupRole::BindlessSampledTextures);
    ASSERT_TRUE(bindlessNumbering.IsOk()) << bindlessNumbering.GetError().Message();
    EXPECT_EQ(bindlessNumbering.Unwrap().vulkanSet, 4u);
    EXPECT_EQ(bindlessNumbering.Unwrap().d3d12RegisterSpace, 4u);
    EXPECT_TRUE(bindlessNumbering.Unwrap().bindlessTable);
}

TEST(ShaderReflection, RejectsMaterialSceneConventionalFallbackRoles) {
    PipelineLayoutDescriptor layout;
    layout.groups.push_back(PipelineLayoutGroup{
        .group = BindingGroupId{"Material"},
        .resources = {ShaderResourceBinding{
            .group = BindingGroupId{"Material"},
            .name = "Albedo",
            .slot = 1,
            .type = rhi::BindingType::CombinedImageSampler,
            .stages = rhi::ShaderStageMask::Fragment,
            .count = 1,
        }},
    });

    auto report = ValidatePipelineLayoutRoles(layout);

    EXPECT_FALSE(report.compatible);
    ASSERT_FALSE(report.diagnostics.empty());
    EXPECT_NE(report.diagnostics.front().find("material/scene"), std::string::npos);
    EXPECT_NE(report.diagnostics.front().find("bindless"), std::string::npos);
}

TEST(RayTracingShaderSchema, ValidatesStageAndUnsupportedBackendDiagnostics) {
    RayTracingPipelineDescriptor desc;
    desc.pipelineName = "rt_probe";
    desc.stages.push_back(RayTracingShaderStage{
        .package = ShaderId{"rt.probe"},
        .entryPoint = ShaderEntryPointId{"main"},
        .stage = RayTracingStageKind::RayGeneration,
    });
    desc.stages.push_back(RayTracingShaderStage{
        .package = ShaderId{"rt.probe"},
        .entryPoint = ShaderEntryPointId{"main"},
        .stage = RayTracingStageKind::Miss,
    });
    desc.stages.push_back(RayTracingShaderStage{
        .package = ShaderId{"rt.probe"},
        .entryPoint = ShaderEntryPointId{"main"},
        .stage = RayTracingStageKind::ClosestHit,
    });
    desc.sbt = ShaderBindingTableLayout{
        .rayGenerationRecordCount = 1,
        .missRecordCount = 1,
        .hitGroupRecordCount = 1,
    };

    auto setup = ValidateRayTracingPipelineSetup(desc, rhi::Backend::Vulkan,
                                                 ShaderFeatureSet{.rayTracing = false});
    EXPECT_TRUE(setup.IsErr());
    EXPECT_NE(std::string(setup.GetError().Message()).find("ray tracing unsupported"), std::string::npos);

    auto supported = ValidateRayTracingPipelineSetup(desc, rhi::Backend::D3D12,
                                                     ShaderFeatureSet{.rayTracing = true});
    EXPECT_TRUE(supported.IsOk()) << supported.GetError().Message();
}

} // namespace
