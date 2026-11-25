#include "engine/jobs/job_system.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_importer/material_asset_output.h"
#include "tools/texture_codec/texture_codec.h"

#include <algorithm>
#include <fstream>
#include <gtest/gtest.h>

namespace {
using namespace duct;

class MaterialTextureEncoding : public ::testing::Test {
  protected:
    tests::TempDir directory = tests::TempDir::Create("material_texture_encoding").Unwrap();
    asset_database::AssetDatabase database =
        asset_database::CreateDatabase(directory.Path()).Unwrap();
    asset_importer::MeshImportResult imported;

    void SetUp() override {
        std::ofstream(directory.Subpath("source.gltf")) << "{}";
        imported.materialSlots.emplace_back();
    }

    void AddImage(std::uint32_t width, std::uint32_t height, std::array<std::byte, 4> rgba) {
        asset_importer::EmbeddedTextureSource source;
        source.uri = "*0";
        source.encoding = asset_importer::EmbeddedTextureEncoding::Bgra8;
        source.width = width;
        source.height = height;
        for (std::size_t pixel = 0; pixel < std::size_t(width) * height; ++pixel) {
            source.bytes.insert(source.bytes.end(), {rgba[2], rgba[1], rgba[0], rgba[3]});
        }
        imported.embeddedTextures.push_back(std::move(source));
    }

    auto Cook(jobs::JobSystem* jobs = nullptr) -> Result<asset_importer::SidecarOutputResult> {
        return asset_importer::BuildSidecarOutputs(
            imported, directory.Subpath("source.gltf"), directory.Subpath("source.ductmesh"), {},
            asset_importer::BuildImporterProfile(asset_importer::kDefaultImporterProfile), database,
            {}, jobs);
    }
};

TEST_F(MaterialTextureEncoding, SlotFormatsFullMipChainAndRepeatBytes) {
    AddImage(4, 4, {std::byte{128}, std::byte{128}, std::byte{255}, std::byte{255}});
    auto& slot = imported.materialSlots.front();
    slot.albedoTextureUri = slot.normalTextureUri = slot.metallicRoughnessTextureUri =
        slot.emissiveTextureUri = "*0";
    auto occlusion = imported.embeddedTextures.front();
    occlusion.uri = "*1";
    imported.embeddedTextures.push_back(std::move(occlusion));
    slot.occlusionTextureUri = "*1";
    auto first = Cook();
    ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.workerCount = 2}).IsOk());
    auto repeated = Cook(&jobs);
    ASSERT_TRUE(jobs.Shutdown().IsOk());
    ASSERT_TRUE(repeated.IsOk()) << FormatError(repeated.GetError());
    ASSERT_EQ(first.Unwrap().plans.size(), 6U);
    const std::array formats{resource::TextureFormat::BC7_SRGB, resource::TextureFormat::BC5_UNorm,
                             resource::TextureFormat::BC7_UNorm, resource::TextureFormat::BC7_SRGB,
                             resource::TextureFormat::BC7_UNorm};
    for (std::size_t i = 0; i < formats.size(); ++i) {
        auto loaded = resource::Traits<resource::TextureResource>::LoadFromBytes(
            first.Unwrap().plans[i].Bytes());
        ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
        const auto& texture = loaded.Unwrap();
        EXPECT_EQ(texture.GetFormat(), formats[i]);
        EXPECT_EQ(texture.GetMipLevels(), 3U);
        EXPECT_EQ(texture.GetByteSize(), 48U);
        EXPECT_EQ(*first.Unwrap().plans[i].bytes, *repeated.Unwrap().plans[i].bytes);
        for (std::uint32_t mip = 0; mip < 3; ++mip) {
            const auto size = 4U >> mip;
            auto decoded =
                texture_codec::DecodeImage({size, size, formats[i], texture.GetMipData(mip)});
            ASSERT_TRUE(decoded.IsOk()) << FormatError(decoded.GetError());
            // sRGB roles store the same code value, but sample it as linear light.
            const float expected = i == 0 || i == 3 ? .21586F : .50196F;
            EXPECT_NEAR(decoded.Unwrap()[0][0], expected, .015F) << i << ':' << mip;
        }
    }
    const auto profile = asset_importer::BuildImporterProfile("custom");
    EXPECT_NE(profile.find(texture_codec::kEncoderProfile), std::string::npos);
    EXPECT_NE(profile.find(texture_codec::kMaterialBc7Profile), std::string::npos);
}

TEST_F(MaterialTextureEncoding, ParallelJobsRetainOrderedWarningsAndArtifactBytes) {
    AddImage(32, 32, {std::byte{255}, std::byte{255}, std::byte{0}, std::byte{255}});
    auto secondImage = imported.embeddedTextures.front();
    secondImage.uri = "*1";
    secondImage.width = 31;
    secondImage.bytes.resize(31 * 32 * 4);
    imported.embeddedTextures.push_back(std::move(secondImage));
    auto& slot = imported.materialSlots.front();
    slot.albedoTextureUri = "*1";
    slot.normalTextureUri = "*0";
    slot.hasTransmission = true;
    auto next = slot;
    next.materialSlot = 1;
    next.albedoTextureUri = "*0";
    imported.materialSlots.push_back(next);

    const auto serial = Cook();
    ASSERT_TRUE(serial.IsOk()) << FormatError(serial.GetError());
    ASSERT_GE(serial.Unwrap().warnings.size(), 5U);
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.workerCount = 4}).IsOk());
    for (int trial = 0; trial < 3; ++trial) {
        const auto parallel = Cook(&jobs);
        ASSERT_TRUE(parallel.IsOk()) << FormatError(parallel.GetError());
        EXPECT_EQ(parallel.Unwrap().warnings, serial.Unwrap().warnings);
        ASSERT_EQ(parallel.Unwrap().plans.size(), serial.Unwrap().plans.size());
        ASSERT_EQ(parallel.Unwrap().assetInfos.size(), serial.Unwrap().assetInfos.size());
        for (std::size_t i = 0; i < serial.Unwrap().plans.size(); ++i) {
            EXPECT_EQ(*parallel.Unwrap().plans[i].bytes, *serial.Unwrap().plans[i].bytes);
            EXPECT_EQ(parallel.Unwrap().assetInfos[i].assetId,
                      serial.Unwrap().assetInfos[i].assetId);
            EXPECT_EQ(parallel.Unwrap().assetInfos[i].artifactId,
                      serial.Unwrap().assetInfos[i].artifactId);
        }
    }
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST_F(MaterialTextureEncoding, NonAlignedTopRemainsRgbaWithOneWarning) {
    AddImage(3, 4, {std::byte{64}, std::byte{128}, std::byte{192}, std::byte{255}});
    imported.materialSlots.front().albedoTextureUri = "*0";
    auto cooked = Cook();
    ASSERT_TRUE(cooked.IsOk()) << FormatError(cooked.GetError());
    ASSERT_EQ(cooked.Unwrap().warnings.size(), 1U);
    EXPECT_NE(cooked.Unwrap().warnings[0].find("3x4"), std::string::npos);
    auto texture = resource::Traits<resource::TextureResource>::LoadFromBytes(
        cooked.Unwrap().plans[0].Bytes());
    ASSERT_TRUE(texture.IsOk()) << FormatError(texture.GetError());
    EXPECT_EQ(texture.Unwrap().GetFormat(), resource::TextureFormat::R8G8B8A8_SRGB);
    EXPECT_EQ(texture.Unwrap().GetMipLevels(), 3U);
    EXPECT_EQ(texture.Unwrap().GetData()[0], std::byte{64});
}

TEST_F(MaterialTextureEncoding, NegativeNormalsAreNormalizedAndWarnedNotRejected) {
    AddImage(4, 4, {std::byte{255}, std::byte{255}, std::byte{0}, std::byte{255}});
    imported.materialSlots.front().normalTextureUri = "*0";
    auto cooked = Cook();
    ASSERT_TRUE(cooked.IsOk()) << FormatError(cooked.GetError());
    ASSERT_EQ(cooked.Unwrap().warnings.size(), 1U);
    EXPECT_NE(cooked.Unwrap().warnings[0].find("negative Z texels=16"), std::string::npos);
    EXPECT_NE(cooked.Unwrap().warnings[0].find("XY outside unit disk texels=16"),
              std::string::npos);
    auto texture = resource::Traits<resource::TextureResource>::LoadFromBytes(
        cooked.Unwrap().plans[0].Bytes());
    ASSERT_TRUE(texture.IsOk()) << FormatError(texture.GetError());
    auto decoded = texture_codec::DecodeImage(
        {4, 4, texture.Unwrap().GetFormat(), texture.Unwrap().GetMipData(0)});
    ASSERT_TRUE(decoded.IsOk()) << FormatError(decoded.GetError());
    EXPECT_NEAR(decoded.Unwrap()[0][0] * 2 - 1, .57735F, .015F);
    EXPECT_NEAR(decoded.Unwrap()[0][1] * 2 - 1, .57735F, .015F);
}

TEST_F(MaterialTextureEncoding, SrgbMipFilteringPrecedesBlockEncoding) {
    AddImage(4, 4, {std::byte{0}, std::byte{0}, std::byte{0}, std::byte{255}});
    auto& bytes = imported.embeddedTextures.front().bytes;
    for (std::size_t pixel = 0; pixel < 16; pixel += 2) {
        for (std::size_t c = 0; c < 3; ++c)
            bytes[pixel * 4 + c] = std::byte{255};
    }
    imported.materialSlots.front().albedoTextureUri = "*0";
    auto cooked = Cook();
    ASSERT_TRUE(cooked.IsOk()) << FormatError(cooked.GetError());
    auto texture = resource::Traits<resource::TextureResource>::LoadFromBytes(
        cooked.Unwrap().plans[0].Bytes());
    ASSERT_TRUE(texture.IsOk()) << FormatError(texture.GetError());
    auto decoded = texture_codec::DecodeImage(
        {1, 1, texture.Unwrap().GetFormat(), texture.Unwrap().GetMipData(2)});
    ASSERT_TRUE(decoded.IsOk()) << FormatError(decoded.GetError());
    EXPECT_NEAR(decoded.Unwrap()[0][0], .5F, .015F);
}
} // namespace

TEST_F(MaterialTextureEncoding, SharedImageKeepsBothAssetIdentitiesAndTheSamePayload) {
    AddImage(4, 4, {std::byte{180}, std::byte{100}, std::byte{40}, std::byte{255}});
    imported.materialSlots.front().albedoTextureUri = "*0";
    auto second = imported.materialSlots.front();
    second.materialSlot = 1;
    second.textureSampling[0].texCoord = 1;
    imported.materialSlots.push_back(second);
    auto cooked = Cook();
    ASSERT_TRUE(cooked.IsOk()) << FormatError(cooked.GetError());
    std::vector<const asset_importer::ProducedAssetInfo*> textures;
    std::vector<const asset_importer::SidecarWritePlan*> plans;
    for (const auto& asset : cooked.Unwrap().assetInfos)
        if (asset.kind == resource::asset_kind_ids::kBaseColorTexture)
            textures.push_back(&asset);
    for (const auto& plan : cooked.Unwrap().plans)
        if (plan.finalPath.extension() == ".ducttex")
            plans.push_back(&plan);
    ASSERT_EQ(textures.size(), 2U);
    ASSERT_EQ(plans.size(), 2U);
    EXPECT_NE(textures[0]->assetId, textures[1]->assetId);
    EXPECT_NE(textures[0]->artifactId, textures[1]->artifactId);
    EXPECT_NE(plans[0]->finalPath, plans[1]->finalPath);
    EXPECT_EQ(plans[0]->bytes, plans[1]->bytes);
}
