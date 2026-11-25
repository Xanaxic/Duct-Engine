#include "engine/core/config/project_config.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/identity/project_id.h"
#include "engine/core/io/atomic_file.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_database/project_asset_catalog.h"
#include "tools/asset_database/project_asset_trash.h"
#include "tools/asset_database/project_asset_write_session.h"
#include "tools/asset_importer/gltf_mesh_import.h"
#include "tools/asset_importer/project_asset_files.h"
#include "tools/asset_importer/project_asset_import.h"
#include "tools/asset_importer/source_package.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <gtest/gtest.h>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
using namespace duct;
using namespace duct::asset_importer;

auto ReadBytes(const std::filesystem::path& path) -> std::string {
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

auto CountArtifactGroups(const std::filesystem::path& projectRoot) -> std::size_t {
    const auto root = projectRoot / ".duct" / "artifacts";
    if (!std::filesystem::is_directory(root))
        return 0;
    std::size_t count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(root)) {
        if (entry.is_directory())
            ++count;
    }
    return count;
}

auto WriteSolidBmp(const std::filesystem::path& path, unsigned char red, unsigned char green,
                   unsigned char blue) -> bool {
    const int rowPadded = 4;
    std::vector<std::byte> bmp(14 + 40 + rowPadded);
    bmp[0] = std::byte{'B'};
    bmp[1] = std::byte{'M'};
    const auto put32 = [&](std::size_t offset, std::uint32_t value) {
        bmp[offset] = std::byte{static_cast<unsigned char>(value & 0xFFU)};
        bmp[offset + 1] = std::byte{static_cast<unsigned char>((value >> 8U) & 0xFFU)};
        bmp[offset + 2] = std::byte{static_cast<unsigned char>((value >> 16U) & 0xFFU)};
        bmp[offset + 3] = std::byte{static_cast<unsigned char>((value >> 24U) & 0xFFU)};
    };
    put32(2, static_cast<std::uint32_t>(bmp.size()));
    put32(10, 54);
    put32(14, 40);
    put32(18, 1);
    put32(22, 1);
    bmp[26] = std::byte{1};
    bmp[28] = std::byte{24};
    put32(34, static_cast<std::uint32_t>(rowPadded));
    bmp[54] = std::byte{blue};
    bmp[55] = std::byte{green};
    bmp[56] = std::byte{red};
    return io::WriteBinaryFileAtomic(path, bmp).IsOk();
}

class ProjectAssetImportTest : public testing::Test {
  protected:
    void SetUp() override {
        auto created = tests::TempDir::Create("project_asset_import");
        ASSERT_TRUE(created.IsOk());
        directory.emplace(std::move(created).Unwrap());
        WriteSource("Surface");
        std::array<std::byte, 48> bytes{};
        const float one = 1.0f;
        std::memcpy(bytes.data() + 12, &one, sizeof(one));
        std::memcpy(bytes.data() + 32, &one, sizeof(one));
        bytes[40] = std::byte{1};
        bytes[44] = std::byte{2};
        ASSERT_TRUE(
            io::WriteBinaryFileAtomic(directory->Subpath("Content/mesh.bin"), bytes).IsOk());
    }

    void WriteSource(std::string_view material) {
        const std::string json = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
            "nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0}]}],
            "buffers":[{"uri":"mesh.bin","byteLength":48}],
            "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":12}],
            "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,0,1]},
                         {"bufferView":1,"componentType":5125,"count":3,"type":"SCALAR"}],
            "materials":[{"name":")" +
                                 std::string(material) + R"("}]})";
        ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/mesh.gltf"), json).IsOk());
    }

    auto Request() const -> ProjectAssetImportRequest {
        return {directory->Path(), "Content/mesh.gltf", "Generated/mesh.ductmesh",
                std::string(kDefaultImporterProfile), false};
    }
    auto CachedRequest() const -> ProjectAssetImportRequest {
        auto request = Request();
        request.useArtifactCache = true;
        return request;
    }
    void WriteTexturedSource(std::string_view material, unsigned char red, unsigned char green,
                             unsigned char blue) {
        const std::string json = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
            "nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0}]}],
            "buffers":[{"uri":"mesh.bin","byteLength":48}],
            "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":12}],
            "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,0,1]},
                         {"bufferView":1,"componentType":5125,"count":3,"type":"SCALAR"}],
            "materials":[{"name":")" +
                                 std::string(material) +
                                 R"(","pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}],
            "textures":[{"source":0}],"images":[{"uri":"albedo.bmp"}]})";
        ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/mesh.gltf"), json).IsOk());
        ASSERT_TRUE(WriteSolidBmp(directory->Subpath("Content/albedo.bmp"), red, green, blue));
    }
    void WriteBinarySource() {
        auto json = ReadBytes(directory->Subpath("Content/mesh.gltf"));
        constexpr std::string_view kBufferUri = "\"uri\":\"mesh.bin\",";
        const auto uri = json.find(kBufferUri);
        ASSERT_NE(uri, std::string::npos);
        json.erase(uri, kBufferUri.size());
        while (json.size() % 4 != 0)
            json.push_back(' ');
        const auto binary = ReadBytes(directory->Subpath("Content/mesh.bin"));
        std::vector<std::byte> bytes;
        const auto append32 = [&](std::uint32_t value) {
            for (unsigned shift = 0; shift < 32; shift += 8)
                bytes.push_back(std::byte{static_cast<unsigned char>(value >> shift)});
        };
        append32(0x46546c67U);
        append32(2);
        append32(static_cast<std::uint32_t>(28 + json.size() + binary.size()));
        append32(static_cast<std::uint32_t>(json.size()));
        append32(0x4e4f534aU);
        const auto jsonBytes = std::as_bytes(std::span(json.data(), json.size()));
        bytes.insert(bytes.end(), jsonBytes.begin(), jsonBytes.end());
        append32(static_cast<std::uint32_t>(binary.size()));
        append32(0x004e4942U);
        const auto binaryBytes = std::as_bytes(std::span(binary.data(), binary.size()));
        bytes.insert(bytes.end(), binaryBytes.begin(), binaryBytes.end());
        ASSERT_TRUE(
            io::WriteBinaryFileAtomic(directory->Subpath("Content/mesh.glb"), bytes).IsOk());
    }
    void ExpectPackageInputState(const ProjectAssetImportOutcome& imported,
                                 asset_database::AssetInputState expected) {
        auto catalog = asset_database::QueryAssets(
            {directory->Path(), directory->Subpath("Content")}, cancelled);
        ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
        for (const auto& asset : imported.assets) {
            const auto found =
                std::ranges::find(catalog.Unwrap().assets, std::optional{asset.assetId},
                                  &asset_database::CatalogRecord::assetId);
            ASSERT_NE(found, catalog.Unwrap().assets.end()) << core::FormatGuid(asset.assetId);
            EXPECT_EQ(found->artifactState, asset_database::AssetArtifactState::Recorded);
            EXPECT_EQ(found->inputState, expected)
                << found->sourcePath << ":" << found->subassetKey << " " << found->diagnostic;
        }
    }
    const std::atomic_bool cancelled = false;
    std::optional<tests::TempDir> directory;
};

TEST_F(ProjectAssetImportTest, ExternalBufferMutationInvalidatesCapturedPackage) {
    auto package = CaptureSourcePackage(directory->Subpath("Content/mesh.gltf"),
                                        directory->Subpath("staging"), cancelled);
    ASSERT_TRUE(package.IsOk()) << package.GetError().Message();
    ASSERT_EQ(package.Unwrap().files.size(), 2U);
    const auto hash = package.Unwrap().contentHash;
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/mesh.bin"), "changed").IsOk());
    EXPECT_TRUE(ValidateSourcePackage(package.Unwrap(), cancelled).IsErr());
    auto capturedAgain = CaptureSourcePackage(directory->Subpath("Content/mesh.gltf"),
                                              directory->Subpath("staging-again"), cancelled);
    ASSERT_TRUE(capturedAgain.IsOk());
    EXPECT_NE(hash, capturedAgain.Unwrap().contentHash);
}

TEST_F(ProjectAssetImportTest, StreamedPackageRetainsEveryLegacyFingerprint) {
    const std::string root =
        R"({"asset":{"version":"2.0"},"buffers":[{"uri":"z.bin"},{"uri":"a.bin"}]})";
    const std::string a(3 * 1024 * 1024 + 5, 'a');
    const std::string z(2 * 1024 * 1024 + 7, 'z');
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/source.gltf"), root).IsOk());
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/a.bin"), a).IsOk());
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/z.bin"), z).IsOk());
    const auto hash = [](const std::string& bytes) {
        return core::Sha256(std::as_bytes(std::span{bytes.data(), bytes.size()}));
    };
    const auto named = [&](std::string_view locator, const std::string& bytes) {
        return std::to_string(locator.size()) + ":" + std::string(locator) + ":" +
               core::FormatSha256Hex(hash(bytes)) + "\n";
    };
    const auto captured = CaptureSourcePackage(directory->Subpath("Content/source.gltf"),
                                               directory->Subpath("captured"), cancelled);
    ASSERT_TRUE(captured.IsOk()) << FormatError(captured.GetError());
    const auto& package = captured.Unwrap();
    ASSERT_EQ(package.files.size(), 3U);
    EXPECT_EQ(package.contentHash, hash("duct.gltf-source-package.v1\n" + named("", root) +
                                        named("a.bin", a) + named("z.bin", z)));
    EXPECT_EQ(package.files[1].relativePath, "a.bin");
    EXPECT_EQ(package.files[1].size, a.size());
    EXPECT_EQ(package.files[1].digest, hash(a));
    EXPECT_EQ(ReadBytes(package.StagedPath(package.files[2])), z);
    ASSERT_TRUE(ValidateSourcePackage(package, cancelled).IsOk());
    const auto aPath = directory->Subpath("Content/a.bin");
    const auto timestamp = std::filesystem::last_write_time(aPath);
    auto mutated = a;
    mutated.back() = 'b';
    ASSERT_TRUE(io::WriteTextFileAtomic(aPath, mutated).IsOk());
    std::filesystem::last_write_time(aPath, timestamp);
    const auto validation = ValidateSourcePackage(package, cancelled);
    ASSERT_TRUE(validation.IsErr());
    EXPECT_EQ(validation.GetError().Code(), ErrorCode::InvalidData);
}

TEST_F(ProjectAssetImportTest, CaptureRejectsEscapingUriAndCancelledWork) {
    const auto input = directory->Subpath("Content/source.gltf");
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("escaped.bin"), "outside").IsOk());
    ASSERT_TRUE(io::WriteTextFileAtomic(
                    input, R"({"asset":{"version":"2.0"},"buffers":[{"uri":"../escaped.bin"}]})")
                    .IsOk());
    const auto invalid = CaptureSourcePackage(input, directory->Subpath("captured"), cancelled);
    ASSERT_TRUE(invalid.IsErr());
    EXPECT_EQ(invalid.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(invalid.GetError().Message().find("Path traversal"), std::string::npos);
    ASSERT_FALSE(std::filesystem::exists(directory->Subpath("captured/escaped.bin")));
    const std::atomic_bool stopped = true;
    const auto cancelledCapture =
        CaptureSourcePackage(input, directory->Subpath("cancelled"), stopped);
    ASSERT_TRUE(cancelledCapture.IsErr());
    EXPECT_EQ(cancelledCapture.GetError().Code(), ErrorCode::OperationCancelled);
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("cancelled")));
}

TEST_F(ProjectAssetImportTest, NoLightmapUvKeepsAssetIdentityButSelectsDifferentArtifact) {
    const auto first = ImportProjectAsset(CachedRequest(), cancelled);
    ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
    EXPECT_GT(first.Unwrap().imported.lightmapUvSeconds, 0);
    auto request = CachedRequest();
    request.generateLightmapUvs = false;
    const auto skipped = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(skipped.IsOk()) << FormatError(skipped.GetError());
    const auto& after = skipped.Unwrap();
    EXPECT_EQ(after.imported.lightmapUvSeconds, 0);
    for (const auto& vertex : after.imported.mesh.GetVertices())
        EXPECT_EQ(vertex.texCoord1, math::float2{});
    EXPECT_EQ(after.assets.front().assetId, first.Unwrap().assets.front().assetId);
    EXPECT_NE(after.assets.front().artifactId, first.Unwrap().assets.front().artifactId);
    EXPECT_NE(after.outputPath, first.Unwrap().outputPath);
    EXPECT_NE(BuildImporterProfile("gltf"), BuildImporterProfile("gltf", false));
}

TEST(LightmapAtlasRefinement, BoundedByEdgeAndChartCountIndependently) {
    EXPECT_TRUE(duct::asset_importer::detail::CanRefineLightmapAtlas(8192, 250'000));
    EXPECT_FALSE(duct::asset_importer::detail::CanRefineLightmapAtlas(8193, 1));
    EXPECT_FALSE(duct::asset_importer::detail::CanRefineLightmapAtlas(4096, 250'001));
}

TEST_F(ProjectAssetImportTest, MissingDependencyDoesNotPublishIdentityOrIndex) {
    ASSERT_TRUE(std::filesystem::remove(directory->Subpath("Content/mesh.bin")));
    auto imported = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(imported.IsErr());
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/mesh.gltf.ductmeta")));
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct/assets.json")));
}

TEST_F(ProjectAssetImportTest, CancellationDoesNotPublishSourceMetadata) {
    const std::atomic_bool stop = true;
    auto imported = ImportProjectAsset(Request(), stop);
    ASSERT_TRUE(imported.IsErr());
    EXPECT_EQ(imported.GetError().Code(), ErrorCode::OperationCancelled);
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/mesh.gltf.ductmeta")));
}

TEST_F(ProjectAssetImportTest, ImportPublishesCompletePackageProvenance) {
    auto imported = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    ASSERT_GE(imported.Unwrap().assets.size(), 2U);
    for (const auto& asset : imported.Unwrap().assets)
        EXPECT_TRUE(std::filesystem::exists(asset.outputPath));
    auto metadata = asset_database::LoadSourceMeta(directory->Subpath("Content/mesh.gltf"));
    ASSERT_TRUE(metadata.IsOk());
    ASSERT_TRUE(metadata.Unwrap().imported.has_value());
    EXPECT_EQ(metadata.Unwrap().assetId, imported.Unwrap().assets.front().assetId);
    EXPECT_EQ(metadata.Unwrap().imported->inputFingerprints.size(), 2U);
    EXPECT_EQ(metadata.Unwrap().imported->materialSlots.size(),
              imported.Unwrap().imported.materialSlots.size());
    EXPECT_TRUE(std::filesystem::exists(imported.Unwrap().manifestPath));
}

TEST_F(ProjectAssetImportTest, TexturedPackagePublishesEveryAssetAsCurrent) {
    WriteTexturedSource("Surface", 32, 64, 96);
    auto imported = ImportProjectAsset(CachedRequest(), cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    ASSERT_TRUE(std::ranges::any_of(imported.Unwrap().assets, [](const auto& asset) {
        return asset.kind == duct::resource::asset_kind_ids::kBaseColorTexture;
    }));
    ExpectPackageInputState(imported.Unwrap(), asset_database::AssetInputState::Current);
}

class ProjectAssetInputChangeTest : public ProjectAssetImportTest,
                                    public testing::WithParamInterface<std::string_view> {};

TEST_P(ProjectAssetInputChangeTest, EveryAssetChangesUntilPackageIsReimported) {
    WriteTexturedSource("Surface", 32, 64, 96);
    auto first = ImportProjectAsset(CachedRequest(), cancelled);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    ExpectPackageInputState(first.Unwrap(), asset_database::AssetInputState::Current);
    if (GetParam() == "albedo.bmp") {
        ASSERT_TRUE(WriteSolidBmp(directory->Subpath("Content/albedo.bmp"), 200, 10, 10));
    } else {
        auto bytes = ReadBytes(directory->Subpath("Content/mesh.bin"));
        const float half = 0.5F;
        std::memcpy(bytes.data() + 12, &half, sizeof(half));
        ASSERT_TRUE(io::WriteBinaryFileAtomic(directory->Subpath("Content/mesh.bin"),
                                              std::as_bytes(std::span(bytes.data(), bytes.size())))
                        .IsOk());
    }
    ExpectPackageInputState(first.Unwrap(), asset_database::AssetInputState::Changed);
    auto rebuilt = ImportProjectAsset(CachedRequest(), cancelled);
    ASSERT_TRUE(rebuilt.IsOk()) << rebuilt.GetError().Message();
    ExpectPackageInputState(rebuilt.Unwrap(), asset_database::AssetInputState::Current);
    ASSERT_EQ(first.Unwrap().assets.size(), rebuilt.Unwrap().assets.size());
    for (std::size_t index = 0; index < first.Unwrap().assets.size(); ++index) {
        EXPECT_EQ(first.Unwrap().assets[index].assetId, rebuilt.Unwrap().assets[index].assetId);
        EXPECT_NE(first.Unwrap().assets[index].artifactId,
                  rebuilt.Unwrap().assets[index].artifactId);
    }
}

INSTANTIATE_TEST_SUITE_P(ExternalInputs, ProjectAssetInputChangeTest,
                         testing::Values(std::string_view{"albedo.bmp"},
                                         std::string_view{"mesh.bin"}),
                         [](const auto& info) {
                             return info.param == "albedo.bmp" ? "Image" : "Buffer";
                         });

TEST_F(ProjectAssetImportTest, BinaryPackageReimportPreservesCurrentIdentities) {
    WriteBinarySource();
    auto package = CaptureSourcePackage(directory->Subpath("Content/mesh.glb"),
                                        directory->Subpath("captured"), cancelled);
    ASSERT_TRUE(package.IsOk()) << package.GetError().Message();
    ASSERT_EQ(package.Unwrap().files.size(), 1U);
    auto request = CachedRequest();
    request.inputPath = "Content/mesh.glb";
    auto first = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    ExpectPackageInputState(first.Unwrap(), asset_database::AssetInputState::Current);
    auto repeated = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(repeated.IsOk()) << repeated.GetError().Message();
    ExpectPackageInputState(repeated.Unwrap(), asset_database::AssetInputState::Current);
    ASSERT_EQ(first.Unwrap().assets.size(), repeated.Unwrap().assets.size());
    for (std::size_t index = 0; index < first.Unwrap().assets.size(); ++index) {
        EXPECT_EQ(first.Unwrap().assets[index].assetId, repeated.Unwrap().assets[index].assetId);
        EXPECT_EQ(first.Unwrap().assets[index].artifactId,
                  repeated.Unwrap().assets[index].artifactId);
    }
}

TEST_F(ProjectAssetImportTest, ReimportPreservesIdentityAndPreviouslyPublishedFiles) {
    auto first = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    const auto previousBytes = ReadBytes(first.Unwrap().outputPath);
    auto request = Request();
    request.useArtifactCache = true;
    auto second = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_NE(first.Unwrap().outputPath, second.Unwrap().outputPath);
    EXPECT_EQ(previousBytes, ReadBytes(first.Unwrap().outputPath));
    ASSERT_EQ(first.Unwrap().assets.size(), second.Unwrap().assets.size());
    for (std::size_t index = 0; index < first.Unwrap().assets.size(); ++index) {
        EXPECT_EQ(first.Unwrap().assets[index].assetId, second.Unwrap().assets[index].assetId);
        EXPECT_EQ(first.Unwrap().assets[index].artifactId,
                  second.Unwrap().assets[index].artifactId);
    }
}

TEST_F(ProjectAssetImportTest, CacheReusesVerifiedOutputsAndRepairsMissingOrCorruptFiles) {
    auto request = CachedRequest();
    auto first = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    const auto output = first.Unwrap().outputPath;
    const auto original = ReadBytes(output);
    const auto modified = std::filesystem::last_write_time(output);
    EXPECT_EQ(CountArtifactGroups(directory->Path()), 1U);
    auto repeated = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(repeated.IsOk()) << repeated.GetError().Message();
    EXPECT_EQ(output, repeated.Unwrap().outputPath);
    EXPECT_EQ(modified, std::filesystem::last_write_time(output));
    EXPECT_EQ(CountArtifactGroups(directory->Path()), 1U);
    ASSERT_TRUE(io::WriteTextFileAtomic(output, "corrupt cache").IsOk());
    ASSERT_TRUE(std::filesystem::remove(first.Unwrap().manifestPath));
    auto repaired = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(repaired.IsOk()) << repaired.GetError().Message();
    EXPECT_EQ(output, repaired.Unwrap().outputPath);
    EXPECT_EQ(original, ReadBytes(output));
    EXPECT_TRUE(std::filesystem::exists(repaired.Unwrap().manifestPath));
    EXPECT_EQ(CountArtifactGroups(directory->Path()), 1U);
    const auto source = directory->Subpath("Content/mesh.gltf");
    ASSERT_TRUE(io::WriteTextFileAtomic(source, ReadBytes(source) + "\n").IsOk());
    auto changed = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(changed.IsOk()) << changed.GetError().Message();
    EXPECT_NE(output, changed.Unwrap().outputPath);
    EXPECT_EQ(first.Unwrap().assets.front().assetId, changed.Unwrap().assets.front().assetId);
    EXPECT_NE(first.Unwrap().assets.front().artifactId, changed.Unwrap().assets.front().artifactId);
    EXPECT_EQ(original, ReadBytes(output));
    EXPECT_EQ(CountArtifactGroups(directory->Path()), 2U);
}

TEST_F(ProjectAssetImportTest, ExternalBufferChangeProducesNewArtifactGroup) {
    auto request = CachedRequest();
    auto first = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    const auto output = first.Unwrap().outputPath;
    const auto original = ReadBytes(output);
    const auto firstArtifact = first.Unwrap().assets.front().artifactId;
    std::array<std::byte, 48> mutated{};
    const float one = 1.0f;
    const float half = 0.5f;
    std::memcpy(mutated.data() + 12, &half, sizeof(half));
    std::memcpy(mutated.data() + 32, &one, sizeof(one));
    mutated[40] = std::byte{1};
    mutated[44] = std::byte{2};
    ASSERT_TRUE(io::WriteBinaryFileAtomic(directory->Subpath("Content/mesh.bin"), mutated).IsOk());
    auto changed = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(changed.IsOk()) << changed.GetError().Message();
    EXPECT_NE(output, changed.Unwrap().outputPath);
    EXPECT_NE(firstArtifact, changed.Unwrap().assets.front().artifactId);
    EXPECT_EQ(first.Unwrap().assets.front().assetId, changed.Unwrap().assets.front().assetId);
    EXPECT_EQ(original, ReadBytes(output));
    EXPECT_EQ(CountArtifactGroups(directory->Path()), 2U);
}

TEST_F(ProjectAssetImportTest, ExternalTextureChangeProducesNewArtifactGroup) {
    WriteTexturedSource("Surface", 32, 64, 96);
    auto request = CachedRequest();
    auto first = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    const auto output = first.Unwrap().outputPath;
    const auto original = ReadBytes(output);
    const auto firstArtifact = first.Unwrap().assets.front().artifactId;
    EXPECT_EQ(CountArtifactGroups(directory->Path()), 1U);
    ASSERT_TRUE(WriteSolidBmp(directory->Subpath("Content/albedo.bmp"), 200, 10, 10));
    auto changed = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(changed.IsOk()) << changed.GetError().Message();
    EXPECT_NE(output, changed.Unwrap().outputPath);
    EXPECT_NE(firstArtifact, changed.Unwrap().assets.front().artifactId);
    EXPECT_EQ(first.Unwrap().assets.front().assetId, changed.Unwrap().assets.front().assetId);
    EXPECT_EQ(original, ReadBytes(output));
    EXPECT_EQ(CountArtifactGroups(directory->Path()), 2U);
}

TEST_F(ProjectAssetImportTest, ImporterProfileChangeProducesNewArtifactGroup) {
    auto request = CachedRequest();
    auto first = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    const auto output = first.Unwrap().outputPath;
    request.importerProfile = "gltf-custom-v1";
    auto changed = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(changed.IsOk()) << changed.GetError().Message();
    EXPECT_NE(output, changed.Unwrap().outputPath);
    EXPECT_NE(first.Unwrap().assets.front().artifactId, changed.Unwrap().assets.front().artifactId);
    EXPECT_TRUE(std::filesystem::exists(output));
    EXPECT_EQ(CountArtifactGroups(directory->Path()), 2U);
}

TEST_F(ProjectAssetImportTest, ChangedMaterialIdentityRequiresRemapAndPreservesLastPublication) {
    auto first = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    const auto metadataBefore = ReadBytes(directory->Subpath("Content/mesh.gltf.ductmeta"));
    const auto indexBefore = ReadBytes(directory->Subpath(".duct/assets.json"));
    WriteSource("Replacement");
    auto request = Request();
    request.useArtifactCache = true;
    auto second = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(second.IsErr());
    EXPECT_NE(second.GetError().Message().find("NeedsRemap"), std::string_view::npos);
    EXPECT_EQ(metadataBefore, ReadBytes(directory->Subpath("Content/mesh.gltf.ductmeta")));
    EXPECT_EQ(indexBefore, ReadBytes(directory->Subpath(".duct/assets.json")));
}

TEST_F(ProjectAssetImportTest, MaterialValueChangeKeepsIdentityAndChangesArtifact) {
    auto first = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    const auto sourcePath = directory->Subpath("Content/mesh.gltf");
    auto source = ReadBytes(sourcePath);
    const auto name = source.find(R"("name":"Surface")");
    ASSERT_NE(name, std::string::npos);
    source.replace(name, std::string_view(R"("name":"Surface")").size(),
                   R"("name":"Surface","pbrMetallicRoughness":{"roughnessFactor":0.25})");
    ASSERT_TRUE(io::WriteTextFileAtomic(sourcePath, source).IsOk());
    auto request = Request();
    request.useArtifactCache = true;
    auto second = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_EQ(first.Unwrap().assets.front().assetId, second.Unwrap().assets.front().assetId);
    EXPECT_NE(first.Unwrap().assets.front().artifactId, second.Unwrap().assets.front().artifactId);
}

TEST_F(ProjectAssetImportTest, OutputConflictDoesNotPublishPreparedSourceIdentity) {
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Generated/mesh.ductmesh"), "retain").IsOk());
    auto imported = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(imported.IsErr());
    EXPECT_EQ(ReadBytes(directory->Subpath("Generated/mesh.ductmesh")), "retain");
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/mesh.gltf.ductmeta")));
}

TEST_F(ProjectAssetImportTest, CopyPackagePreservesSourceAndSubassetIdentities) {
    auto first = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    auto target = tests::TempDir::Create("asset_copy_destination");
    ASSERT_TRUE(target.IsOk());
    ProjectAssetImportRequest request;
    request.projectRoot = target.Unwrap().Path();
    request.inputPath = directory->Subpath("Content/mesh.gltf");
    request.outputPath = "mesh.ductmesh";
    request.useArtifactCache = true;
    request.destinationSourcePath = "Content/Imported/mesh.gltf";
    auto copied = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(copied.IsOk()) << copied.GetError().Message();
    ASSERT_EQ(first.Unwrap().assets.size(), copied.Unwrap().assets.size());
    for (std::size_t index = 0; index < first.Unwrap().assets.size(); ++index)
        EXPECT_EQ(first.Unwrap().assets[index].assetId, copied.Unwrap().assets[index].assetId);
    EXPECT_EQ(ReadBytes(directory->Subpath("Content/mesh.bin")),
              ReadBytes(target.Unwrap().Subpath("Content/Imported/mesh/mesh.bin")));
    EXPECT_TRUE(
        std::filesystem::exists(target.Unwrap().Subpath("Content/Imported/mesh/mesh.gltf")));
    EXPECT_FALSE(std::filesystem::exists(target.Unwrap().Subpath("Content/Imported/mesh.gltf")));
    auto metadata =
        asset_database::LoadSourceMeta(target.Unwrap().Subpath("Content/Imported/mesh/mesh.gltf"));
    ASSERT_TRUE(metadata.IsOk()) << metadata.GetError().Message();
    EXPECT_EQ(metadata.Unwrap().attachedFiles, std::vector<std::string>{"mesh.bin"});
}

TEST_F(ProjectAssetImportTest, DependencyDestinationConflictPreservesTheCompleteProject) {
    auto target = tests::TempDir::Create("asset_copy_conflict");
    ASSERT_TRUE(target.IsOk());
    ASSERT_TRUE(
        io::WriteTextFileAtomic(target.Unwrap().Subpath("Content/mesh/mesh.bin"), "retain").IsOk());
    auto request = Request();
    request.projectRoot = target.Unwrap().Path();
    request.inputPath = directory->Subpath("Content/mesh.gltf");
    request.destinationSourcePath = "Content/mesh.gltf";
    auto copied = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(copied.IsErr());
    EXPECT_FALSE(std::filesystem::exists(target.Unwrap().Subpath("Content/mesh.gltf")));
    EXPECT_FALSE(std::filesystem::exists(target.Unwrap().Subpath("Content/mesh.gltf.ductmeta")));
    EXPECT_FALSE(std::filesystem::exists(target.Unwrap().Subpath(".duct/assets.json")));
    EXPECT_EQ(ReadBytes(target.Unwrap().Subpath("Content/mesh/mesh.bin")), "retain");
}
TEST_F(ProjectAssetImportTest, ExternalPackageRejectsAnExistingEmptyDirectory) {
    auto target = tests::TempDir::Create("asset_copy_empty_directory");
    ASSERT_TRUE(target.IsOk());
    ASSERT_TRUE(std::filesystem::create_directories(target.Unwrap().Subpath("Content/mesh")));
    auto request = Request();
    request.projectRoot = target.Unwrap().Path();
    request.inputPath = directory->Subpath("Content/mesh.gltf");
    request.destinationSourcePath = "Content/mesh.gltf";
    auto result = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::AlreadyExists);
    EXPECT_TRUE(std::filesystem::is_empty(target.Unwrap().Subpath("Content/mesh")));
    EXPECT_FALSE(std::filesystem::exists(target.Unwrap().Subpath("Content/mesh1")));
    EXPECT_FALSE(std::filesystem::exists(target.Unwrap().Subpath(".duct/assets.json")));
}

TEST_F(ProjectAssetImportTest, AttachedInputsFollowTrashRestoreAndCanBeReimported) {
    WriteTexturedSource("Surface", 16, 32, 64);
    auto imported = ImportProjectAsset(CachedRequest(), cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    auto metadata = asset_database::LoadSourceMeta(directory->Subpath("Content/mesh.gltf"));
    ASSERT_TRUE(metadata.IsOk()) << metadata.GetError().Message();
    const auto id = metadata.Unwrap().assetId;
    const auto buffer = ReadBytes(directory->Subpath("Content/mesh.bin"));
    const auto image = ReadBytes(directory->Subpath("Content/albedo.bmp"));
    std::vector<std::filesystem::path> removed;
    auto check = [&](std::span<const core::AssetId> identities,
                     std::span<const std::filesystem::path> deletion) {
        EXPECT_NE(std::ranges::find(identities, id), identities.end());
        removed.assign(deletion.begin(), deletion.end());
        return Result<void>::Ok();
    };
    auto trashed = TrashProjectAsset({directory->Path(), "Content", "Content/mesh.gltf", {}, id},
                                     check, cancelled);
    ASSERT_TRUE(trashed.IsOk()) << trashed.GetError().Message();
    for (const auto* name : {"mesh.gltf", "mesh.bin", "albedo.bmp"}) {
        const auto path = directory->Subpath("Content") / name;
        EXPECT_FALSE(std::filesystem::exists(path)) << path;
        EXPECT_NE(std::ranges::find(removed, path), removed.end()) << path;
    }
    auto restored = RestoreProjectAsset(directory->Path(), "Content", id, cancelled);
    ASSERT_TRUE(restored.IsOk()) << restored.GetError().Message();
    EXPECT_EQ(ReadBytes(directory->Subpath("Content/mesh.bin")), buffer);
    EXPECT_EQ(ReadBytes(directory->Subpath("Content/albedo.bmp")), image);
    auto live = asset_database::LoadSourceMeta(directory->Subpath("Content/mesh.gltf"));
    ASSERT_TRUE(live.IsOk()) << live.GetError().Message();
    EXPECT_EQ(live.Unwrap().assetId, id);
    EXPECT_EQ(live.Unwrap().attachedFiles, metadata.Unwrap().attachedFiles);
    auto reimported = ImportProjectAsset(CachedRequest(), cancelled);
    ASSERT_TRUE(reimported.IsOk()) << reimported.GetError().Message();
}

TEST_F(ProjectAssetImportTest, ReimportRejectsReplacedSourceIdentity) {
    auto imported = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(imported.IsOk());
    const auto before = ReadBytes(directory->Subpath(".duct/assets.json"));
    auto request = Request();
    request.useArtifactCache = true;
    request.expectedSourceId = core::GenerateAssetIdV4();
    auto reimported = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(reimported.IsErr());
    EXPECT_EQ(reimported.GetError().Code(), ErrorCode::InvalidState);
    EXPECT_EQ(ReadBytes(directory->Subpath(".duct/assets.json")), before);
}

TEST_F(ProjectAssetImportTest, ReimportDoesNotRecreateMissingSourceIdentity) {
    auto request = Request();
    request.expectedSourceId = core::GenerateAssetIdV4();
    auto reimported = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(reimported.IsErr());
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/mesh.gltf.ductmeta")));
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct/assets.json")));
}
TEST_F(ProjectAssetImportTest, MovePreservesIdentityArtifactsAndRelativeInputs) {
    auto imported = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(imported.IsOk());
    auto before = asset_database::LoadSourceMeta(directory->Subpath("Content/mesh.gltf"));
    ASSERT_TRUE(before.IsOk());
    const auto oldOutput = imported.Unwrap().outputPath;
    auto moved = MoveProjectAsset({directory->Path(), "Content", "Content/mesh.gltf",
                                   "Content/Models/renamed.gltf", before.Unwrap().assetId},
                                  cancelled);
    ASSERT_TRUE(moved.IsOk()) << moved.GetError().Message();
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/mesh.gltf")));
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/mesh.gltf.ductmeta")));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Models/mesh.bin")));
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/mesh.bin")));
    EXPECT_TRUE(std::filesystem::exists(oldOutput));
    auto after = asset_database::LoadSourceMeta(directory->Subpath("Content/Models/renamed.gltf"));
    ASSERT_TRUE(after.IsOk());
    EXPECT_EQ(after.Unwrap().assetId, before.Unwrap().assetId);
    EXPECT_EQ(after.Unwrap().subassets, before.Unwrap().subassets);
    ASSERT_TRUE(after.Unwrap().imported);
    EXPECT_TRUE(after.Unwrap().imported->inputFingerprints.contains("renamed.gltf"));
    auto database = asset_database::LoadOrCreateDatabase(directory->Path());
    ASSERT_TRUE(database.IsOk());
    for (const auto& entry : database.Unwrap().GetEntries())
        EXPECT_EQ(entry.sourcePath, "Content/Models/renamed.gltf");
    auto request = Request();
    request.inputPath = "Content/Models/renamed.gltf";
    request.useArtifactCache = true;
    auto reimported = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(reimported.IsOk()) << reimported.GetError().Message();
}

TEST_F(ProjectAssetImportTest, MoveCollisionPreservesSourceAndIndex) {
    auto imported = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(imported.IsOk());
    auto meta = asset_database::LoadSourceMeta(directory->Subpath("Content/mesh.gltf"));
    ASSERT_TRUE(meta.IsOk());
    const auto before = ReadBytes(directory->Subpath(".duct/assets.json"));
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Models/mesh.bin"), "retain").IsOk());
    auto moved = MoveProjectAsset({directory->Path(), "Content", "Content/mesh.gltf",
                                   "Content/Models/mesh.gltf", meta.Unwrap().assetId},
                                  cancelled);
    ASSERT_TRUE(moved.IsErr());
    EXPECT_EQ(moved.GetError().Code(), ErrorCode::AlreadyExists);
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/mesh.gltf")));
    EXPECT_EQ(ReadBytes(directory->Subpath(".duct/assets.json")), before);
    EXPECT_EQ(ReadBytes(directory->Subpath("Content/Models/mesh.bin")), "retain");
}

#if defined(_WIN32)
TEST_F(ProjectAssetImportTest, CaseOnlyRenamePreservesSourceAndSubassetIdentities) {
    auto imported = ImportProjectAsset(Request(), cancelled);
    ASSERT_TRUE(imported.IsOk());
    auto before = asset_database::LoadSourceMeta(directory->Subpath("Content/mesh.gltf"));
    ASSERT_TRUE(before.IsOk());
    auto moved = MoveProjectAsset({directory->Path(), "Content", "Content/mesh.gltf",
                                   "Content/Mesh.gltf", before.Unwrap().assetId},
                                  cancelled);
    ASSERT_TRUE(moved.IsOk()) << moved.GetError().Message();
    EXPECT_TRUE(moved.Unwrap().cleanupDiagnostic.empty());
    auto after = asset_database::LoadSourceMeta(directory->Subpath("Content/Mesh.gltf"));
    ASSERT_TRUE(after.IsOk());
    EXPECT_EQ(after.Unwrap().assetId, before.Unwrap().assetId);
    EXPECT_EQ(after.Unwrap().subassets, before.Unwrap().subassets);
    bool requestedSpelling = false;
    for (const auto& entry : std::filesystem::directory_iterator(directory->Subpath("Content")))
        if (entry.path().filename().string() == "Mesh.gltf")
            requestedSpelling = true;
    EXPECT_TRUE(requestedSpelling);
}
#endif

TEST_F(ProjectAssetImportTest, RenameFolderPreservesIdentityAndUpdatesLocators) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Meshes")));
    std::filesystem::rename(directory->Subpath("Content/mesh.gltf"),
                            directory->Subpath("Content/Meshes/mesh.gltf"));
    std::filesystem::rename(directory->Subpath("Content/mesh.bin"),
                            directory->Subpath("Content/Meshes/mesh.bin"));
    auto request = Request();
    request.inputPath = "Content/Meshes/mesh.gltf";
    auto imported = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    auto before = asset_database::LoadSourceMeta(directory->Subpath("Content/Meshes/mesh.gltf"));
    ASSERT_TRUE(before.IsOk());
    auto renamed =
        RenameProjectFolder({directory->Path(), "Content", "Content/Meshes", "Models"}, cancelled);
    ASSERT_TRUE(renamed.IsOk()) << renamed.GetError().Message();
    EXPECT_TRUE(renamed.Unwrap().cleanupDiagnostic.empty());
    EXPECT_EQ(renamed.Unwrap().unregisteredFileCount, 1U);
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Meshes")));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Models/mesh.gltf")));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Models/mesh.bin")));
    auto after = asset_database::LoadSourceMeta(directory->Subpath("Content/Models/mesh.gltf"));
    ASSERT_TRUE(after.IsOk());
    EXPECT_EQ(after.Unwrap().assetId, before.Unwrap().assetId);
    EXPECT_EQ(after.Unwrap().subassets, before.Unwrap().subassets);
    auto database = asset_database::LoadOrCreateDatabase(directory->Path());
    ASSERT_TRUE(database.IsOk());
    for (const auto& entry : database.Unwrap().GetEntries())
        EXPECT_EQ(entry.sourcePath, "Content/Models/mesh.gltf");
}

TEST_F(ProjectAssetImportTest, RenameFolderCollisionPreservesSourceAndIndex) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Meshes")));
    std::filesystem::rename(directory->Subpath("Content/mesh.gltf"),
                            directory->Subpath("Content/Meshes/mesh.gltf"));
    std::filesystem::rename(directory->Subpath("Content/mesh.bin"),
                            directory->Subpath("Content/Meshes/mesh.bin"));
    auto request = Request();
    request.inputPath = "Content/Meshes/mesh.gltf";
    auto imported = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    const auto before = ReadBytes(directory->Subpath(".duct/assets.json"));
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Models")));
    auto renamed =
        RenameProjectFolder({directory->Path(), "Content", "Content/Meshes", "Models"}, cancelled);
    ASSERT_TRUE(renamed.IsErr());
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Meshes/mesh.gltf")));
    EXPECT_EQ(ReadBytes(directory->Subpath(".duct/assets.json")), before);
    EXPECT_TRUE(std::filesystem::is_empty(directory->Subpath("Content/Models")));
}

TEST_F(ProjectAssetImportTest, RenameFolderRejectsContentRootIllegalNameAndEmptyName) {
    EXPECT_TRUE(RenameProjectFolder({directory->Path(), "Content", "Content", "Models"}, cancelled)
                    .IsErr());
    EXPECT_TRUE(
        RenameProjectFolder({directory->Path(), "Content", "Content/Meshes", ".."}, cancelled)
            .IsErr());
    EXPECT_TRUE(
        RenameProjectFolder({directory->Path(), "Content", "Content/Meshes", "a/b"}, cancelled)
            .IsErr());
    EXPECT_TRUE(
        RenameProjectFolder({directory->Path(), "Content", "", "Models"}, cancelled).IsErr());
}

TEST_F(ProjectAssetImportTest, RenameFolderPublishesEmptyDirectoryRelocation) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Empty")));
    auto renamed =
        RenameProjectFolder({directory->Path(), "Content", "Content/Empty", "Renamed"}, cancelled);
    ASSERT_TRUE(renamed.IsOk()) << renamed.GetError().Message();
    EXPECT_EQ(renamed.Unwrap().unregisteredFileCount, 0U);
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Empty")));
    EXPECT_TRUE(std::filesystem::is_directory(directory->Subpath("Content/Renamed")));
    EXPECT_TRUE(std::filesystem::is_empty(directory->Subpath("Content/Renamed")));
}

TEST_F(ProjectAssetImportTest, TrashFolderPublishesRegisteredSourcesAndRemovesEmptyDirectory) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Meshes")));
    std::filesystem::rename(directory->Subpath("Content/mesh.gltf"),
                            directory->Subpath("Content/Meshes/mesh.gltf"));
    std::filesystem::rename(directory->Subpath("Content/mesh.bin"),
                            directory->Subpath("Content/Meshes/mesh.bin"));
    auto request = Request();
    request.inputPath = "Content/Meshes/mesh.gltf";
    auto imported = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    auto meta = asset_database::LoadSourceMeta(directory->Subpath("Content/Meshes/mesh.gltf"));
    ASSERT_TRUE(meta.IsOk());
    const auto id = meta.Unwrap().assetId;
    auto allow = [](std::span<const core::AssetId>, std::span<const std::filesystem::path>) {
        return Result<void>::Ok();
    };
    auto trashed =
        TrashProjectFolder({directory->Path(), "Content", "Content/Meshes"}, allow, cancelled);
    ASSERT_TRUE(trashed.IsOk()) << trashed.GetError().Message();
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Meshes")));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath(".duct/trash") / core::FormatGuid(id) /
                                        "record.json"));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath(".duct/trash") / core::FormatGuid(id) /
                                        "package" / "mesh.gltf"));
}

TEST_F(ProjectAssetImportTest, SharedFolderInputsAreDeletedOnceAndBothArchivesRestore) {
    WriteTexturedSource("Shared", 16, 32, 64);
    const auto buffer = ReadBytes(directory->Subpath("Content/mesh.bin"));
    const auto image = ReadBytes(directory->Subpath("Content/albedo.bmp"));
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Meshes")));
    for (const auto* file : {"mesh.gltf", "mesh.bin", "albedo.bmp"})
        std::filesystem::rename(directory->Subpath("Content") / file,
                                directory->Subpath("Content/Meshes") / file);
    std::filesystem::rename(directory->Subpath("Content/Meshes/mesh.gltf"),
                            directory->Subpath("Content/Meshes/a.gltf"));
    ASSERT_TRUE(std::filesystem::copy_file(directory->Subpath("Content/Meshes/a.gltf"),
                                           directory->Subpath("Content/Meshes/b.gltf")));
    std::array<core::AssetId, 2> ids;
    std::array<ProjectAssetImportRequest, 2> requests;
    for (std::size_t i = 0; i < requests.size(); ++i) {
        const auto name = i == 0 ? "a" : "b";
        auto& request = requests[i];
        request = CachedRequest();
        request.inputPath = std::string("Content/Meshes/") + name + ".gltf";
        request.outputPath = std::string("Generated/") + name + ".ductmesh";
        auto imported = ImportProjectAsset(request, cancelled);
        ASSERT_TRUE(imported.IsOk()) << FormatError(imported.GetError());
        auto metadata = asset_database::LoadSourceMeta(directory->Path() / request.inputPath);
        ASSERT_TRUE(metadata.IsOk());
        ids[i] = metadata.Unwrap().assetId;
        EXPECT_NE(std::ranges::find(metadata.Unwrap().attachedFiles, "mesh.bin"),
                  metadata.Unwrap().attachedFiles.end());
    }
    const auto allow = [](std::span<const core::AssetId>, std::span<const std::filesystem::path>) {
        return Result<void>::Ok();
    };
    auto trashed =
        TrashProjectFolder({directory->Path(), "Content", "Content/Meshes"}, allow, cancelled);
    ASSERT_TRUE(trashed.IsOk()) << FormatError(trashed.GetError());
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Meshes")));
    for (const auto id : ids) {
        const auto archive = directory->Subpath(".duct/trash") / core::FormatGuid(id) / "package";
        EXPECT_EQ(ReadBytes(archive / "mesh.bin"), buffer);
        EXPECT_EQ(ReadBytes(archive / "albedo.bmp"), image);
        auto restored = RestoreProjectAsset(directory->Path(), "Content", id, cancelled);
        ASSERT_TRUE(restored.IsOk()) << FormatError(restored.GetError());
    }
    EXPECT_EQ(ReadBytes(directory->Subpath("Content/Meshes/mesh.bin")), buffer);
    EXPECT_EQ(ReadBytes(directory->Subpath("Content/Meshes/albedo.bmp")), image);
    for (const auto& request : requests) {
        auto reimported = ImportProjectAsset(request, cancelled);
        ASSERT_TRUE(reimported.IsOk()) << FormatError(reimported.GetError());
    }
}

TEST_F(ProjectAssetImportTest, TrashFolderUnregisteredFileLeavesDiskUnchanged) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Meshes")));
    std::filesystem::rename(directory->Subpath("Content/mesh.gltf"),
                            directory->Subpath("Content/Meshes/mesh.gltf"));
    std::filesystem::rename(directory->Subpath("Content/mesh.bin"),
                            directory->Subpath("Content/Meshes/mesh.bin"));
    auto request = Request();
    request.inputPath = "Content/Meshes/mesh.gltf";
    auto imported = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Meshes/loose.glb"), "{}").IsOk());
    auto allow = [](std::span<const core::AssetId>, std::span<const std::filesystem::path>) {
        return Result<void>::Ok();
    };
    auto trashed =
        TrashProjectFolder({directory->Path(), "Content", "Content/Meshes"}, allow, cancelled);
    ASSERT_TRUE(trashed.IsErr());
    EXPECT_NE(std::string(trashed.GetError().Message()).find("loose.glb"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Meshes/mesh.gltf")));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Meshes/loose.glb")));
}

struct TextureUriCase {
    const char* physical;
    const char* uri;
};
class EncodedTextureUri : public ProjectAssetImportTest,
                          public testing::WithParamInterface<TextureUriCase> {};

TEST_P(EncodedTextureUri, ProjectImportDecodesExternalImageExactlyOnce) {
    WriteTexturedSource("Encoded", 16, 32, 64);
    const auto input = directory->Subpath("Content/mesh.gltf");
    std::filesystem::rename(directory->Subpath("Content/albedo.bmp"),
                            directory->Subpath("Content") / GetParam().physical);
    auto source = ReadBytes(input);
    const auto at = source.find("albedo.bmp");
    ASSERT_NE(at, std::string::npos);
    source.replace(at, std::string_view("albedo.bmp").size(), GetParam().uri);
    ASSERT_TRUE(io::WriteTextFileAtomic(input, source).IsOk());
    auto imported = ImportProjectAsset(CachedRequest(), cancelled);
    ASSERT_TRUE(imported.IsOk()) << FormatError(imported.GetError());
    const auto& assets = imported.Unwrap().assets;
    const auto image = std::ranges::find(assets, duct::resource::asset_kind_ids::kBaseColorTexture,
                                         &ProducedAssetInfo::kind);
    ASSERT_NE(image, assets.end());
    const auto bytes = ReadBytes(image->outputPath);
    auto texture = resource::Traits<resource::TextureResource>::LoadFromBytes(
        std::as_bytes(std::span{bytes.data(), bytes.size()}));
    ASSERT_TRUE(texture.IsOk()) << FormatError(texture.GetError());
    ASSERT_GE(texture.Unwrap().GetData().size(), 4U);
    EXPECT_EQ(texture.Unwrap().GetData()[0], std::byte{16});
    EXPECT_EQ(texture.Unwrap().GetData()[1], std::byte{32});
    EXPECT_EQ(texture.Unwrap().GetData()[2], std::byte{64});
}

INSTANTIATE_TEST_SUITE_P(ExternalNames, EncodedTextureUri,
                         testing::Values(TextureUriCase{"tex%name.bmp", "tex%25name.bmp"},
                                         TextureUriCase{"tex%20name.bmp", "tex%2520name.bmp"},
                                         TextureUriCase{"tex name.bmp", "tex%20name.bmp"}));

TEST_F(ProjectAssetImportTest, TrashFolderRejectsContentRootAndDeletesEmptyDirectory) {
    auto allow = [](std::span<const core::AssetId>, std::span<const std::filesystem::path>) {
        return Result<void>::Ok();
    };
    EXPECT_TRUE(
        TrashProjectFolder({directory->Path(), "Content", "Content"}, allow, cancelled).IsErr());
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Empty")));
    auto trashed =
        TrashProjectFolder({directory->Path(), "Content", "Content/Empty"}, allow, cancelled);
    ASSERT_TRUE(trashed.IsOk()) << trashed.GetError().Message();
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Empty")));
}

TEST_F(ProjectAssetImportTest, TrashFolderInterruptedJournalRecoversOnBegin) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Meshes")));
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Meshes/keep.txt"), "keep").IsOk());
    auto acquired = asset_database::WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk()) << acquired.GetError().Message();
    auto writer = std::move(acquired).Unwrap();
    const auto staging = writer->StagingRoot();
    std::vector<std::byte> keep{std::byte{'k'}, std::byte{'e'}, std::byte{'e'}, std::byte{'p'}};
    const auto hash = core::FormatSha256Hex(core::Sha256(keep));
    ASSERT_TRUE(io::WriteTextFileAtomic(staging / "before/0", "keep").IsOk());
    ASSERT_TRUE(std::filesystem::remove(directory->Subpath("Content/Meshes/keep.txt")));
    const auto journal =
        std::string(R"({"schemaVersion":2,"operation":")") + staging.filename().string() +
        R"(","committed":false,"files":[{"path":"Content/Meshes/keep.txt","beforeHash":")" + hash +
        R"(","afterHash":""}],"newDirectories":[],"directories":[]})";
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath(".duct/asset-transaction.json"), journal)
                    .IsOk());
    writer.reset();
    auto recovered = asset_database::WriteSession::Begin(directory->Path());
    ASSERT_TRUE(recovered.IsOk()) << recovered.GetError().Message();
    EXPECT_EQ(ReadBytes(directory->Subpath("Content/Meshes/keep.txt")), "keep");
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct/asset-transaction.json")));
}

auto HasText(const std::filesystem::path& path, std::string_view text) -> bool {
    return std::filesystem::is_regular_file(path) && ReadBytes(path) == text;
}

TEST_F(ProjectAssetImportTest, RenameFolderKeepsAConcurrentSourceEditAfterPrepare) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Scenes")));
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Scenes/note.txt"), "revision-one")
            .IsOk());
    const auto afterPrepared = [&] {
        ASSERT_TRUE(
            io::WriteTextFileAtomic(directory->Subpath("Content/Scenes/note.txt"), "revision-two")
                .IsOk());
    };
    auto renamed = RenameProjectFolder({directory->Path(), "Content", "Content/Scenes", "Worlds"},
                                       cancelled, afterPrepared);
    const auto source = directory->Subpath("Content/Scenes/note.txt");
    const auto destination = directory->Subpath("Content/Worlds/note.txt");
    EXPECT_TRUE(HasText(source, "revision-two") || HasText(destination, "revision-two"));
    EXPECT_FALSE(HasText(source, "revision-one") && !HasText(destination, "revision-two"));
    EXPECT_FALSE(HasText(destination, "revision-one") && !HasText(source, "revision-two"));
    (void)renamed;
}

TEST_F(ProjectAssetImportTest, RenameFolderKeepsAConcurrentSourceEditAtJournalPrepared) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Scenes")));
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Scenes/note.txt"), "revision-one")
            .IsOk());
    const auto observe = [&](asset_database::CommitStage stage, std::size_t) {
        if (stage == asset_database::CommitStage::JournalPrepared) {
            ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/Scenes/note.txt"),
                                                "revision-two")
                            .IsOk());
        }
    };
    auto renamed = RenameProjectFolder({directory->Path(), "Content", "Content/Scenes", "Worlds"},
                                       cancelled, {}, observe);
    const auto source = directory->Subpath("Content/Scenes/note.txt");
    const auto destination = directory->Subpath("Content/Worlds/note.txt");
    EXPECT_TRUE(HasText(source, "revision-two") || HasText(destination, "revision-two"));
    EXPECT_FALSE(HasText(source, "revision-one") && !HasText(destination, "revision-two"));
    EXPECT_FALSE(HasText(destination, "revision-one") && !HasText(source, "revision-two"));
    (void)renamed;
}

TEST_F(ProjectAssetImportTest, RenameFolderRecoveryPreservesAConcurrentSourceEdit) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Scenes")));
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Scenes/note.txt"), "revision-one")
            .IsOk());
    const auto observe = [&](asset_database::CommitStage stage, std::size_t) {
        if (stage == asset_database::CommitStage::JournalPrepared) {
            ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/Scenes/note.txt"),
                                                "revision-two")
                            .IsOk());
            throw std::runtime_error("publication interrupted");
        }
    };
    EXPECT_THROW(
        (void)RenameProjectFolder({directory->Path(), "Content", "Content/Scenes", "Worlds"},
                                  cancelled, {}, observe),
        std::runtime_error);
    auto recovered = asset_database::WriteSession::Begin(directory->Path());
    if (recovered.IsErr()) {
        EXPECT_TRUE(HasText(directory->Subpath("Content/Scenes/note.txt"), "revision-two") ||
                    HasText(directory->Subpath("Content/Worlds/note.txt"), "revision-two"));
        EXPECT_TRUE(std::filesystem::exists(directory->Subpath(".duct/asset-transaction.json")));
        return;
    }
    EXPECT_TRUE(HasText(directory->Subpath("Content/Scenes/note.txt"), "revision-two") ||
                HasText(directory->Subpath("Content/Worlds/note.txt"), "revision-two"));
    EXPECT_FALSE(HasText(directory->Subpath("Content/Scenes/note.txt"), "revision-one") &&
                 !HasText(directory->Subpath("Content/Worlds/note.txt"), "revision-two"));
}

TEST_F(ProjectAssetImportTest, RenameFolderRejectsADestinationCreatedAfterPrepare) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Scenes")));
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Scenes/note.txt"), "revision-one")
            .IsOk());
    const auto afterPrepared = [&] {
        ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Worlds")));
        ASSERT_TRUE(
            io::WriteTextFileAtomic(directory->Subpath("Content/Worlds/marker.txt"), "external")
                .IsOk());
    };
    auto renamed = RenameProjectFolder({directory->Path(), "Content", "Content/Scenes", "Worlds"},
                                       cancelled, afterPrepared);
    ASSERT_TRUE(renamed.IsErr());
    EXPECT_EQ(ReadBytes(directory->Subpath("Content/Scenes/note.txt")), "revision-one");
    EXPECT_EQ(ReadBytes(directory->Subpath("Content/Worlds/marker.txt")), "external");
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Worlds/note.txt")));
}

TEST_F(ProjectAssetImportTest, RenameFolderRejectsADestinationCreatedAtJournalPrepared) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Scenes")));
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Scenes/note.txt"), "revision-one")
            .IsOk());
    const auto observe = [&](asset_database::CommitStage stage, std::size_t) {
        if (stage == asset_database::CommitStage::JournalPrepared) {
            ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Worlds")));
            ASSERT_TRUE(
                io::WriteTextFileAtomic(directory->Subpath("Content/Worlds/marker.txt"), "external")
                    .IsOk());
        }
    };
    auto renamed = RenameProjectFolder({directory->Path(), "Content", "Content/Scenes", "Worlds"},
                                       cancelled, {}, observe);
    ASSERT_TRUE(renamed.IsErr());
    EXPECT_EQ(ReadBytes(directory->Subpath("Content/Scenes/note.txt")), "revision-one");
    EXPECT_EQ(ReadBytes(directory->Subpath("Content/Worlds/marker.txt")), "external");
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Worlds/note.txt")));
    auto recovered = asset_database::WriteSession::Begin(directory->Path());
    ASSERT_TRUE(recovered.IsOk()) << recovered.GetError().Message();
    EXPECT_EQ(ReadBytes(directory->Subpath("Content/Scenes/note.txt")), "revision-one");
    EXPECT_EQ(ReadBytes(directory->Subpath("Content/Worlds/marker.txt")), "external");
}

TEST_F(ProjectAssetImportTest, RenameFolderRejectsAnInjectedPrepareBudgetBeforeWalkingTheTree) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Scenes")));
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Scenes/one.txt"), "one").IsOk());
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Scenes/two.txt"), "two").IsOk());
    ProjectAssetFolderRenameRequest request{directory->Path(), "Content", "Content/Scenes",
                                            "Worlds"};
    request.prepareBudget.maxFileCount = 1;
    auto renamed = RenameProjectFolder(request, cancelled);
    ASSERT_TRUE(renamed.IsErr());
    EXPECT_NE(std::string(renamed.GetError().Message()).find("budget"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Scenes/one.txt")));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Scenes/two.txt")));
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Worlds")));
}

TEST_F(ProjectAssetImportTest, RenameFolderRewritesExternalGltfUriAndKeepsIdentity) {
    WriteTexturedSource("Surface", 32, 64, 96);
    ASSERT_TRUE(std::filesystem::create_directories(directory->Subpath("Content/Textures")));
    std::filesystem::rename(directory->Subpath("Content/albedo.bmp"),
                            directory->Subpath("Content/Textures/albedo.bmp"));
    auto json = ReadBytes(directory->Subpath("Content/mesh.gltf"));
    ASSERT_NE(json.find("albedo.bmp"), std::string::npos);
    json.replace(json.find("albedo.bmp"), std::string("albedo.bmp").size(), "Textures/albedo.bmp");
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/mesh.gltf"), json).IsOk());
    auto imported = ImportProjectAsset(CachedRequest(), cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    auto before = asset_database::LoadSourceMeta(directory->Subpath("Content/mesh.gltf"));
    ASSERT_TRUE(before.IsOk());
    auto renamed =
        RenameProjectFolder({directory->Path(), "Content", "Content/Textures", "Maps"}, cancelled);
    ASSERT_TRUE(renamed.IsOk()) << renamed.GetError().Message();
    const auto rewritten = ReadBytes(directory->Subpath("Content/mesh.gltf"));
    EXPECT_NE(rewritten.find("Maps/albedo.bmp"), std::string::npos);
    EXPECT_EQ(rewritten.find("Textures/albedo.bmp"), std::string::npos);
    auto after = asset_database::LoadSourceMeta(directory->Subpath("Content/mesh.gltf"));
    ASSERT_TRUE(after.IsOk());
    EXPECT_EQ(after.Unwrap().assetId, before.Unwrap().assetId);
    ASSERT_TRUE(after.Unwrap().imported);
    EXPECT_TRUE(after.Unwrap().imported->inputFingerprints.contains("Maps/albedo.bmp"));
    EXPECT_FALSE(after.Unwrap().imported->inputFingerprints.contains("Textures/albedo.bmp"));
    auto reimported = ImportProjectAsset(CachedRequest(), cancelled);
    ASSERT_TRUE(reimported.IsOk()) << reimported.GetError().Message();
    EXPECT_EQ(
        asset_database::LoadSourceMeta(directory->Subpath("Content/mesh.gltf")).Unwrap().assetId,
        before.Unwrap().assetId);
}

TEST_F(ProjectAssetImportTest, RenameFolderRefusesUnsupportedReferrerAndLeavesDiskUnchanged) {
    ASSERT_TRUE(std::filesystem::create_directories(directory->Subpath("Content/Textures")));
    ASSERT_TRUE(WriteSolidBmp(directory->Subpath("Content/Textures/albedo.bmp"), 4, 5, 6));
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/notes.fbx"), "path Textures/albedo.bmp")
            .IsOk());
    const auto beforeGltf = ReadBytes(directory->Subpath("Content/mesh.gltf"));
    auto renamed =
        RenameProjectFolder({directory->Path(), "Content", "Content/Textures", "Maps"}, cancelled);
    ASSERT_TRUE(renamed.IsErr());
    EXPECT_NE(std::string(renamed.GetError().Message()).find("notes.fbx"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Textures/albedo.bmp")));
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Maps")));
    EXPECT_EQ(ReadBytes(directory->Subpath("Content/mesh.gltf")), beforeGltf);
}

TEST_F(ProjectAssetImportTest, RenameFolderMovesContentArtifactsWithTheSourceTree) {
    ASSERT_TRUE(std::filesystem::create_directories(directory->Subpath("Content/Meshes")));
    std::filesystem::rename(directory->Subpath("Content/mesh.gltf"),
                            directory->Subpath("Content/Meshes/mesh.gltf"));
    std::filesystem::rename(directory->Subpath("Content/mesh.bin"),
                            directory->Subpath("Content/Meshes/mesh.bin"));
    auto contentOut = Request();
    contentOut.inputPath = "Content/Meshes/mesh.gltf";
    contentOut.outputPath = "Content/Meshes/mesh.ductmesh";
    contentOut.useArtifactCache = false;
    auto imported = ImportProjectAsset(contentOut, cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    auto renamed =
        RenameProjectFolder({directory->Path(), "Content", "Content/Meshes", "Models"}, cancelled);
    ASSERT_TRUE(renamed.IsOk()) << renamed.GetError().Message();
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Models/mesh.gltf")));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Models/mesh.ductmesh")));
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Meshes")));
    auto database = asset_database::LoadOrCreateDatabase(directory->Path());
    ASSERT_TRUE(database.IsOk());
    for (const auto& entry : database.Unwrap().GetEntries()) {
        EXPECT_EQ(entry.sourcePath, "Content/Models/mesh.gltf");
        EXPECT_TRUE(entry.latestOutputPath.starts_with("Content/Models/"));
    }
}

TEST_F(ProjectAssetImportTest, RenameFolderLeavesImmutableCacheArtifactLocators) {
    ASSERT_TRUE(std::filesystem::create_directories(directory->Subpath("Content/Meshes")));
    std::filesystem::rename(directory->Subpath("Content/mesh.gltf"),
                            directory->Subpath("Content/Meshes/mesh.gltf"));
    std::filesystem::rename(directory->Subpath("Content/mesh.bin"),
                            directory->Subpath("Content/Meshes/mesh.bin"));
    auto cached = CachedRequest();
    cached.inputPath = "Content/Meshes/mesh.gltf";
    auto imported = ImportProjectAsset(cached, cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    const auto cacheGroups = CountArtifactGroups(directory->Path());
    EXPECT_GE(cacheGroups, 1U);
    std::vector<std::string> cacheOutputs;
    {
        auto database = asset_database::LoadOrCreateDatabase(directory->Path());
        ASSERT_TRUE(database.IsOk());
        for (const auto& entry : database.Unwrap().GetEntries()) {
            ASSERT_TRUE(entry.latestOutputPath.starts_with(".duct/artifacts/"));
            cacheOutputs.push_back(entry.latestOutputPath);
        }
    }
    auto renamed =
        RenameProjectFolder({directory->Path(), "Content", "Content/Meshes", "Models"}, cancelled);
    ASSERT_TRUE(renamed.IsOk()) << renamed.GetError().Message();
    EXPECT_EQ(CountArtifactGroups(directory->Path()), cacheGroups);
    auto database = asset_database::LoadOrCreateDatabase(directory->Path());
    ASSERT_TRUE(database.IsOk());
    std::size_t index = 0;
    for (const auto& entry : database.Unwrap().GetEntries()) {
        EXPECT_EQ(entry.sourcePath, "Content/Models/mesh.gltf");
        EXPECT_EQ(entry.latestOutputPath, cacheOutputs[index++]);
    }
}

TEST_F(ProjectAssetImportTest, RenameFolderRewritesOnlyMovedInTreeUris) {
    WriteTexturedSource("Surface", 8, 16, 24);
    ASSERT_TRUE(std::filesystem::create_directories(directory->Subpath("Content/Textures")));
    std::filesystem::rename(directory->Subpath("Content/albedo.bmp"),
                            directory->Subpath("Content/Textures/albedo.bmp"));
    ASSERT_TRUE(WriteSolidBmp(directory->Subpath("Content/local.bmp"), 1, 2, 3));
    auto json = ReadBytes(directory->Subpath("Content/mesh.gltf"));
    const auto from = json.find("\"images\":[{\"uri\":\"albedo.bmp\"}]");
    ASSERT_NE(from, std::string::npos);
    json.replace(from, std::string("\"images\":[{\"uri\":\"albedo.bmp\"}]").size(),
                 "\"images\":[{\"uri\":\"Textures/albedo.bmp\"},{\"uri\":\"local.bmp\"}]");
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/mesh.gltf"), json).IsOk());
    auto imported = ImportProjectAsset(CachedRequest(), cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    auto renamed =
        RenameProjectFolder({directory->Path(), "Content", "Content/Textures", "Maps"}, cancelled);
    ASSERT_TRUE(renamed.IsOk()) << renamed.GetError().Message();
    const auto rewritten = ReadBytes(directory->Subpath("Content/mesh.gltf"));
    EXPECT_NE(rewritten.find("Maps/albedo.bmp"), std::string::npos);
    EXPECT_NE(rewritten.find("local.bmp"), std::string::npos);
    EXPECT_EQ(rewritten.find("Textures/albedo.bmp"), std::string::npos);
    auto reimported = ImportProjectAsset(CachedRequest(), cancelled);
    ASSERT_TRUE(reimported.IsOk()) << reimported.GetError().Message();
}

TEST_F(ProjectAssetImportTest, CollectFolderTrashRejectsAnInjectedPrepareBudgetBeforeReadingFiles) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Scenes")));
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Scenes/one.txt"), "one").IsOk());
    ASSERT_TRUE(
        io::WriteTextFileAtomic(directory->Subpath("Content/Scenes/two.txt"), "two").IsOk());
    ProjectAssetFolderTrashRequest request{directory->Path(), "Content", "Content/Scenes"};
    request.prepareBudget.maxFileCount = 1;
    auto collected = CollectProjectFolderTrash(request, cancelled);
    ASSERT_TRUE(collected.IsErr());
    EXPECT_NE(std::string(collected.GetError().Message()).find("budget"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Scenes/one.txt")));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Scenes/two.txt")));
}

TEST_F(ProjectAssetImportTest, TrashFolderRejectsAnInjectedPrepareBudgetBeforeCopyingPackageBytes) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Meshes")));
    std::filesystem::rename(directory->Subpath("Content/mesh.gltf"),
                            directory->Subpath("Content/Meshes/mesh.gltf"));
    std::filesystem::rename(directory->Subpath("Content/mesh.bin"),
                            directory->Subpath("Content/Meshes/mesh.bin"));
    auto request = Request();
    request.inputPath = "Content/Meshes/mesh.gltf";
    auto imported = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    ProjectAssetFolderTrashRequest trash{directory->Path(), "Content", "Content/Meshes"};
    trash.prepareBudget.maxStagingBytes = 1;
    auto allow = [](std::span<const core::AssetId>, std::span<const std::filesystem::path>) {
        return Result<void>::Ok();
    };
    auto trashed = TrashProjectFolder(trash, allow, cancelled);
    ASSERT_TRUE(trashed.IsErr());
    EXPECT_NE(std::string(trashed.GetError().Message()).find("budget"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/Meshes/mesh.gltf")));
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Worlds")));
}

auto WriteOrphanDirectory(const std::filesystem::path& path) -> bool {
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
    return !ec && io::WriteTextFileAtomic(path / "stale.bin", "stale").IsOk();
}

TEST_F(ProjectAssetImportTest, PurgeRemovesUnreferencedArtifactDirectoryAndKeepsLastGood) {
    auto request = CachedRequest();
    auto first = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    const auto previousGroup = first.Unwrap().outputPath.parent_path();
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/mesh.gltf"),
                                        ReadBytes(directory->Subpath("Content/mesh.gltf")) + "\n")
                    .IsOk());
    auto second = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    const auto lastGood = second.Unwrap().outputPath.parent_path();
    EXPECT_NE(previousGroup, lastGood);
    const auto orphan = directory->Subpath(".duct/artifacts/unreferenced-artifact-group");
    ASSERT_TRUE(WriteOrphanDirectory(orphan));
    const auto indexBefore = ReadBytes(directory->Subpath(".duct/assets.json"));
    auto purged = PurgeRebuildableProjectCache(directory->Path());
    ASSERT_TRUE(purged.IsOk()) << purged.GetError().Message();
    EXPECT_GE(purged.Unwrap().removedDirectoryCount, 2U);
    EXPECT_TRUE(std::filesystem::exists(lastGood));
    EXPECT_TRUE(std::filesystem::exists(second.Unwrap().outputPath));
    EXPECT_FALSE(std::filesystem::exists(previousGroup));
    EXPECT_FALSE(std::filesystem::exists(orphan));
    EXPECT_EQ(ReadBytes(directory->Subpath(".duct/assets.json")), indexBefore);
    EXPECT_EQ(CountArtifactGroups(directory->Path()), 1U);
}

TEST_F(ProjectAssetImportTest, FlatReflectionOutputsHonorAllArtifactProtections) {
    auto imported = ImportProjectAsset(CachedRequest(), cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    auto database = asset_database::LoadOrCreateDatabase(directory->Path());
    ASSERT_TRUE(database.IsOk());
    const auto entry = database.Unwrap().GetEntries().front();
    const auto indexed = std::filesystem::path(".duct/artifacts") /
                         (core::FormatGuid(entry.artifactId) + ".ductreflection");
    ASSERT_TRUE(database.Unwrap()
                    .RecordArtifact(entry.assetId, entry.sourceContentHash, entry.importerProfile,
                                    entry.platform, entry.format, indexed)
                    .IsOk());
    auto index = asset_database::WriteDatabaseToJson(database.Unwrap());
    ASSERT_TRUE(index.IsOk());
    ASSERT_TRUE(
        io::WriteBinaryFileAtomic(asset_database::PathForProject(directory->Path()), index.Unwrap())
            .IsOk());
    const core::ArtifactId inUse{core::GenerateGuidV4()};
    const auto pathBound = std::filesystem::path(".duct/artifacts") /
                           (core::FormatGuid(core::GenerateGuidV4()) + ".ductreflection");
    const auto journalBound = std::filesystem::path(".duct/artifacts") /
                              (core::FormatGuid(core::GenerateGuidV4()) + ".ductreflection");
    const auto orphan = std::filesystem::path(".duct/artifacts") /
                        (core::FormatGuid(core::GenerateGuidV4()) + ".ductreflection");
    const auto identityBound =
        std::filesystem::path(".duct/artifacts") / (core::FormatGuid(inUse) + ".ductreflection");
    for (const auto& relative : {indexed, identityBound, pathBound, journalBound, orphan})
        ASSERT_TRUE(io::WriteTextFileAtomic(directory->Path() / relative, "cube").IsOk());
    const auto unknown = directory->Subpath(".duct/artifacts/unrecognized.ductreflection");
    ASSERT_TRUE(io::WriteTextFileAtomic(unknown, "unowned").IsOk());
    auto writer = asset_database::WriteSession::Begin(directory->Path());
    ASSERT_TRUE(writer.IsOk());
    const auto staging = writer.Unwrap()->StagingRoot();
    const auto journal =
        std::string(R"({"schemaVersion":2,"operation":")") + staging.filename().string() +
        R"(","committed":false,"files":[{"path":")" + journalBound.generic_string() +
        R"(","beforeHash":"","afterHash":""}],"newDirectories":[],"directories":[]})";
    const auto journalPath = directory->Subpath(".duct/asset-transaction.json");
    ASSERT_TRUE(io::WriteTextFileAtomic(journalPath, journal).IsOk());
    writer.Unwrap().reset();
    PurgeProjectCacheRequest request;
    request.inUseArtifactIds = {inUse};
    request.inUsePaths = {pathBound};
    auto purged = PurgeRebuildableProjectCache(directory->Path(), request);
    ASSERT_TRUE(purged.IsOk()) << purged.GetError().Message();
    for (const auto& kept : {indexed, identityBound, pathBound, journalBound})
        EXPECT_TRUE(std::filesystem::exists(directory->Path() / kept)) << kept;
    EXPECT_FALSE(std::filesystem::exists(directory->Path() / orphan));
    EXPECT_TRUE(std::filesystem::exists(unknown));
    EXPECT_EQ(ReadBytes(journalPath), journal);
    EXPECT_TRUE(std::filesystem::exists(staging));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/mesh.gltf")));
}

TEST_F(ProjectAssetImportTest, PurgeKeepsTrashPackageAndContentSources) {
    auto imported = ImportProjectAsset(CachedRequest(), cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    const auto lastGood = imported.Unwrap().outputPath.parent_path();
    const auto trash = directory->Subpath(".duct/trash") /
                       core::FormatGuid(imported.Unwrap().assets.front().assetId);
    ASSERT_TRUE(WriteOrphanDirectory(trash / "package"));
    ASSERT_TRUE(io::WriteTextFileAtomic(trash / "record.json", "{\"schemaVersion\":1}").IsOk());
    const auto orphan = directory->Subpath(".duct/artifacts/unreferenced-artifact-group");
    ASSERT_TRUE(WriteOrphanDirectory(orphan));
    auto purged = PurgeRebuildableProjectCache(directory->Path());
    ASSERT_TRUE(purged.IsOk()) << purged.GetError().Message();
    EXPECT_TRUE(std::filesystem::exists(lastGood));
    EXPECT_TRUE(std::filesystem::exists(trash / "package/stale.bin"));
    EXPECT_TRUE(std::filesystem::exists(trash / "record.json"));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/mesh.gltf")));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/mesh.bin")));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/mesh.gltf.ductmeta")));
    EXPECT_FALSE(std::filesystem::exists(orphan));
}

TEST_F(ProjectAssetImportTest, PurgeKeepsUncommittedJournalAndTransactions) {
    auto imported = ImportProjectAsset(CachedRequest(), cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    const auto lastGood = imported.Unwrap().outputPath.parent_path();
    auto acquired = asset_database::WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk()) << acquired.GetError().Message();
    auto writer = std::move(acquired).Unwrap();
    const auto staging = writer->StagingRoot();
    std::vector<std::byte> keep{std::byte{'k'}, std::byte{'e'}, std::byte{'e'}, std::byte{'p'}};
    const auto hash = core::FormatSha256Hex(core::Sha256(keep));
    const auto journal =
        std::string(R"({"schemaVersion":2,"operation":")") + staging.filename().string() +
        R"(","committed":false,"files":[{"path":"Content/mesh.gltf","beforeHash":")" + hash +
        R"(","afterHash":")" + hash + R"("}],"newDirectories":[],"directories":[]})";
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath(".duct/asset-transaction.json"), journal)
                    .IsOk());
    writer.reset();
    const auto orphan = directory->Subpath(".duct/artifacts/unreferenced-artifact-group");
    ASSERT_TRUE(WriteOrphanDirectory(orphan));
    auto purged = PurgeRebuildableProjectCache(directory->Path());
    ASSERT_TRUE(purged.IsOk()) << purged.GetError().Message();
    EXPECT_EQ(ReadBytes(directory->Subpath(".duct/asset-transaction.json")), journal);
    EXPECT_TRUE(std::filesystem::exists(staging));
    EXPECT_TRUE(std::filesystem::is_directory(directory->Subpath(".duct/transactions")));
    EXPECT_TRUE(std::filesystem::exists(lastGood));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath("Content/mesh.gltf")));
    EXPECT_FALSE(std::filesystem::exists(orphan));
}

TEST_F(ProjectAssetImportTest, PurgeKeepsIndexedDirectoryWhenRecordedOutputIsMissing) {
    auto imported = ImportProjectAsset(CachedRequest(), cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    const auto lastGood = imported.Unwrap().outputPath.parent_path();
    ASSERT_TRUE(std::filesystem::remove(imported.Unwrap().outputPath));
    EXPECT_TRUE(std::filesystem::exists(lastGood));
    const auto orphan = directory->Subpath(".duct/artifacts/unreferenced-artifact-group");
    ASSERT_TRUE(WriteOrphanDirectory(orphan));
    auto purged = PurgeRebuildableProjectCache(directory->Path());
    ASSERT_TRUE(purged.IsOk()) << purged.GetError().Message();
    EXPECT_TRUE(std::filesystem::exists(lastGood));
    EXPECT_FALSE(std::filesystem::exists(orphan));
}

TEST_F(ProjectAssetImportTest, PurgeKeepsJournalReferencedArtifactDirectory) {
    auto request = CachedRequest();
    auto first = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    const auto referenced = first.Unwrap().outputPath.parent_path();
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/mesh.gltf"),
                                        ReadBytes(directory->Subpath("Content/mesh.gltf")) + "\n")
                    .IsOk());
    auto second = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    const auto lastGood = second.Unwrap().outputPath.parent_path();
    EXPECT_NE(referenced, lastGood);
    auto acquired = asset_database::WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk()) << acquired.GetError().Message();
    auto writer = std::move(acquired).Unwrap();
    const auto staging = writer->StagingRoot();
    const auto relative = std::string(".duct/artifacts/") + referenced.filename().string();
    const auto journal =
        std::string(R"({"schemaVersion":2,"operation":")") + staging.filename().string() +
        R"(","committed":false,"files":[{"path":")" + relative +
        R"(","beforeHash":"","afterHash":""}],"newDirectories":[],"directories":[]})";
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath(".duct/asset-transaction.json"), journal)
                    .IsOk());
    writer.reset();
    auto purged = PurgeRebuildableProjectCache(directory->Path());
    ASSERT_TRUE(purged.IsOk()) << purged.GetError().Message();
    EXPECT_TRUE(std::filesystem::exists(lastGood));
    EXPECT_TRUE(std::filesystem::exists(referenced));
    EXPECT_TRUE(std::filesystem::exists(directory->Subpath(".duct/asset-transaction.json")));
}

TEST_F(ProjectAssetImportTest, PurgeKeepsInUseArtifactDirectory) {
    auto request = CachedRequest();
    auto first = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    const auto inUseGroup = first.Unwrap().outputPath.parent_path();
    PurgeProjectCacheRequest purgeRequest;
    purgeRequest.inUseArtifactIds.push_back(first.Unwrap().assets.front().artifactId);
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/mesh.gltf"),
                                        ReadBytes(directory->Subpath("Content/mesh.gltf")) + "\n")
                    .IsOk());
    auto second = ImportProjectAsset(request, cancelled);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    const auto lastGood = second.Unwrap().outputPath.parent_path();
    EXPECT_NE(inUseGroup, lastGood);
    auto purged = PurgeRebuildableProjectCache(directory->Path(), purgeRequest);
    ASSERT_TRUE(purged.IsOk()) << purged.GetError().Message();
    EXPECT_TRUE(std::filesystem::exists(lastGood));
    EXPECT_TRUE(std::filesystem::exists(inUseGroup));
}

TEST_F(ProjectAssetImportTest, PurgeRemovesUnreferencedThumbnailDirectory) {
    auto imported = ImportProjectAsset(CachedRequest(), cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    const auto lastGood = imported.Unwrap().outputPath.parent_path();
    const auto thumbnail = directory->Subpath(".duct/thumbnails/orphan-thumbnail");
    ASSERT_TRUE(WriteOrphanDirectory(thumbnail));
    auto purged = PurgeRebuildableProjectCache(directory->Path());
    ASSERT_TRUE(purged.IsOk()) << purged.GetError().Message();
    EXPECT_TRUE(std::filesystem::exists(lastGood));
    EXPECT_FALSE(std::filesystem::exists(thumbnail));
}

auto FindCatalogSource(const asset_database::Catalog& catalog, core::AssetId id)
    -> const asset_database::CatalogRecord* {
    const auto found = std::ranges::find_if(catalog.assets, [&](const auto& asset) {
        return asset.assetId == id && asset.subassetKey.empty();
    });
    return found == catalog.assets.end() ? nullptr : &*found;
}

TEST_F(ProjectAssetImportTest, RestoreFailsWhenAnotherIdentityOccupiesThePath) {
    const auto path = directory->Subpath("Content/Main.ductscene");
    const auto bytes = std::string("scene-bytes");
    const auto idA = core::GenerateAssetIdV4();
    const auto idB = core::GenerateAssetIdV4();
    ASSERT_TRUE(io::WriteTextFileAtomic(path, bytes).IsOk());
    ASSERT_TRUE(asset_database::WriteSourceMeta(path, asset_database::SourceMeta{idA, {}}).IsOk());
    const auto allow = [](std::span<const core::AssetId>, std::span<const std::filesystem::path>) {
        return Result<void>::Ok();
    };
    auto trashed = TrashProjectAsset(
        {directory->Path(), "Content", "Content/Main.ductscene", {}, idA}, allow, cancelled);
    ASSERT_TRUE(trashed.IsOk()) << trashed.GetError().Message();
    ASSERT_TRUE(io::WriteTextFileAtomic(path, bytes).IsOk());
    ASSERT_TRUE(asset_database::WriteSourceMeta(path, asset_database::SourceMeta{idB, {}}).IsOk());
    auto restored = RestoreProjectAsset(directory->Path(), "Content", idA, cancelled);
    ASSERT_TRUE(restored.IsErr());
    EXPECT_NE(std::string(restored.GetError().Message()).find("conflicts"), std::string::npos);
    EXPECT_EQ(ReadBytes(path), bytes);
    auto live = asset_database::LoadSourceMeta(path);
    ASSERT_TRUE(live.IsOk()) << live.GetError().Message();
    EXPECT_EQ(live.Unwrap().assetId, idB);
    EXPECT_TRUE(
        std::filesystem::exists(asset_database::TrashRoot(directory->Path(), idA) / "record.json"));
    auto catalog =
        asset_database::QueryAssets({directory->Path(), directory->Subpath("Content")}, cancelled);
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    const auto* occupant = FindCatalogSource(catalog.Unwrap(), idB);
    const auto* archived = FindCatalogSource(catalog.Unwrap(), idA);
    ASSERT_NE(occupant, nullptr);
    ASSERT_NE(archived, nullptr);
    EXPECT_EQ(occupant->presence, asset_database::AssetSourcePresence::Present);
    EXPECT_EQ(archived->presence, asset_database::AssetSourcePresence::Trashed);
}

TEST_F(ProjectAssetImportTest, RestoreFailsWhenASidecarOccupiesThePath) {
    const auto path = directory->Subpath("Content/Main.ductscene");
    const auto idA = core::GenerateAssetIdV4();
    const auto occupantId = core::GenerateAssetIdV4();
    ASSERT_TRUE(io::WriteTextFileAtomic(path, "scene-a").IsOk());
    ASSERT_TRUE(asset_database::WriteSourceMeta(path, asset_database::SourceMeta{idA, {}}).IsOk());
    const auto allow = [](std::span<const core::AssetId>, std::span<const std::filesystem::path>) {
        return Result<void>::Ok();
    };
    auto trashed = TrashProjectAsset(
        {directory->Path(), "Content", "Content/Main.ductscene", {}, idA}, allow, cancelled);
    ASSERT_TRUE(trashed.IsOk()) << trashed.GetError().Message();
    ASSERT_TRUE(
        asset_database::WriteSourceMeta(path, asset_database::SourceMeta{occupantId, {}}).IsOk());
    auto restored = RestoreProjectAsset(directory->Path(), "Content", idA, cancelled);
    ASSERT_TRUE(restored.IsErr());
    EXPECT_NE(std::string(restored.GetError().Message()).find("conflicts"), std::string::npos);
    EXPECT_FALSE(std::filesystem::exists(path));
    auto occupant = asset_database::LoadSourceMeta(path);
    ASSERT_TRUE(occupant.IsOk()) << occupant.GetError().Message();
    EXPECT_EQ(occupant.Unwrap().assetId, occupantId);
    EXPECT_TRUE(
        std::filesystem::exists(asset_database::TrashRoot(directory->Path(), idA) / "record.json"));
}

TEST_F(ProjectAssetImportTest, RestoreSucceedsWhenTheOriginalPathIsVacant) {
    const auto path = directory->Subpath("Content/Main.ductscene");
    const auto bytes = std::string("scene-a");
    const auto idA = core::GenerateAssetIdV4();
    ASSERT_TRUE(io::WriteTextFileAtomic(path, bytes).IsOk());
    ASSERT_TRUE(asset_database::WriteSourceMeta(path, asset_database::SourceMeta{idA, {}}).IsOk());
    const auto allow = [](std::span<const core::AssetId>, std::span<const std::filesystem::path>) {
        return Result<void>::Ok();
    };
    auto trashed = TrashProjectAsset(
        {directory->Path(), "Content", "Content/Main.ductscene", {}, idA}, allow, cancelled);
    ASSERT_TRUE(trashed.IsOk()) << trashed.GetError().Message();
    EXPECT_FALSE(std::filesystem::exists(path));
    auto restored = RestoreProjectAsset(directory->Path(), "Content", idA, cancelled);
    ASSERT_TRUE(restored.IsOk()) << restored.GetError().Message();
    EXPECT_EQ(ReadBytes(path), bytes);
    auto live = asset_database::LoadSourceMeta(path);
    ASSERT_TRUE(live.IsOk()) << live.GetError().Message();
    EXPECT_EQ(live.Unwrap().assetId, idA);
    EXPECT_FALSE(
        std::filesystem::exists(asset_database::TrashRoot(directory->Path(), idA) / "record.json"));
}

TEST_F(ProjectAssetImportTest, RenameFolderMarksRewrittenGltfBuildStaleUntilReimport) {
    WriteTexturedSource("Surface", 32, 64, 96);
    ASSERT_TRUE(std::filesystem::create_directories(directory->Subpath("Content/Textures")));
    std::filesystem::rename(directory->Subpath("Content/albedo.bmp"),
                            directory->Subpath("Content/Textures/albedo.bmp"));
    auto json = ReadBytes(directory->Subpath("Content/mesh.gltf"));
    ASSERT_NE(json.find("albedo.bmp"), std::string::npos);
    json.replace(json.find("albedo.bmp"), std::string("albedo.bmp").size(), "Textures/albedo.bmp");
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("Content/mesh.gltf"), json).IsOk());
    auto imported = ImportProjectAsset(CachedRequest(), cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    const auto sourceId = imported.Unwrap().assets.front().assetId;
    const auto lastGood = imported.Unwrap().outputPath;
    const auto cacheGroups = CountArtifactGroups(directory->Path());
    core::Sha256Digest recordedHash{};
    core::ArtifactId recordedArtifact{};
    {
        auto database = asset_database::LoadOrCreateDatabase(directory->Path());
        ASSERT_TRUE(database.IsOk()) << database.GetError().Message();
        const auto found =
            std::ranges::find_if(database.Unwrap().GetEntries(), [&](const auto& entry) {
                return entry.assetId == sourceId && entry.subassetKey.empty();
            });
        ASSERT_NE(found, database.Unwrap().GetEntries().end());
        recordedHash = found->sourceContentHash;
        recordedArtifact = found->artifactId;
        EXPECT_NE(recordedHash, core::Sha256Digest{});
    }
    auto renamed =
        RenameProjectFolder({directory->Path(), "Content", "Content/Textures", "Maps"}, cancelled);
    ASSERT_TRUE(renamed.IsOk()) << renamed.GetError().Message();
    const auto rewritten = ReadBytes(directory->Subpath("Content/mesh.gltf"));
    EXPECT_NE(rewritten.find("Maps/albedo.bmp"), std::string::npos);
    EXPECT_EQ(rewritten.find("Textures/albedo.bmp"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(lastGood));
    EXPECT_EQ(CountArtifactGroups(directory->Path()), cacheGroups);
    {
        auto database = asset_database::LoadOrCreateDatabase(directory->Path());
        ASSERT_TRUE(database.IsOk()) << database.GetError().Message();
        const auto found =
            std::ranges::find_if(database.Unwrap().GetEntries(), [&](const auto& entry) {
                return entry.assetId == sourceId && entry.subassetKey.empty();
            });
        ASSERT_NE(found, database.Unwrap().GetEntries().end());
        EXPECT_EQ(found->sourceContentHash, recordedHash);
        EXPECT_EQ(found->artifactId, recordedArtifact);
    }
    auto beforeReimport =
        asset_database::QueryAssets({directory->Path(), directory->Subpath("Content")}, cancelled);
    ASSERT_TRUE(beforeReimport.IsOk()) << beforeReimport.GetError().Message();
    const auto* stale = FindCatalogSource(beforeReimport.Unwrap(), sourceId);
    ASSERT_NE(stale, nullptr);
    EXPECT_EQ(stale->identity, asset_database::AssetIdentityState::Valid);
    EXPECT_EQ(stale->artifactState, asset_database::AssetArtifactState::Recorded);
    EXPECT_EQ(stale->inputState, asset_database::AssetInputState::Changed);
    EXPECT_NE(stale->diagnostic.find("current source package"), std::string::npos);
    ASSERT_TRUE(stale->artifact.has_value());
    EXPECT_EQ(stale->artifact->sourceContentHash, recordedHash);
    EXPECT_EQ(stale->artifact->artifactId, recordedArtifact);
    auto afterMeta = asset_database::LoadSourceMeta(directory->Subpath("Content/mesh.gltf"));
    ASSERT_TRUE(afterMeta.IsOk()) << afterMeta.GetError().Message();
    EXPECT_EQ(afterMeta.Unwrap().assetId, sourceId);
    auto reimported = ImportProjectAsset(CachedRequest(), cancelled);
    ASSERT_TRUE(reimported.IsOk()) << reimported.GetError().Message();
    EXPECT_TRUE(std::filesystem::exists(lastGood));
    auto afterReimport =
        asset_database::QueryAssets({directory->Path(), directory->Subpath("Content")}, cancelled);
    ASSERT_TRUE(afterReimport.IsOk()) << afterReimport.GetError().Message();
    const auto* current = FindCatalogSource(afterReimport.Unwrap(), sourceId);
    ASSERT_NE(current, nullptr);
    EXPECT_EQ(current->artifactState, asset_database::AssetArtifactState::Recorded);
    EXPECT_EQ(current->inputState, asset_database::AssetInputState::Current);
    ASSERT_TRUE(current->artifact.has_value());
    EXPECT_NE(current->artifact->sourceContentHash, recordedHash);
}

TEST_F(ProjectAssetImportTest, RenameFolderKeepsNewerSidecarWhenAssetIdIsRetainedAfterParse) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Scenes")));
    const auto source = directory->Subpath("Content/Scenes/Main.ductscene");
    ASSERT_TRUE(io::WriteTextFileAtomic(source, "scene").IsOk());
    const auto id = core::GenerateAssetIdV4();
    ASSERT_TRUE(asset_database::WriteSourceMeta(source, asset_database::SourceMeta{id, {}}).IsOk());
    const auto extra = core::GenerateAssetIdV4();
    const auto afterParsed = [&] {
        ASSERT_TRUE(asset_database::WriteSourceMeta(
                        source, asset_database::SourceMeta{id, {{"child", extra}}})
                        .IsOk());
    };
    auto renamed = RenameProjectFolder({directory->Path(), "Content", "Content/Scenes", "Worlds"},
                                       cancelled, {}, {}, afterParsed);
    ASSERT_TRUE(renamed.IsErr());
    EXPECT_NE(std::string(renamed.GetError().Message()).find("metadata changed"),
              std::string::npos);
    auto live = asset_database::LoadSourceMeta(source);
    ASSERT_TRUE(live.IsOk()) << live.GetError().Message();
    EXPECT_EQ(live.Unwrap().assetId, id);
    ASSERT_TRUE(live.Unwrap().subassets.contains("child"));
    EXPECT_EQ(live.Unwrap().subassets.at("child"), extra);
    EXPECT_TRUE(std::filesystem::exists(source));
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Worlds/Main.ductscene")));
}

TEST_F(ProjectAssetImportTest, RenameFolderKeepsNewerSidecarWhenAssetIdChangesAfterParse) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Scenes")));
    const auto source = directory->Subpath("Content/Scenes/Main.ductscene");
    ASSERT_TRUE(io::WriteTextFileAtomic(source, "scene").IsOk());
    const auto original = core::GenerateAssetIdV4();
    const auto changed = core::GenerateAssetIdV4();
    ASSERT_TRUE(
        asset_database::WriteSourceMeta(source, asset_database::SourceMeta{original, {}}).IsOk());
    const auto afterParsed = [&] {
        ASSERT_TRUE(asset_database::WriteSourceMeta(source, asset_database::SourceMeta{changed, {}})
                        .IsOk());
    };
    auto renamed = RenameProjectFolder({directory->Path(), "Content", "Content/Scenes", "Worlds"},
                                       cancelled, {}, {}, afterParsed);
    ASSERT_TRUE(renamed.IsErr());
    EXPECT_NE(std::string(renamed.GetError().Message()).find("identity"), std::string::npos);
    auto live = asset_database::LoadSourceMeta(source);
    ASSERT_TRUE(live.IsOk()) << live.GetError().Message();
    EXPECT_EQ(live.Unwrap().assetId, changed);
    EXPECT_TRUE(std::filesystem::exists(source));
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath("Content/Worlds/Main.ductscene")));
}

TEST_F(ProjectAssetImportTest, RenameFolderKeepsExternalProjectNameDuringDefaultSceneRelocation) {
    ASSERT_TRUE(io::WriteTextFileAtomic(directory->Subpath("engine.toml"),
                                        "[rendering]\nmode = \"clear\"\n")
                    .IsOk());
    config::Project project;
    project.id = core::GenerateProjectIdV4();
    project.name = "Original";
    project.projectPath = directory->Path() / "Assets.ductproj";
    project.projectRoot = directory->Path();
    project.contentRoot = directory->Subpath("Content");
    project.defaultScene = "Scenes/Main.ductscene";
    project.engineConfigPath = directory->Subpath("engine.toml");
    ASSERT_TRUE(config::WriteProjectManifestAtomic(project, project.projectPath).IsOk());
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Scenes")));
    const auto source = directory->Subpath("Content/Scenes/Main.ductscene");
    ASSERT_TRUE(io::WriteTextFileAtomic(source, "scene").IsOk());
    const auto id = core::GenerateAssetIdV4();
    ASSERT_TRUE(asset_database::WriteSourceMeta(source, asset_database::SourceMeta{id, {}}).IsOk());
    ProjectAssetFolderRenameRequest request{directory->Path(), "Content", "Content/Scenes",
                                            "Worlds"};
    request.projectManifestRelativePath = "Assets.ductproj";
    request.relocatedDefaultScene = "Worlds/Main.ductscene";
    request.expectedProjectId = project.id;
    const auto afterParsed = [&] {
        auto loaded = config::LoadProject(project.projectPath);
        ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
        auto updated = std::move(loaded).Unwrap();
        updated.name = "External";
        ASSERT_TRUE(config::WriteProjectManifestAtomic(updated, project.projectPath).IsOk());
    };
    auto renamed = RenameProjectFolder(request, cancelled, {}, {}, afterParsed);
    ASSERT_TRUE(renamed.IsOk()) << renamed.GetError().Message();
    auto loaded = config::LoadProject(project.projectPath);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_EQ(loaded.Unwrap().name, "External");
    EXPECT_EQ(loaded.Unwrap().defaultScene.generic_string(), "Worlds/Main.ductscene");
}

TEST_F(ProjectAssetImportTest, PurgeIsBusyWhileAWriterHoldsTheLock) {
    auto imported = ImportProjectAsset(CachedRequest(), cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    auto acquired = asset_database::WriteSession::Begin(directory->Path());
    ASSERT_TRUE(acquired.IsOk()) << acquired.GetError().Message();
    auto writer = std::move(acquired).Unwrap();
    auto purged = PurgeRebuildableProjectCache(directory->Path());
    ASSERT_TRUE(purged.IsErr());
    EXPECT_NE(std::string(purged.GetError().Message()).find("busy"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(imported.Unwrap().outputPath.parent_path()));
    writer.reset();
}

TEST_F(ProjectAssetImportTest, PurgeKeepsLastGoodPublishedBeforeTheLock) {
    auto imported = ImportProjectAsset(CachedRequest(), cancelled);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    const auto lastGood = imported.Unwrap().outputPath.parent_path();
    auto purged = PurgeRebuildableProjectCache(directory->Path());
    ASSERT_TRUE(purged.IsOk()) << purged.GetError().Message();
    EXPECT_TRUE(std::filesystem::exists(lastGood));
}

TEST_F(ProjectAssetImportTest, RenameFolderAppliesCaseOnlySpelling) {
    ASSERT_TRUE(std::filesystem::create_directory(directory->Subpath("Content/Meshes")));
    const auto source = directory->Subpath("Content/Meshes/Main.ductscene");
    ASSERT_TRUE(io::WriteTextFileAtomic(source, "scene").IsOk());
    const auto id = core::GenerateAssetIdV4();
    ASSERT_TRUE(asset_database::WriteSourceMeta(source, asset_database::SourceMeta{id, {}}).IsOk());
    auto renamed =
        RenameProjectFolder({directory->Path(), "Content", "Content/Meshes", "meshes"}, cancelled);
    ASSERT_TRUE(renamed.IsOk()) << renamed.GetError().Message();
    bool found = false;
    for (const auto& entry : std::filesystem::directory_iterator(directory->Subpath("Content"))) {
        if (entry.is_directory() && entry.path().filename().string() == "meshes")
            found = true;
    }
    EXPECT_TRUE(found);
    EXPECT_EQ(asset_database::LoadSourceMeta(directory->Subpath("Content/meshes/Main.ductscene"))
                  .Unwrap()
                  .assetId,
              id);
}

} // namespace
