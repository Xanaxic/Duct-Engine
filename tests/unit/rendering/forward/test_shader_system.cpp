#include "engine/rendering/shader_system/shader_library.h"

#include <gtest/gtest.h>

#include "tests/shared/temp_dir.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string_view>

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

constexpr std::string_view kSpirvMagicSha256 =
    "b263db113857145cd1ec390021310f185f50bd5e3027f4111c1c5d9b7c0890a4";
constexpr std::string_view kDxbcTestSha256 =
    "178f669166308fb53d9cac1fb6f2350675bae55f9fb473cfcca8bc0e9282dc30";

TEST(ShaderLibrary, ShadowSamplerArrayReflectionHasFourElementsOnBothBackends) {
    auto library = Library::LoadFromPackageRoot(RepoShaderRoot());
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();
    const VariantKey key{
        .shader = {"scene_renderer.forward"}, .variant = "shadowed", .entryPoint = {"main"}};
    for (const auto backend : {rhi::Backend::Vulkan, rhi::Backend::D3D12}) {
        auto package = library.Unwrap().FindVariantStage(key, Stage::Fragment, backend);
        ASSERT_TRUE(package.IsOk()) << package.GetError().Message();
        const auto& bindings = package.Unwrap().reflection.resources;
        const auto array = std::find_if(bindings.begin(), bindings.end(), [](const auto& binding) {
            return binding.name == "uShadowMaps";
        });
        ASSERT_NE(array, bindings.end());
        EXPECT_EQ(array->count, 4U);
        EXPECT_EQ(array->type, rhi::BindingType::CombinedImageSampler);
    }
}

TEST(ShaderLibrary, RayQueryModuleIsOnlyMaterializedOnExplicitLookup) {
    auto library = Library::LoadFromPackageRoot(RepoShaderRoot());
    ASSERT_TRUE(library.IsOk()) << FormatError(library.GetError());
    const auto packages = library.Unwrap().Packages();
    const auto hardware = std::ranges::find_if(packages, [](const Package& package) {
        return package.id.value == "render_runtime.lightmap_bake" && package.variant == "ray_query";
    });
    ASSERT_NE(hardware, packages.end());
    EXPECT_TRUE(hardware->bytecode.bytes.empty());
    EXPECT_EQ(hardware->targetProfile, "cs_6_5");
    EXPECT_TRUE(hardware->featureSet.inlineRayQuery);
    const auto binding =
        std::ranges::find(hardware->reflection.resources, 2U, &ResourceBinding::slot);
    ASSERT_NE(binding, hardware->reflection.resources.end());
    EXPECT_EQ(binding->type, rhi::BindingType::AccelerationStructure);
    EXPECT_EQ(binding->stages, rhi::ShaderStageMask::Compute);
    EXPECT_EQ(binding->count, 1U);

    for (const auto backend : {rhi::Backend::Vulkan, rhi::Backend::D3D12}) {
        const VariantKey key{.shader = hardware->id, .variant = hardware->variant};
        const auto loaded = library.Unwrap().FindVariantStage(key, Stage::Compute, backend);
        ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
        EXPECT_FALSE(loaded.Unwrap().bytecode.bytes.empty());
    }
}

TEST(ShaderLibrary, MissingFeatureArtifactFailsLookupWithoutBlockingLibraryStartup) {
    auto root = tests::TempDir::Create("ray_query_shader_manifest");
    ASSERT_TRUE(root.IsOk()) << FormatError(root.GetError());
    {
        std::ofstream out(root.Unwrap().Subpath(kPackageManifestName));
        out << "version|3\n"
            << "package|bake|ray_query|1|0|compute|main|spirv|missing.spv|test|"
            << kSpirvMagicSha256 << "\n"
            << "require|bake|ray_query|compute|cs_6_5|inline_ray_query\n"
            << "resource|bake|ray_query|compute|Frame|bakeTlas|2|acceleration_structure|compute\n";
        ASSERT_TRUE(out.good());
    }
    auto library = Library::LoadFromPackageRoot(root.Unwrap().Path());
    ASSERT_TRUE(library.IsOk()) << FormatError(library.GetError());
    const auto loaded = library.Unwrap().FindVariantStage(
        {.shader = {"bake"}, .variant = "ray_query"}, Stage::Compute, rhi::Backend::Vulkan);
    ASSERT_TRUE(loaded.IsErr());
    EXPECT_EQ(loaded.GetError().Code(), ErrorCode::FileNotFound);
}

TEST(ShaderLibrary, RejectsInlineRayQueryWithoutTheCompute65Profile) {
    auto root = tests::TempDir::Create("invalid_ray_query_shader_manifest");
    ASSERT_TRUE(root.IsOk()) << FormatError(root.GetError());
    {
        std::ofstream out(root.Unwrap().Subpath(kPackageManifestName));
        out << "version|3\n"
            << "package|bake|ray_query|1|0|compute|main|spirv|missing.spv|test|"
            << kSpirvMagicSha256 << "\n"
            << "require|bake|ray_query|compute|cs_6_0|inline_ray_query\n";
        ASSERT_TRUE(out.good());
    }
    auto library = Library::LoadFromPackageRoot(root.Unwrap().Path());
    ASSERT_TRUE(library.IsErr());
    EXPECT_EQ(library.GetError().Code(), ErrorCode::InvalidData);
}

TEST(ShaderLibrary, RejectsAmbiguousVariantLookupWithoutStage) {
    auto library = Library::LoadFromPackageRoot(RepoShaderRoot());
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();

    VariantKey key;
    key.shader = Id{"scene_renderer.forward"};
    key.variant = "standard_pbr";
    key.entryPoint = EntryPointId{"main"};

    auto package = library.Unwrap().FindVariant(key, rhi::Backend::Vulkan);
    ASSERT_TRUE(package.IsErr());
    EXPECT_NE(std::string(package.GetError().Message()).find("multiple stages"), std::string::npos);
}

TEST(ShaderLibrary, LooksUpSpecificStageWithoutPathContract) {
    auto library = Library::LoadFromPackageRoot(RepoShaderRoot());
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();

    VariantKey key;
    key.shader = Id{"scene_renderer.forward"};
    key.variant = "standard_pbr";
    key.entryPoint = EntryPointId{"main"};

    auto vertexPackage =
        library.Unwrap().FindVariantStage(key, Stage::Vertex, rhi::Backend::Vulkan);
    ASSERT_TRUE(vertexPackage.IsOk()) << vertexPackage.GetError().Message();
    EXPECT_EQ(vertexPackage.Unwrap().stage, Stage::Vertex);
    EXPECT_EQ(vertexPackage.Unwrap().packageVersion.major, 1U);
    EXPECT_EQ(vertexPackage.Unwrap().bytecode.format, rhi::ShaderBytecodeFormat::Spirv);
    EXPECT_FALSE(vertexPackage.Unwrap().bytecode.bytes.empty());
    EXPECT_FALSE(vertexPackage.Unwrap().reflection.resources.empty());
    EXPECT_FALSE(vertexPackage.Unwrap().compilerVersion.empty());

    auto fragmentPackage =
        library.Unwrap().FindVariantStage(key, Stage::Fragment, rhi::Backend::Vulkan);
    ASSERT_TRUE(fragmentPackage.IsOk()) << fragmentPackage.GetError().Message();
    EXPECT_EQ(fragmentPackage.Unwrap().stage, Stage::Fragment);
    EXPECT_NE(vertexPackage.Unwrap().bytecode.contentHash,
              fragmentPackage.Unwrap().bytecode.contentHash);
}

TEST(ShaderLibrary, StandardPbrIndexedMaterialBindingsMatchForwardShaderContract) {
    auto library = Library::LoadFromPackageRoot(RepoShaderRoot());
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();

    VariantKey key;
    key.shader = Id{"scene_renderer.forward"};
    key.variant = "standard_pbr";
    key.entryPoint = EntryPointId{"main"};
    auto fragmentPackage =
        library.Unwrap().FindVariantStage(key, Stage::Fragment, rhi::Backend::Vulkan);
    ASSERT_TRUE(fragmentPackage.IsOk()) << fragmentPackage.GetError().Message();
    const auto& resources = fragmentPackage.Unwrap().reflection.resources;

    struct ExpectedBinding {
        const char* name;
        std::uint32_t slot;
        rhi::BindingType type;
        std::uint32_t count;
    };
    const std::array<ExpectedBinding, 3> expected{{
        {"MaterialRecords", 0, rhi::BindingType::ReadOnlyStorageBuffer, 1},
        {"MaterialTextures", 1, rhi::BindingType::SampledTexture, 4096},
        {"MaterialSamplers", 2, rhi::BindingType::Sampler, 256},
    }};
    for (const auto& resource : expected) {
        const auto it = std::find_if(
            resources.begin(), resources.end(), [&resource](const ResourceBinding& binding) {
                return binding.group.value == "SceneResources" && binding.slot == resource.slot;
            });
        ASSERT_NE(it, resources.end()) << resource.name;
        EXPECT_EQ(it->name, resource.name);
        EXPECT_EQ(it->type, resource.type);
        EXPECT_EQ(it->count, resource.count);
        EXPECT_TRUE(rhi::HasAllFlags(it->stages, rhi::ShaderStageMask::Fragment));
    }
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
        std::ofstream manifest(packageRoot / kPackageManifestName);
        manifest << "version|2\n"
                 << "package|d3d12.forward|standard_pbr|1|0|vertex|main|spirv|"
                    "vulkan_forward.vs.spv|glslang-test-spirv-v1|"
                 << kSpirvMagicSha256 << "\n"
                 << "resource|d3d12.forward|standard_pbr|vertex|Frame|SceneFrameUniforms|0|uniform|"
                    "vertex\n"
                 << "vertex|d3d12.forward|standard_pbr|vertex|POSITION|0|float3|0|12\n"
                 << "package|d3d12.forward|standard_pbr|1|0|vertex|main|dxil|"
                    "d3d12_forward.vs.dxil|dxc-test-dxil-v1|"
                 << kDxbcTestSha256 << "\n";
    }

    auto library = Library::LoadFromPackageRoot(packageRoot);
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();

    VariantKey key;
    key.shader = Id{"d3d12.forward"};
    key.variant = "standard_pbr";
    key.entryPoint = EntryPointId{"main"};

    auto d3d12Package = library.Unwrap().FindVariantStage(key, Stage::Vertex, rhi::Backend::D3D12);
    ASSERT_TRUE(d3d12Package.IsOk()) << d3d12Package.GetError().Message();
    EXPECT_EQ(d3d12Package.Unwrap().bytecode.format, rhi::ShaderBytecodeFormat::Dxil);
    EXPECT_EQ(d3d12Package.Unwrap().compilerVersion, "dxc-test-dxil-v1");
    EXPECT_FALSE(d3d12Package.Unwrap().reflection.resources.empty());
    EXPECT_FALSE(d3d12Package.Unwrap().reflection.vertexInput.attributes.empty());

    auto vulkanPackage =
        library.Unwrap().FindVariantStage(key, Stage::Vertex, rhi::Backend::Vulkan);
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
        std::ofstream manifest(packageRoot / kPackageManifestName, std::ios::binary);
        manifest << "version|2\r\n"
                 << "package|crlf.shader|standard|1|0|vertex|main|spirv|crlf.vs.spv|"
                    "glslang-test-crlf-v1|"
                 << kSpirvMagicSha256 << "\r\n";
    }

    auto library = Library::LoadFromPackageRoot(packageRoot);
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();

    VariantKey key;
    key.shader = Id{"crlf.shader"};
    key.variant = "standard";
    key.entryPoint = EntryPointId{"main"};
    auto package = library.Unwrap().FindVariantStage(key, Stage::Vertex, rhi::Backend::Vulkan);
    ASSERT_TRUE(package.IsOk()) << package.GetError().Message();
    EXPECT_EQ(package.Unwrap().compilerVersion, "glslang-test-crlf-v1");

    std::filesystem::remove_all(packageRoot);
}

TEST(ShaderLibrary, MissingPackageAndVariantAreDiagnosticErrors) {
    auto library = Library::LoadFromPackageRoot(RepoShaderRoot());
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();

    VariantKey missingPackage;
    missingPackage.shader = Id{"missing.package"};
    missingPackage.variant = "standard_pbr";
    missingPackage.entryPoint = EntryPointId{"main"};
    auto missingPackageResult = library.Unwrap().FindVariant(missingPackage, rhi::Backend::Vulkan);
    EXPECT_TRUE(missingPackageResult.IsErr());
    EXPECT_NE(std::string(missingPackageResult.GetError().Message()).find("missing shader package"),
              std::string::npos);

    VariantKey missingVariant;
    missingVariant.shader = Id{"scene_renderer.forward"};
    missingVariant.variant = "not_a_variant";
    missingVariant.entryPoint = EntryPointId{"main"};
    auto missingVariantResult = library.Unwrap().FindVariant(missingVariant, rhi::Backend::Vulkan);
    EXPECT_TRUE(missingVariantResult.IsErr());
    EXPECT_NE(std::string(missingVariantResult.GetError().Message()).find("missing shader variant"),
              std::string::npos);
}

TEST(ShaderLibrary, BackendBytecodeFormatMismatchFailsWithoutFallback) {
    Package dxilPackage;
    dxilPackage.id = Id{"d3d12.forward"};
    dxilPackage.packageVersion = PackageVersion{1, 0};
    dxilPackage.variant = "standard_pbr";
    dxilPackage.entryPoint = EntryPointId{"main"};
    dxilPackage.stage = Stage::Vertex;
    dxilPackage.bytecode.format = rhi::ShaderBytecodeFormat::Dxil;
    dxilPackage.bytecode.bytes = {std::byte{'D'}, std::byte{'X'}, std::byte{'B'}, std::byte{'C'}};

    auto vulkanResult = ValidatePackageForBackend(dxilPackage, rhi::Backend::Vulkan);
    EXPECT_TRUE(vulkanResult.IsErr());
    EXPECT_NE(std::string(vulkanResult.GetError().Message()).find("unsupported bytecode"),
              std::string::npos);

    auto d3d12Result = ValidatePackageForBackend(dxilPackage, rhi::Backend::D3D12);
    EXPECT_TRUE(d3d12Result.IsOk()) << d3d12Result.GetError().Message();

    Package spirvPackage = dxilPackage;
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
    EXPECT_NE(
        std::string(unsupportedBackendResult.GetError().Message()).find("unsupported RHI backend"),
        std::string::npos);
}

TEST(ShaderReflection, RejectsPipelineLayoutMismatch) {
    Reflection reflection;
    reflection.resources.push_back(ResourceBinding{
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
        .resources = {ResourceBinding{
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
        .resources = {ResourceBinding{
            .group = BindingGroupId{"GlobalFrame"},
            .name = "PerFrame",
            .slot = 0,
            .type = rhi::BindingType::UniformBuffer,
            .stages = rhi::ShaderStageMask::Vertex | rhi::ShaderStageMask::Fragment,
            .count = 1,
        }},
    });
    layout.groups.push_back(PipelineLayoutGroup{
        .group = BindingGroupId{"SceneResources"},
        .resources =
            {
                {.group = BindingGroupId{"SceneResources"},
                 .name = "MaterialRecords",
                 .slot = 0,
                 .type = rhi::BindingType::ReadOnlyStorageBuffer,
                 .stages = rhi::ShaderStageMask::Fragment,
                 .stride = 272},
                {.group = BindingGroupId{"SceneResources"},
                 .name = "MaterialTextures",
                 .slot = 1,
                 .type = rhi::BindingType::SampledTexture,
                 .stages = rhi::ShaderStageMask::Fragment,
                 .count = 4096,
                 .sampledView = rhi::SampledViewClass::Float2D},
                {.group = BindingGroupId{"SceneResources"},
                 .name = "MaterialSamplers",
                 .slot = 2,
                 .type = rhi::BindingType::Sampler,
                 .stages = rhi::ShaderStageMask::Fragment,
                 .count = 256},
            },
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
        ResolveShaderVisibleLayoutNumbering(PipelineLayoutGroupRole::SceneResources);
    ASSERT_TRUE(bindlessNumbering.IsOk()) << bindlessNumbering.GetError().Message();
    EXPECT_EQ(bindlessNumbering.Unwrap().vulkanSet, 1u);
    EXPECT_EQ(bindlessNumbering.Unwrap().d3d12RegisterSpace, 1u);
    EXPECT_TRUE(bindlessNumbering.Unwrap().bindlessTable);
}

TEST(ShaderReflection, RejectsMaterialSceneConventionalFallbackRoles) {
    PipelineLayoutDescriptor layout;
    layout.groups.push_back(PipelineLayoutGroup{
        .group = BindingGroupId{"Material"},
        .resources = {ResourceBinding{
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
        .package = Id{"rt.probe"},
        .entryPoint = EntryPointId{"main"},
        .stage = RayTracingStageKind::RayGeneration,
    });
    desc.stages.push_back(RayTracingShaderStage{
        .package = Id{"rt.probe"},
        .entryPoint = EntryPointId{"main"},
        .stage = RayTracingStageKind::Miss,
    });
    desc.stages.push_back(RayTracingShaderStage{
        .package = Id{"rt.probe"},
        .entryPoint = EntryPointId{"main"},
        .stage = RayTracingStageKind::ClosestHit,
    });
    desc.sbt = ShaderBindingTableLayout{
        .rayGenerationRecordCount = 1,
        .missRecordCount = 1,
        .hitGroupRecordCount = 1,
    };

    auto setup = ValidateRayTracingPipelineSetup(desc, rhi::Backend::Vulkan,
                                                 FeatureSet{.rayTracing = false});
    EXPECT_TRUE(setup.IsErr());
    EXPECT_NE(std::string(setup.GetError().Message()).find("ray tracing unsupported"),
              std::string::npos);

    auto supported =
        ValidateRayTracingPipelineSetup(desc, rhi::Backend::D3D12, FeatureSet{.rayTracing = true});
    EXPECT_TRUE(supported.IsOk()) << supported.GetError().Message();
}

} // namespace
