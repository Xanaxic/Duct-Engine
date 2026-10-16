#include "tools/asset_importer/material_asset_output.h"

#include "engine/resource/asset_manifest.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <gtest/gtest.h>
#include <string>
#include <vector>

using duct::asset_importer::BuildImportManifest;
using duct::asset_importer::ProducedAssetInfo;
using duct::core::AssetId;
using duct::resource::AssetManifest;

static auto MakeTestAssetId(std::uint64_t hi, std::uint64_t lo) -> AssetId {
    return AssetId{hi, lo};
}

static auto MakeTestArtifactId(std::uint64_t hi, std::uint64_t lo) -> duct::core::ArtifactId {
    return duct::core::ArtifactId{hi, lo};
}

// BU1: Sibling outputs become filenames
TEST(ImportManifestBuild, SiblingOutputs) {
    auto meshAssetId = MakeTestAssetId(1, 1);
    auto meshArtifactId = MakeTestArtifactId(meshAssetId.hi, meshAssetId.lo + 100);
    auto texAssetId = MakeTestAssetId(2, 2);
    auto matAssetId = MakeTestAssetId(3, 3);

    std::filesystem::path outputMeshPath = "model.ductmesh";
    std::filesystem::path manifestPath = "model.ductmanifest";

    std::vector<ProducedAssetInfo> sidecarInfos;
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::BaseColorTexture;
        info.slot = 0;
        info.outputPath = "model_0.ducttex";
        info.assetId = texAssetId;
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::Material;
        info.slot = 0;
        info.outputPath = "model_0.ductmat";
        info.assetId = matAssetId;
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }

    auto result = BuildImportManifest(meshAssetId, meshArtifactId, sidecarInfos, outputMeshPath,
                                      manifestPath);
    ASSERT_TRUE(result.IsOk());
    auto manifest = std::move(result).Unwrap();

    EXPECT_TRUE(manifest.assets.size() == 3);
    // Mesh path should be "model.ductmesh"
    EXPECT_TRUE(manifest.assets[0].path == "model.ductmesh");
    EXPECT_TRUE(manifest.assets[0].kind == duct::resource::ManifestAssetKind::Mesh);
    EXPECT_TRUE(manifest.assets[0].slot == 0);
    // Texture path
    EXPECT_TRUE(manifest.assets[1].path == "model_0.ducttex");
    EXPECT_TRUE(manifest.assets[1].kind == duct::resource::ManifestAssetKind::BaseColorTexture);
    // Material path
    EXPECT_TRUE(manifest.assets[2].path == "model_0.ductmat");
    EXPECT_TRUE(manifest.assets[2].kind == duct::resource::ManifestAssetKind::Material);

    EXPECT_TRUE(manifest.rootMeshAssetId == meshAssetId);
    EXPECT_TRUE(manifest.manifestVersion == 3);
}

// BU2: Subdirectory paths stay manifest-relative
TEST(ImportManifestBuild, SubdirectoryPaths) {
    auto meshAssetId = MakeTestAssetId(1, 1);
    auto meshArtifactId = MakeTestArtifactId(meshAssetId.hi, meshAssetId.lo + 100);
    auto texAssetId = MakeTestAssetId(2, 2);

    std::filesystem::path outputMeshPath = "outdir/model.ductmesh";
    std::filesystem::path manifestPath = "outdir/model.ductmanifest";

    std::vector<ProducedAssetInfo> sidecarInfos;
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::BaseColorTexture;
        info.slot = 0;
        info.outputPath = "outdir/textures/model_0.ducttex";
        info.assetId = texAssetId;
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }

    auto result = BuildImportManifest(meshAssetId, meshArtifactId, sidecarInfos, outputMeshPath,
                                      manifestPath);
    ASSERT_TRUE(result.IsOk());
    auto manifest = std::move(result).Unwrap();

    EXPECT_TRUE(manifest.assets.size() == 2);
    EXPECT_TRUE(manifest.assets[0].path == "model.ductmesh");
    EXPECT_TRUE(manifest.assets[1].path == "textures/model_0.ducttex");
}

// BU3: Escaping paths rejected
TEST(ImportManifestBuild, EscapingPathsRejected) {
    auto meshAssetId = MakeTestAssetId(1, 1);
    auto meshArtifactId = MakeTestArtifactId(meshAssetId.hi, meshAssetId.lo + 100);
    auto texAssetId = MakeTestAssetId(2, 2);

    std::filesystem::path outputMeshPath = "outdir/model.ductmesh";
    std::filesystem::path manifestPath = "outdir/model.ductmanifest";

    std::vector<ProducedAssetInfo> sidecarInfos;
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::BaseColorTexture;
        info.slot = 0;
        info.outputPath = "outside/model_0.ducttex"; // Outside manifest dir
        info.assetId = texAssetId;
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }

    auto result = BuildImportManifest(meshAssetId, meshArtifactId, sidecarInfos, outputMeshPath,
                                      manifestPath);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidPath);
}

// BU4: Slots propagated to entries
TEST(ImportManifestBuild, SlotsPropagated) {
    auto meshAssetId = MakeTestAssetId(1, 1);
    auto meshArtifactId = MakeTestArtifactId(meshAssetId.hi, meshAssetId.lo + 100);
    auto texAssetId = MakeTestAssetId(2, 2);
    auto matAssetId = MakeTestAssetId(3, 3);

    std::filesystem::path outputMeshPath = "model.ductmesh";
    std::filesystem::path manifestPath = "model.ductmanifest";

    std::vector<ProducedAssetInfo> sidecarInfos;
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::BaseColorTexture;
        info.slot = 2; // Non-default slot
        info.outputPath = "model_2.ducttex";
        info.assetId = texAssetId;
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::Material;
        info.slot = 2;
        info.outputPath = "model_2.ductmat";
        info.assetId = matAssetId;
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }

    auto result = BuildImportManifest(meshAssetId, meshArtifactId, sidecarInfos, outputMeshPath,
                                      manifestPath);
    ASSERT_TRUE(result.IsOk());
    auto manifest = std::move(result).Unwrap();

    EXPECT_TRUE(manifest.assets[1].slot == 2);
    EXPECT_TRUE(manifest.assets[2].slot == 2);
}

// BU5: Dependencies assembled by matching slots
TEST(ImportManifestBuild, DepsBySlot) {
    auto meshAssetId = MakeTestAssetId(1, 1);
    auto meshArtifactId = MakeTestArtifactId(meshAssetId.hi, meshAssetId.lo + 100);
    auto tex0AssetId = MakeTestAssetId(2, 2);
    auto mat0AssetId = MakeTestAssetId(3, 3);
    auto tex1AssetId = MakeTestAssetId(4, 4);
    auto mat1AssetId = MakeTestAssetId(5, 5);

    std::filesystem::path outputMeshPath = "model.ductmesh";
    std::filesystem::path manifestPath = "model.ductmanifest";

    std::vector<ProducedAssetInfo> sidecarInfos;
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::BaseColorTexture;
        info.slot = 0;
        info.outputPath = "model_0.ducttex";
        info.assetId = tex0AssetId;
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::Material;
        info.slot = 0;
        info.outputPath = "model_0.ductmat";
        info.assetId = mat0AssetId;
        info.dependencies.push_back(
            {mat0AssetId, tex0AssetId, duct::resource::ManifestDependencyUsage::BaseColor});
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::BaseColorTexture;
        info.slot = 1;
        info.outputPath = "model_1.ducttex";
        info.assetId = tex1AssetId;
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::Material;
        info.slot = 1;
        info.outputPath = "model_1.ductmat";
        info.assetId = mat1AssetId;
        info.dependencies.push_back(
            {mat1AssetId, tex1AssetId, duct::resource::ManifestDependencyUsage::BaseColor});
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }

    auto result = BuildImportManifest(meshAssetId, meshArtifactId, sidecarInfos, outputMeshPath,
                                      manifestPath);
    ASSERT_TRUE(result.IsOk());
    auto manifest = std::move(result).Unwrap();

    EXPECT_TRUE(manifest.dependencies.size() == 2);

    // Dep 0: material slot 0 -> texture slot 0
    EXPECT_TRUE(manifest.dependencies[0].fromAssetId == mat0AssetId);
    EXPECT_TRUE(manifest.dependencies[0].toAssetId == tex0AssetId);
    EXPECT_TRUE(manifest.dependencies[0].usage ==
                duct::resource::ManifestDependencyUsage::BaseColor);

    // Dep 1: material slot 1 -> texture slot 1
    EXPECT_TRUE(manifest.dependencies[1].fromAssetId == mat1AssetId);
    EXPECT_TRUE(manifest.dependencies[1].toAssetId == tex1AssetId);
    EXPECT_TRUE(manifest.dependencies[1].usage ==
                duct::resource::ManifestDependencyUsage::BaseColor);
}

TEST(ImportManifestBuild, BuildsDependenciesForAllTextureRoles) {
    auto meshAssetId = MakeTestAssetId(1, 1);
    auto meshArtifactId = MakeTestArtifactId(meshAssetId.hi, meshAssetId.lo + 100);
    auto materialAssetId = MakeTestAssetId(10, 10);

    std::filesystem::path outputMeshPath = "model.ductmesh";
    std::filesystem::path manifestPath = "model.ductmanifest";

    struct RoleCase {
        duct::resource::ManifestAssetKind kind = duct::resource::ManifestAssetKind::Unknown;
        duct::resource::ManifestDependencyUsage usage =
            duct::resource::ManifestDependencyUsage::Unknown;
        const char* outputPath = "";
        AssetId assetId{};
    };
    const std::array roles{
        RoleCase{duct::resource::ManifestAssetKind::BaseColorTexture,
                 duct::resource::ManifestDependencyUsage::BaseColor, "model_0_albedo.ducttex",
                 MakeTestAssetId(2, 2)},
        RoleCase{duct::resource::ManifestAssetKind::NormalTexture,
                 duct::resource::ManifestDependencyUsage::Normal, "model_0_normal.ducttex",
                 MakeTestAssetId(3, 3)},
        RoleCase{duct::resource::ManifestAssetKind::MetallicRoughnessTexture,
                 duct::resource::ManifestDependencyUsage::MetallicRoughness,
                 "model_0_metallic_roughness.ducttex", MakeTestAssetId(4, 4)},
        RoleCase{duct::resource::ManifestAssetKind::EmissiveTexture,
                 duct::resource::ManifestDependencyUsage::Emissive, "model_0_emissive.ducttex",
                 MakeTestAssetId(5, 5)},
        RoleCase{duct::resource::ManifestAssetKind::OcclusionTexture,
                 duct::resource::ManifestDependencyUsage::Occlusion, "model_0_occlusion.ducttex",
                 MakeTestAssetId(6, 6)},
    };

    std::vector<ProducedAssetInfo> sidecarInfos;
    for (const auto& role : roles) {
        ProducedAssetInfo info;
        info.kind = role.kind;
        info.slot = 0;
        info.outputPath = role.outputPath;
        info.assetId = role.assetId;
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::Material;
        info.slot = 0;
        info.outputPath = "model_0.ductmat";
        info.assetId = materialAssetId;
        for (const auto& role : roles) {
            info.dependencies.push_back({materialAssetId, role.assetId, role.usage});
        }
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }

    auto result = BuildImportManifest(meshAssetId, meshArtifactId, sidecarInfos, outputMeshPath,
                                      manifestPath);
    ASSERT_TRUE(result.IsOk());
    auto manifest = std::move(result).Unwrap();

    EXPECT_TRUE(manifest.dependencies.size() == roles.size());
    for (const auto& role : roles) {
        bool found = false;
        for (const auto& dependency : manifest.dependencies) {
            if (dependency.fromAssetId == materialAssetId && dependency.toAssetId == role.assetId) {
                EXPECT_TRUE(dependency.usage == role.usage);
                found = true;
                break;
            }
        }
        EXPECT_TRUE(found);
    }
}

// BU6: Validation errors propagate
TEST(ImportManifestBuild, ValidationErrorsPropagate) {
    auto meshAssetId = MakeTestAssetId(1, 1);
    auto meshArtifactId = MakeTestArtifactId(meshAssetId.hi, meshAssetId.lo + 100);
    auto texAssetId = MakeTestAssetId(2, 2);

    std::filesystem::path outputMeshPath = "model.ductmesh";
    std::filesystem::path manifestPath = "model.ductmanifest";

    // Pass an unsupported kind in ProducedAssetInfo
    std::vector<ProducedAssetInfo> sidecarInfos;
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::Unknown; // Unsupported
        info.slot = 0;
        info.outputPath = "model_0.ductaudio";
        info.assetId = texAssetId;
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }

    auto result = BuildImportManifest(meshAssetId, meshArtifactId, sidecarInfos, outputMeshPath,
                                      manifestPath);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}
