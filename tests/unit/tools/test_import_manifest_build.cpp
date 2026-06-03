#include "tools/asset_importer/material_asset_output.h"

#include "engine/resource/asset_manifest.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <cassert>
#include <cstdint>
#include <filesystem>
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
static void TestSiblingOutputs() {
    auto meshAssetId = MakeTestAssetId(1, 1);
    auto meshArtifactId = MakeTestArtifactId(meshAssetId.hi, meshAssetId.lo + 100);
    auto texAssetId = MakeTestAssetId(2, 2);
    auto matAssetId = MakeTestAssetId(3, 3);

    std::filesystem::path outputMeshPath = "model.ductmesh";
    std::filesystem::path manifestPath = "model.ductmanifest";

    std::vector<ProducedAssetInfo> sidecarInfos;
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::AlbedoTexture;
        info.slot = 0;
        info.outputPath = "model_0.ducttexture";
        info.assetId = texAssetId;
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::Material;
        info.slot = 0;
        info.outputPath = "model_0.ductmaterial";
        info.assetId = matAssetId;
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }

    auto result = BuildImportManifest(meshAssetId, meshArtifactId, sidecarInfos, outputMeshPath, manifestPath);
    assert(result.IsOk());
    auto manifest = std::move(result).Unwrap();

    assert(manifest.assets.size() == 3);
    // Mesh path should be "model.ductmesh"
    assert(manifest.assets[0].path == "model.ductmesh");
    assert(manifest.assets[0].kind == duct::resource::ManifestAssetKind::Mesh);
    assert(manifest.assets[0].slot == 0);
    // Texture path
    assert(manifest.assets[1].path == "model_0.ducttexture");
    assert(manifest.assets[1].kind == duct::resource::ManifestAssetKind::AlbedoTexture);
    // Material path
    assert(manifest.assets[2].path == "model_0.ductmaterial");
    assert(manifest.assets[2].kind == duct::resource::ManifestAssetKind::Material);

    assert(manifest.rootMeshAssetId == meshAssetId);
    assert(manifest.manifestVersion == 3);
}

// BU2: Subdirectory paths stay manifest-relative
static void TestSubdirectoryPaths() {
    auto meshAssetId = MakeTestAssetId(1, 1);
    auto meshArtifactId = MakeTestArtifactId(meshAssetId.hi, meshAssetId.lo + 100);
    auto texAssetId = MakeTestAssetId(2, 2);

    std::filesystem::path outputMeshPath = "outdir/model.ductmesh";
    std::filesystem::path manifestPath = "outdir/model.ductmanifest";

    std::vector<ProducedAssetInfo> sidecarInfos;
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::AlbedoTexture;
        info.slot = 0;
        info.outputPath = "outdir/textures/model_0.ducttexture";
        info.assetId = texAssetId;
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }

    auto result = BuildImportManifest(meshAssetId, meshArtifactId, sidecarInfos, outputMeshPath, manifestPath);
    assert(result.IsOk());
    auto manifest = std::move(result).Unwrap();

    assert(manifest.assets.size() == 2);
    assert(manifest.assets[0].path == "model.ductmesh");
    assert(manifest.assets[1].path == "textures/model_0.ducttexture");
}

// BU3: Escaping paths rejected
static void TestEscapingPathsRejected() {
    auto meshAssetId = MakeTestAssetId(1, 1);
    auto meshArtifactId = MakeTestArtifactId(meshAssetId.hi, meshAssetId.lo + 100);
    auto texAssetId = MakeTestAssetId(2, 2);

    std::filesystem::path outputMeshPath = "outdir/model.ductmesh";
    std::filesystem::path manifestPath = "outdir/model.ductmanifest";

    std::vector<ProducedAssetInfo> sidecarInfos;
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::AlbedoTexture;
        info.slot = 0;
        info.outputPath = "outside/model_0.ducttexture"; // Outside manifest dir
        info.assetId = texAssetId;
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }

    auto result = BuildImportManifest(meshAssetId, meshArtifactId, sidecarInfos, outputMeshPath, manifestPath);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidPath);
}

// BU4: Slots propagated to entries
static void TestSlotsPropagated() {
    auto meshAssetId = MakeTestAssetId(1, 1);
    auto meshArtifactId = MakeTestArtifactId(meshAssetId.hi, meshAssetId.lo + 100);
    auto texAssetId = MakeTestAssetId(2, 2);
    auto matAssetId = MakeTestAssetId(3, 3);

    std::filesystem::path outputMeshPath = "model.ductmesh";
    std::filesystem::path manifestPath = "model.ductmanifest";

    std::vector<ProducedAssetInfo> sidecarInfos;
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::AlbedoTexture;
        info.slot = 2; // Non-default slot
        info.outputPath = "model_2.ducttexture";
        info.assetId = texAssetId;
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::Material;
        info.slot = 2;
        info.outputPath = "model_2.ductmaterial";
        info.assetId = matAssetId;
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }

    auto result = BuildImportManifest(meshAssetId, meshArtifactId, sidecarInfos, outputMeshPath, manifestPath);
    assert(result.IsOk());
    auto manifest = std::move(result).Unwrap();

    assert(manifest.assets[1].slot == 2);
    assert(manifest.assets[2].slot == 2);
}

// BU5: Dependencies assembled by matching slots
static void TestDepsBySlot() {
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
        info.kind = duct::resource::ManifestAssetKind::AlbedoTexture;
        info.slot = 0;
        info.outputPath = "model_0.ducttexture";
        info.assetId = tex0AssetId;
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::Material;
        info.slot = 0;
        info.outputPath = "model_0.ductmaterial";
        info.assetId = mat0AssetId;
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::AlbedoTexture;
        info.slot = 1;
        info.outputPath = "model_1.ducttexture";
        info.assetId = tex1AssetId;
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }
    {
        ProducedAssetInfo info;
        info.kind = duct::resource::ManifestAssetKind::Material;
        info.slot = 1;
        info.outputPath = "model_1.ductmaterial";
        info.assetId = mat1AssetId;
        info.artifactId = MakeTestArtifactId(info.assetId.hi, info.assetId.lo + 100);
        sidecarInfos.push_back(info);
    }

    auto result = BuildImportManifest(meshAssetId, meshArtifactId, sidecarInfos, outputMeshPath, manifestPath);
    assert(result.IsOk());
    auto manifest = std::move(result).Unwrap();

    assert(manifest.dependencies.size() == 2);

    // Dep 0: material slot 0 -> texture slot 0
    assert(manifest.dependencies[0].fromAssetId == mat0AssetId);
    assert(manifest.dependencies[0].toAssetId == tex0AssetId);
    assert(manifest.dependencies[0].usage == duct::resource::ManifestDependencyUsage::Albedo);

    // Dep 1: material slot 1 -> texture slot 1
    assert(manifest.dependencies[1].fromAssetId == mat1AssetId);
    assert(manifest.dependencies[1].toAssetId == tex1AssetId);
    assert(manifest.dependencies[1].usage == duct::resource::ManifestDependencyUsage::Albedo);
}

// BU6: Validation errors propagate
static void TestValidationErrorsPropagate() {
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

    auto result = BuildImportManifest(meshAssetId, meshArtifactId, sidecarInfos, outputMeshPath, manifestPath);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

int main() {
    TestSiblingOutputs();
    TestSubdirectoryPaths();
    TestEscapingPathsRejected();
    TestSlotsPropagated();
    TestDepsBySlot();
    TestValidationErrorsPropagate();
    return 0;
}
