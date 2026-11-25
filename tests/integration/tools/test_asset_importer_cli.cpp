#include "engine/core/hash/sha256.h"
#include "engine/core/io/vfs.h"
#include "engine/core/math/packing.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/gpu_upload/mesh_upload.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "tests/shared/importer_project.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_database/project_asset_write_session.h"
#include "tools/asset_importer/environment_compression.h"
#include "tools/asset_importer/environment_import.h"
#include "tools/asset_importer/mesh_import.h"
#include "tools/asset_importer/texture_decode.h"
#include "tools/texture_codec/texture_codec.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include <cstdio>

#include <cstdlib>

#include <cstring>

#include <filesystem>

#include <fstream>

#include <span>
#include <stdexcept>

#include <string>

#include <utility>
#include <vector>

#ifdef _WIN32

#include <process.h>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else

#include <sys/wait.h>

#include <unistd.h>
#endif

namespace {

std::filesystem::path gImporterExe;

// Minimal .glb for testing
void WriteMinimalGlb(const std::filesystem::path& path) {
    std::string json = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)"
                       R"("nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":)"
                       R"({"POSITION":0},"indices":1}]}],"buffers":[{"byteLength":48}],)"
                       R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
                       R"({"buffer":0,"byteOffset":36,"byteLength":12}],"accessors":)"
                       R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
                       R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]})";
    while (json.size() % 4 != 0)
        json += ' ';

    std::vector<std::byte> bin(48);
    std::memset(&bin[0], 0, 12);
    float one = 1.0f;
    std::memcpy(&bin[12], &one, 4);
    std::memset(&bin[16], 0, 8);
    std::memset(&bin[24], 0, 4);
    std::memcpy(&bin[32], &one, 4);
    bin[36] = std::byte{0x00};
    bin[38] = std::byte{0x01};
    bin[40] = std::byte{0x02};

    std::vector<std::byte> glb;
    auto w32 = [&](std::uint32_t v) {
        glb.push_back(static_cast<std::byte>(v & 0xFF));
        glb.push_back(static_cast<std::byte>((v >> 8) & 0xFF));
        glb.push_back(static_cast<std::byte>((v >> 16) & 0xFF));
        glb.push_back(static_cast<std::byte>((v >> 24) & 0xFF));
    };
    w32(0x46546C67);
    w32(2);
    w32(12 + 8 + static_cast<std::uint32_t>(json.size()) + 8 + 48);
    w32(static_cast<std::uint32_t>(json.size()));
    w32(0x4E4F534A);
    for (char c : json)
        glb.push_back(static_cast<std::byte>(c));
    w32(48);
    w32(0x004E4942);
    glb.insert(glb.end(), bin.begin(), bin.end());

    std::ofstream f(path, std::ios::out | std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(glb.data()), static_cast<std::streamsize>(glb.size()));
}

auto ReadBinaryFile(const std::filesystem::path& path) -> std::vector<std::byte> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        ADD_FAILURE() << "Failed to open " << path.string();
        return {};
    }
    const auto size = file.tellg();
    if (size < 0) {
        ADD_FAILURE() << "Invalid file size for " << path.string();
        return {};
    }
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), size);
    if (!file.good()) {
        ADD_FAILURE() << "Failed to read " << path.string();
        return {};
    }
    return bytes;
}

// Generalized importer runner that accepts arbitrary arguments (after the
// executable name). Thin convenience overloads delegate to this.
auto RunImporter(std::span<const std::string> args) -> int {
#ifdef _WIN32
    std::vector<const char*> argv;
    argv.reserve(args.size() + 2);
    std::string exeStr = gImporterExe.string();
    std::string argv0 = "\"" + exeStr + "\"";
    argv.push_back(argv0.c_str());
    for (const auto& arg : args) {
        argv.push_back(arg.c_str());
    }
    argv.push_back(nullptr);
    return static_cast<int>(_spawnv(_P_WAIT, exeStr.c_str(), argv.data()));
#else
    std::vector<std::string> storage;
    storage.reserve(args.size() + 1);
    storage.push_back(gImporterExe.string());
    for (const auto& arg : args) {
        storage.push_back(arg);
    }

    std::vector<char*> argv;
    argv.reserve(storage.size() + 1);
    for (auto& value : storage) {
        argv.push_back(value.data());
    }
    argv.push_back(nullptr);

    const pid_t pid = fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        execv(storage[0].c_str(), argv.data());
        _exit(127);
    }

    int status = 0;
    if (waitpid(pid, &status, 0) < 0) {
        return -1;
    }
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    return status;
#endif
}

// Thin wrapper for the common --input/--output case.
auto RunImporter(const std::filesystem::path& input, const std::filesystem::path& output) -> int {
    const auto projectPath = duct::tests::CreateImporterProject(input.parent_path());
    return RunImporter(std::vector<std::string>{
        "--input", input.string(), "--output", output.string(), "--project", projectPath.string()});
}

auto ReadImportEnvironment(const char* name) -> std::string {
#ifdef _WIN32
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, name) != 0 || value == nullptr) {
        return {};
    }

    std::string result(value, length > 0 ? length - 1 : 0);
    std::free(value);
    return result;
#else
    const char* value = std::getenv(name);
    return value != nullptr ? std::string(value) : std::string{};
#endif
}

void WriteConstantHdr(const std::filesystem::path& path, std::array<unsigned char, 4> rgbe) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 2\n";
    for (unsigned pixel = 0; pixel < 4; ++pixel)
        file.write(reinterpret_cast<const char*>(rgbe.data()), rgbe.size());
    ASSERT_TRUE(file.good());
}

constexpr duct::render_assets::EnvironmentConvolutionParameters kSmallEnvironment{
    .envSize = 4,
    .irradianceSize = 1,
    .irradianceSamples = 16,
    .prefilterSize = 4,
    .prefilterSamples = 16};

class AssetImporterCli : public ::testing::Test {
  protected:
    void SetUp() override {
        const std::string importerExe = ReadImportEnvironment("DUCT_TEST_IMPORTER_EXE");
        ASSERT_FALSE(importerExe.empty())
            << "DUCT_TEST_IMPORTER_EXE must point to duct_asset_importer";

        gImporterExe = importerExe;
        ASSERT_TRUE(std::filesystem::exists(gImporterExe)) << gImporterExe.string();
    }
};

TEST(EnvironmentCompression, MatchesWholeFaceBc6hAcrossStripeAndPartialBlockBoundaries) {
    using namespace duct;
    using resource::TextureFormat;
    constexpr std::uint32_t extent = 67;
    constexpr auto fp16 = TextureFormat::R16G16B16A16_SFloat;
    constexpr auto bc6 = TextureFormat::BC6H_UFloat;
    constexpr auto faceBytes = std::size_t(extent) * extent * 8;
    resource::EnvironmentResourceDesc desc;
    desc.envCubemapSize = extent;
    desc.envCubemapMipLevels = 1;
    desc.irradianceSize = desc.prefilterSize = desc.prefilterMipLevels = 1;
    desc.irradiancePixels.resize(6 * 8);
    desc.prefilterPixels.resize(6 * 8);
    desc.envCubemapPixels.resize(6 * faceBytes);
    for (std::uint32_t face = 0; face < 6; ++face)
        for (std::uint32_t y = 0; y < extent; ++y)
            for (std::uint32_t x = 0; x < extent; ++x) {
                const std::array rgba{math::FloatToHalfBits(0.125F * float(face + 1)),
                                      math::FloatToHalfBits(0.0625F * float(x + 1)),
                                      math::FloatToHalfBits(0.03125F * float(y + 1)),
                                      math::FloatToHalfBits(1.F)};
                std::memcpy(desc.envCubemapPixels.data() + face * faceBytes +
                                (std::size_t(y) * extent + x) * 8,
                            rgba.data(), 8);
            }
    auto source = resource::CreateEnvironmentResource(std::move(desc));
    ASSERT_TRUE(source.IsOk()) << FormatError(source.GetError());
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.workerCount = 4}).IsOk());
    auto compressed =
        asset_importer::CompressEnvironment(source.Unwrap(), jobs, std::atomic_bool{});
    ASSERT_TRUE(jobs.Shutdown().IsOk());
    ASSERT_TRUE(compressed.IsOk()) << FormatError(compressed.GetError());
    const auto encoded = compressed.Unwrap().GetEnvCubemapData();
    const auto encodedFaceBytes = encoded.size() / 6;
    for (std::uint32_t face = 0; face < 6; ++face) {
        SCOPED_TRACE(face);
        auto reference = texture_codec::EncodeImage(
            {extent, extent, fp16,
             source.Unwrap().GetEnvCubemapData().subspan(face * faceBytes, faceBytes)},
            bc6);
        ASSERT_TRUE(reference.IsOk()) << FormatError(reference.GetError());
        ASSERT_EQ(reference.Unwrap().size(), encodedFaceBytes);
        const auto assembled = encoded.subspan(face * encodedFaceBytes, encodedFaceBytes);
        const auto mismatch = std::ranges::mismatch(assembled, reference.Unwrap());
        EXPECT_EQ(mismatch.in1 - assembled.begin(), static_cast<std::ptrdiff_t>(encodedFaceBytes));
    }
}

TEST_F(AssetImporterCli, HdrImportConvolvesAndPublishesCompleteRepeatBytes) {
    auto directory = duct::tests::TempDir::Create("environment_import");
    ASSERT_TRUE(directory.IsOk());
    const auto input = directory.Unwrap().Subpath("input.hdr");
    const auto output = directory.Unwrap().Subpath("output.ductenv");
    {
        std::ofstream file(input, std::ios::binary);
        file << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 2\n";
        const std::array<unsigned char, 4> rgbe{32, 64, 128, 131};
        for (unsigned pixel = 0; pixel < 4; ++pixel)
            file.write(reinterpret_cast<const char*>(rgbe.data()), rgbe.size());
    }
    // Cosine-convolved constant radiance (1,2,4) is pi*(1,2,4), stored in FP16.
    const std::array pixel{std::byte{0x48}, std::byte{0x42}, std::byte{0x48}, std::byte{0x46},
                           std::byte{0x48}, std::byte{0x4a}, std::byte{0},    std::byte{0x3c}};
    std::vector<std::byte> irradiance;
    for (unsigned face = 0; face < 6; ++face)
        irradiance.insert(irradiance.end(), pixel.begin(), pixel.end());
    const auto source = ReadBinaryFile(input);
    const auto compress = [&](const auto& destination) {
        const auto result = duct::asset_importer::ImportEnvironment(input, destination,
                                                                    {.envSize = 4,
                                                                     .irradianceSize = 1,
                                                                     .irradianceSamples = 128,
                                                                     .prefilterSize = 4,
                                                                     .prefilterSamples = 64});
        return result.IsOk() ? 0 : 1;
    };
    ASSERT_EQ(compress(output), 0);
    const auto first = ReadBinaryFile(output);
    auto loaded = duct::resource::Traits<duct::resource::EnvironmentResource>::LoadFromBytes(first);
    ASSERT_TRUE(loaded.IsOk()) << duct::FormatError(loaded.GetError());
    EXPECT_EQ(loaded.Unwrap().GetEnvCubemapFormat(), duct::resource::TextureFormat::BC6H_UFloat);
    EXPECT_EQ(loaded.Unwrap().GetPrefilterFormat(), duct::resource::TextureFormat::BC6H_UFloat);
    EXPECT_EQ(loaded.Unwrap().GetEnvCubemapData().size(), 6 * 3 * 16);
    EXPECT_EQ(loaded.Unwrap().GetPrefilterData().size(), 6 * 3 * 16);
    EXPECT_TRUE(std::ranges::equal(loaded.Unwrap().GetIrradianceData(), irradiance));
    for (const auto blob :
         {loaded.Unwrap().GetEnvCubemapData(), loaded.Unwrap().GetPrefilterData()}) {
        for (unsigned face = 0; face < 6; ++face) {
            for (unsigned mip = 0; mip < 3; ++mip) {
                const auto extent = 4U >> mip;
                auto decoded = duct::texture_codec::DecodeImage(
                    {extent, extent, duct::resource::TextureFormat::BC6H_UFloat,
                     blob.subspan((face * 3 + mip) * 16, 16)});
                ASSERT_TRUE(decoded.IsOk());
                for (const auto& rgba : decoded.Unwrap()) {
                    EXPECT_NEAR(rgba[0], 1.0F, .02F);
                    EXPECT_NEAR(rgba[1], 2.0F, .04F);
                    EXPECT_NEAR(rgba[2], 4.0F, .08F);
                }
            }
        }
    }
    ASSERT_EQ(compress(output), 0);
    EXPECT_EQ(ReadBinaryFile(output), first);
    EXPECT_NE(compress(input), 0);
    EXPECT_EQ(ReadBinaryFile(input), source);
    auto metadata = output;
    metadata += ".meta.json";
    const auto metadataBytes = ReadBinaryFile(metadata);
    auto metadataText =
        std::string(reinterpret_cast<const char*>(metadataBytes.data()), metadataBytes.size());
    EXPECT_NE(metadataText.find("\"env_mips\": 3"), std::string::npos);
    EXPECT_NE(metadataText.find("\"encoder_profile\":"), std::string::npos);
    // Matching HDR provenance retains attribution through the relocated sidecar IO.
    metadataText.insert(
        metadataText.rfind('}'),
        ", \"source_url\": \"https://example.com/hdr\", \"source_license\": \"CC0\"");
    {
        std::ofstream file(metadata);
        file << metadataText;
    }
    ASSERT_EQ(compress(output), 0);
    const auto attributedBytes = ReadBinaryFile(metadata);
    const std::string attributed(reinterpret_cast<const char*>(attributedBytes.data()),
                                 attributedBytes.size());
    EXPECT_NE(attributed.find("https://example.com/hdr"), std::string::npos);
    EXPECT_NE(attributed.find("CC0"), std::string::npos);
    EXPECT_EQ(ReadBinaryFile(output), first);
    // Corrupt sidecars fail before replacing an already published environment.
    {
        std::ofstream file(metadata);
        file << "not JSON";
    }
    EXPECT_NE(compress(output), 0);
    EXPECT_EQ(ReadBinaryFile(output), first);
    {
        std::ofstream file(metadata);
        file << attributed;
    }
    // A failed decode must not overwrite the last complete output.
    {
        std::ofstream file(input, std::ios::binary);
        file << "broken";
    }
    EXPECT_NE(compress(output), 0);
    EXPECT_EQ(ReadBinaryFile(output), first);
    EXPECT_NE(RunImporter(std::vector<std::string>{"--import-environment", input.string(),
                                                   "--output", output.string()}),
              0);
    EXPECT_EQ(ReadBinaryFile(output), first);
    EXPECT_TRUE(std::filesystem::is_regular_file(metadata));
}

TEST_F(AssetImporterCli, HdrHeaderOverDecodedBudgetIsRejectedBeforePixelDecode) {
    const std::string header = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 4096 +X 8192\n";
    auto result =
        duct::asset_importer::DecodeHdrMemory(std::as_bytes(std::span{header}), "oversized.hdr");
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    // No pixel payload exists. A load-first implementation reports decode failure instead.
    EXPECT_NE(result.GetError().Message().find("maximum supported size"), std::string_view::npos);
}

TEST_F(AssetImporterCli, HdrDecodeAndIdentityUseCapturedBytesAfterSourceReplacement) {
    auto directory = duct::tests::TempDir::Create("hdr_snapshot");
    ASSERT_TRUE(directory.IsOk());
    const auto input = directory.Unwrap().Subpath("input.hdr");
    WriteConstantHdr(input, {32, 64, 128, 131});
    duct::io::VFS vfs;
    ASSERT_TRUE(
        vfs.Mount({.virtualRoot = "/environment", .physicalRoot = directory.Unwrap().Path()})
            .IsOk());
    auto captured = vfs.ReadBinary("/environment/input.hdr");
    ASSERT_TRUE(captured.IsOk());
    const auto identity = duct::core::Sha256(captured.Unwrap());
    {
        std::ofstream file(input, std::ios::binary | std::ios::trunc);
        file << "replaced after capture";
    }
    auto decoded = duct::asset_importer::DecodeHdrMemory(captured.Unwrap(), "input.hdr");
    ASSERT_TRUE(decoded.IsOk()) << duct::FormatError(decoded.GetError());
    EXPECT_EQ(decoded.Unwrap().width, 2U);
    EXPECT_EQ(decoded.Unwrap().height, 2U);
    ASSERT_EQ(decoded.Unwrap().pixels.size(), 4U);
    EXPECT_FLOAT_EQ(decoded.Unwrap().pixels[0].x, 1);
    EXPECT_FLOAT_EQ(decoded.Unwrap().pixels[0].y, 2);
    EXPECT_FLOAT_EQ(decoded.Unwrap().pixels[0].z, 4);
    EXPECT_EQ(duct::core::Sha256(captured.Unwrap()), identity);
    EXPECT_NE(duct::core::Sha256(ReadBinaryFile(input)), identity);
}

TEST_F(AssetImporterCli, BrightRgbeImportStoresFiniteHalfAndBc6hAcrossAllFacesAndMips) {
    auto directory = duct::tests::TempDir::Create("hdr_bright");
    ASSERT_TRUE(directory.IsOk());
    const auto input = directory.Unwrap().Subpath("input.hdr");
    const auto output = directory.Unwrap().Subpath("output.ductenv");
    WriteConstantHdr(input, {137, 137, 137, 145});
    auto imported = duct::asset_importer::ImportEnvironment(input, output, kSmallEnvironment);
    ASSERT_TRUE(imported.IsOk()) << duct::FormatError(imported.GetError());
    EXPECT_EQ(imported.Unwrap().bytes, std::filesystem::file_size(output));
    auto loaded = duct::resource::Traits<duct::resource::EnvironmentResource>::LoadFromBytes(
        ReadBinaryFile(output));
    ASSERT_TRUE(loaded.IsOk()) << duct::FormatError(loaded.GetError());
    const auto& environment = loaded.Unwrap();
    for (const auto blob : {environment.GetEnvCubemapData(), environment.GetPrefilterData()})
        for (unsigned face = 0; face < 6; ++face)
            for (unsigned mip = 0; mip < 3; ++mip) {
                auto decoded = duct::texture_codec::DecodeImage(
                    {4U >> mip, 4U >> mip, duct::resource::TextureFormat::BC6H_UFloat,
                     blob.subspan((face * 3 + mip) * 16, 16)});
                ASSERT_TRUE(decoded.IsOk()) << duct::FormatError(decoded.GetError());
                for (const auto& rgba : decoded.Unwrap())
                    for (unsigned channel = 0; channel < 3; ++channel)
                        EXPECT_FLOAT_EQ(rgba[channel], 65504.F);
            }
    const auto irradiance = environment.GetIrradianceData();
    for (std::size_t offset = 0; offset < irradiance.size(); offset += 8) {
        std::array<std::uint16_t, 4> half;
        std::memcpy(half.data(), irradiance.data() + offset, 8);
        for (unsigned channel = 0; channel < 3; ++channel)
            EXPECT_FLOAT_EQ(duct::math::HalfBitsToFloat(half[channel]), 65504.F);
    }
}

TEST_F(AssetImporterCli, EnvironmentRetryRecoversPairBeforeReadingSourceAttribution) {
    using namespace duct;
    auto directory = tests::TempDir::Create("environment_pair_recovery");
    ASSERT_TRUE(directory.IsOk());
    const auto input = directory.Unwrap().Subpath("input.hdr");
    const auto output = directory.Unwrap().Subpath("output.ductenv");
    auto metadata = output;
    metadata += ".meta.json";
    WriteConstantHdr(input, {32, 64, 128, 131});
    ASSERT_TRUE(asset_importer::ImportEnvironment(input, output, kSmallEnvironment).IsOk());
    const auto originalOutput = ReadBinaryFile(output);
    const auto metadataBytes = ReadBinaryFile(metadata);
    std::string attributed(reinterpret_cast<const char*>(metadataBytes.data()),
                           metadataBytes.size());
    attributed.insert(attributed.rfind('}'), ", \"source_url\": \"https://example.com/source\"");
    {
        std::ofstream file(metadata);
        file << attributed;
    }
    auto acquired = asset_database::WriteSession::Begin(directory.Unwrap().Path());
    ASSERT_TRUE(acquired.IsOk());
    auto writer = std::move(acquired).Unwrap();
    auto beforeOutput = writer->CaptureBeforeHash(output.filename());
    auto beforeMetadata = writer->CaptureBeforeHash(metadata.filename());
    ASSERT_TRUE(beforeOutput.IsOk());
    ASSERT_TRUE(beforeMetadata.IsOk());
    const std::array updates{
        asset_database::FileUpdate{
            output.filename(), std::vector{std::byte{1}}, {}, beforeOutput.Unwrap()},
        asset_database::FileUpdate{
            metadata.filename(), std::vector{std::byte{'!'}}, {}, beforeMetadata.Unwrap()}};
    const std::atomic_bool cancelled = false;
    EXPECT_THROW((void)writer->Commit(
                     updates, cancelled, {}, {},
                     [](asset_database::CommitStage stage, std::size_t index) {
                         if (stage == asset_database::CommitStage::FilePublished && index == 1)
                             throw std::runtime_error("interrupted before the pair commit marker");
                     }),
                 std::runtime_error);
    writer.reset();
    auto retried = asset_importer::ImportEnvironment(input, output, kSmallEnvironment);
    ASSERT_TRUE(retried.IsOk()) << FormatError(retried.GetError());
    EXPECT_EQ(ReadBinaryFile(output), originalOutput);
    const auto recovered = ReadBinaryFile(metadata);
    const std::string recoveredText(reinterpret_cast<const char*>(recovered.data()),
                                    recovered.size());
    EXPECT_NE(recoveredText.find("https://example.com/source"), std::string::npos);
    EXPECT_FALSE(
        std::filesystem::exists(directory.Unwrap().Subpath(".duct/asset-transaction.json")));
}

#ifdef _WIN32
TEST_F(AssetImporterCli, SecondFileReplaceFailureRestoresPairAndNextImportSucceeds) {
    using namespace duct;
    auto directory = tests::TempDir::Create("environment_pair_failure");
    ASSERT_TRUE(directory.IsOk());
    const auto input = directory.Unwrap().Subpath("input.hdr");
    const auto output = directory.Unwrap().Subpath("output.ductenv");
    auto metadata = output;
    metadata += ".meta.json";
    WriteConstantHdr(input, {32, 64, 128, 131});
    ASSERT_TRUE(asset_importer::ImportEnvironment(input, output, kSmallEnvironment).IsOk());
    const auto originalOutput = ReadBinaryFile(output);
    const auto originalMetadata = ReadBinaryFile(metadata);
    WriteConstantHdr(input, {32, 64, 128, 132});
    // Allow reads but deny atomic replacement of the second file.
    const auto held = CreateFileW(metadata.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    ASSERT_NE(held, INVALID_HANDLE_VALUE);
    auto failed = asset_importer::ImportEnvironment(input, output, kSmallEnvironment);
    EXPECT_TRUE(CloseHandle(held));
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(ReadBinaryFile(output), originalOutput);
    EXPECT_EQ(ReadBinaryFile(metadata), originalMetadata);
    EXPECT_FALSE(
        std::filesystem::exists(directory.Unwrap().Subpath(".duct/asset-transaction.json")));
    auto retried = asset_importer::ImportEnvironment(input, output, kSmallEnvironment);
    ASSERT_TRUE(retried.IsOk()) << FormatError(retried.GetError());
    EXPECT_NE(ReadBinaryFile(output), originalOutput);
    EXPECT_NE(ReadBinaryFile(metadata), originalMetadata);
}
#endif

// Test: execute the CLI, then verify .ductmesh output.
TEST_F(AssetImporterCli, CliImportThenWriteLoadRoundtrip) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test.glb";
    auto outputPath = tempDir / "test.ductmesh";
    WriteMinimalGlb(glbPath);

    const int exitCode = RunImporter(glbPath, outputPath);
    ASSERT_TRUE(exitCode == 0);
    ASSERT_TRUE(std::filesystem::exists(outputPath));
    ASSERT_TRUE(std::filesystem::exists(tempDir / ".duct" / "assets.json"));

    auto bytes = ReadBinaryFile(outputPath);
    auto loadResult = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadResult.IsOk());
}

TEST_F(AssetImporterCli, NoLightmapUvProducesStaticGeometryWithoutAtlas) {
    const auto directory = duct::tests::TempDir::Create("importer_no_uv").Unwrap();
    const auto glb = directory.Subpath("triangle.glb");
    const auto meshPath = directory.Subpath("triangle.ductmesh");
    WriteMinimalGlb(glb);
    const auto project = duct::tests::CreateImporterProject(directory.Path());
    ASSERT_EQ(
        RunImporter(std::vector<std::string>{"--input", glb.string(), "--output", meshPath.string(),
                                             "--project", project.string(), "--no-lightmap-uv"}),
        0);
    const auto mesh = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(
        ReadBinaryFile(meshPath));
    ASSERT_TRUE(mesh.IsOk()) << duct::FormatError(mesh.GetError());
    for (const auto& vertex : mesh.Unwrap().GetVertices())
        EXPECT_EQ(vertex.texCoord1, duct::math::float2{});
}

TEST_F(AssetImporterCli, BenchmarkArtifactsLoadAndDecodeEveryTextureMip) {
    using namespace duct;
    const auto root = ReadImportEnvironment("DUCT_TEST_IMPORT_BENCH_ROOT");
    if (root.empty())
        GTEST_SKIP() << "Set DUCT_TEST_IMPORT_BENCH_ROOT to the isolated import benchmark";
    for (const auto* name : {"part2", "base", "trees", "raw"}) {
        SCOPED_TRACE(name);
        const auto path = std::filesystem::path{root} / ("after-" + std::string(name)) / "Content";
        const auto meshPath = path / (std::string(name) + ".ductmesh");
        ASSERT_TRUE(std::filesystem::is_regular_file(meshPath));
        {
            const auto mesh =
                resource::Traits<resource::MeshResource>::LoadFromBytes(ReadBinaryFile(meshPath));
            ASSERT_TRUE(mesh.IsOk()) << FormatError(mesh.GetError());
            const auto validated = resource::ValidateMeshAsset(mesh.Unwrap());
            ASSERT_TRUE(validated.IsOk()) << FormatError(validated.GetError());
        }
        std::size_t textures = 0, blocks = 0;
        for (const auto& file : std::filesystem::directory_iterator(path)) {
            if (file.path().extension() != ".ducttex")
                continue;
            SCOPED_TRACE(file.path().filename().string());
            ++textures;
            const auto decoded = resource::Traits<resource::TextureResource>::LoadFromBytes(
                ReadBinaryFile(file.path()));
            ASSERT_TRUE(decoded.IsOk()) << FormatError(decoded.GetError());
            const auto& texture = decoded.Unwrap();
            if (!resource::TextureFormatBlockLayout(texture.GetFormat()).compressed)
                continue;
            for (std::uint32_t level = 0; level < texture.GetMipLevels(); ++level) {
                const auto width = std::max(1U, texture.GetWidth() >> level);
                const auto height = std::max(1U, texture.GetHeight() >> level);
                const auto pixels = texture_codec::DecodeImage(
                    {width, height, texture.GetFormat(), texture.GetMipData(level)});
                ASSERT_TRUE(pixels.IsOk()) << FormatError(pixels.GetError());
                EXPECT_EQ(pixels.Unwrap().size(), std::size_t(width) * height);
                ++blocks;
            }
        }
        EXPECT_GT(textures, 0U);
        EXPECT_GT(blocks, 0U);
        std::printf("[import validation] %s: %zu textures, %zu decoded BC mip levels\n", name,
                    textures, blocks);
    }
}

// Test: output overwrite refusal through the real CLI.
TEST_F(AssetImporterCli, OverwriteRefusal) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test.glb";
    auto outputPath = tempDir / "output.ductmesh";
    WriteMinimalGlb(glbPath);

    // Create a dummy existing file
    {
        std::ofstream f(outputPath);
        f << "existing";
    }

    const int exitCode = RunImporter(glbPath, outputPath);
    ASSERT_TRUE(exitCode != 0);

    std::ifstream existing(outputPath);
    std::string content;
    existing >> content;
    ASSERT_TRUE(content == "existing");
}

// Reimport publishes a new artifact generation.
TEST_F(AssetImporterCli, ForcePublishesAnotherGeneration) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test_force.glb";
    auto outputPath = tempDir / "output_force.ductmesh";
    WriteMinimalGlb(glbPath);

    // Create a dummy existing file
    {
        std::ofstream f(outputPath);
        f << "existing";
    }

    const auto projectPath = duct::tests::CreateImporterProject(tempDir);
    const int exitCode = RunImporter(
        std::vector<std::string>{"--input", glbPath.string(), "--output", outputPath.string(),
                                 "--project", projectPath.string(), "--force"});
    ASSERT_TRUE(exitCode == 0);
    ASSERT_TRUE(std::filesystem::exists(outputPath));

    auto originalBytes = ReadBinaryFile(outputPath);
    EXPECT_EQ(
        std::string(reinterpret_cast<const char*>(originalBytes.data()), originalBytes.size()),
        "existing");
    auto database = duct::asset_database::LoadOrCreateDatabase(tempDir);
    ASSERT_TRUE(database.IsOk());
    std::filesystem::path publishedPath;
    for (const auto& entry : database.Unwrap().GetEntries())
        if (entry.kind == duct::resource::asset_kind_ids::kMesh)
            publishedPath = tempDir / entry.latestOutputPath;
    ASSERT_FALSE(publishedPath.empty());
    EXPECT_NE(outputPath, publishedPath);
    auto bytes = ReadBinaryFile(publishedPath);
    auto loadResult = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadResult.IsOk());
}

// Test: --help and -h return 0.
TEST_F(AssetImporterCli, HelpFlag) {
    const int exitCodeLong = RunImporter(std::vector<std::string>{"--help"});
    ASSERT_TRUE(exitCodeLong == 0);

    const int exitCodeShort = RunImporter(std::vector<std::string>{"-h"});
    ASSERT_TRUE(exitCodeShort == 0);
}

// Test: -i / -o short options still work.
TEST_F(AssetImporterCli, ShortOptions) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test_short.glb";
    auto outputPath = tempDir / "output_short.ductmesh";
    WriteMinimalGlb(glbPath);

    const auto projectPath = duct::tests::CreateImporterProject(tempDir);
    const int exitCode = RunImporter(std::vector<std::string>{
        "-i", glbPath.string(), "-o", outputPath.string(), "--project", projectPath.string()});
    ASSERT_TRUE(exitCode == 0);
    ASSERT_TRUE(std::filesystem::exists(outputPath));
}

// Test: .fbx output extension is rejected.
TEST_F(AssetImporterCli, WrongOutputExtension) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test_wrong_ext.glb";
    auto outputPath = tempDir / "output.fbx";
    WriteMinimalGlb(glbPath);

    const int exitCode = RunImporter(glbPath, outputPath);
    ASSERT_TRUE(exitCode != 0);
    ASSERT_TRUE(!std::filesystem::exists(outputPath));
}

// Test: --input without a following value fails.
TEST_F(AssetImporterCli, MissingValueForInput) {
    const int exitCode = RunImporter(std::vector<std::string>{"--input"});
    ASSERT_TRUE(exitCode != 0);
}

// Test: project ownership is required for stable AssetId assignment.
TEST_F(AssetImporterCli, MissingProjectPath) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test_missing_db.glb";
    auto outputPath = tempDir / "output.ductmesh";
    WriteMinimalGlb(glbPath);

    const int exitCode = RunImporter(
        std::vector<std::string>{"--input", glbPath.string(), "--output", outputPath.string()});
    ASSERT_TRUE(exitCode != 0);
    ASSERT_TRUE(!std::filesystem::exists(outputPath));
}

// Test: the project path must identify an existing project manifest.
TEST_F(AssetImporterCli, InvalidProjectPath) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test_invalid_project.glb";
    auto outputPath = tempDir / "output.ductmesh";
    WriteMinimalGlb(glbPath);

    const int exitCode = RunImporter(
        std::vector<std::string>{"--input", glbPath.string(), "--output", outputPath.string(),
                                 "--project", (tempDir / "missing.ductproj").string()});
    ASSERT_TRUE(exitCode != 0);
    ASSERT_TRUE(!std::filesystem::exists(outputPath));
}

// Test: unsupported extension fails through the real CLI.
TEST_F(AssetImporterCli, UnsupportedExtension) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto inputPath = tempDir / "test.fbx";
    auto outputPath = tempDir / "output.ductmesh";
    {
        std::ofstream f(inputPath);
        f << "unsupported";
    }

    const int exitCode = RunImporter(inputPath, outputPath);
    ASSERT_TRUE(exitCode != 0);
    ASSERT_TRUE(!std::filesystem::exists(outputPath));
}

// Test: missing input path fails through the real CLI.
TEST_F(AssetImporterCli, MissingInputPath) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto inputPath = tempDir / "missing.gltf";
    auto outputPath = tempDir / "output.ductmesh";

    const int exitCode = RunImporter(inputPath, outputPath);
    ASSERT_TRUE(exitCode != 0);
    ASSERT_TRUE(!std::filesystem::exists(outputPath));
}

// Test B1: Import GLB via CLI → load .ductmesh through ResourceRegistry.
TEST_F(AssetImporterCli, CliImportedDuctMeshLoadsThroughResourceRegistry) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test.glb";
    auto outputPath = tempDir / "out.ductmesh";
    WriteMinimalGlb(glbPath);

    // 1. Run CLI importer.
    const int exitCode = RunImporter(glbPath, outputPath);
    ASSERT_TRUE(exitCode == 0);
    ASSERT_TRUE(std::filesystem::exists(outputPath));

    // 2. Create VFS, mount temp dir.
    duct::io::VFS vfs;
    {
        duct::io::MountDesc mount;
        mount.virtualRoot = "/test/";
        mount.physicalRoot = tempDir;
        auto mountResult = vfs.Mount(mount);
        ASSERT_TRUE(mountResult.IsOk());
    }

    // 3. ResourceRegistry::Load<MeshResource>
    duct::resource::Registry registry(vfs);
    auto loadResult = registry.Load<duct::resource::MeshResource>("/test/out.ductmesh");
    ASSERT_TRUE(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    auto getResult = registry.Get<duct::resource::MeshResource>(handle);
    ASSERT_TRUE(getResult.IsOk());
    auto& mesh = std::move(getResult).Unwrap().get();

    // 4. Assert: vertexCount>0, indexCount>0, submeshCount>0, AABB valid.
    ASSERT_TRUE(mesh.GetVertexCount() > 0);
    ASSERT_TRUE(mesh.GetIndexCount() > 0);
    ASSERT_TRUE(mesh.GetSubMeshes().size() > 0);
    const auto& bb = mesh.GetBoundingBox();
    ASSERT_TRUE(bb.min.x <= bb.max.x);
    ASSERT_TRUE(bb.min.y <= bb.max.y);
    ASSERT_TRUE(bb.min.z <= bb.max.z);
}

// Test B2: Same as B1 but also calls ValidateMeshForUpload.
TEST_F(AssetImporterCli, CliImportedMeshPassesValidateForUpload) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test.glb";
    auto outputPath = tempDir / "out.ductmesh";
    WriteMinimalGlb(glbPath);

    // 1. Run CLI importer.
    const int exitCode = RunImporter(glbPath, outputPath);
    ASSERT_TRUE(exitCode == 0);
    ASSERT_TRUE(std::filesystem::exists(outputPath));

    // 2. Create VFS, mount temp dir.
    duct::io::VFS vfs;
    {
        duct::io::MountDesc mount;
        mount.virtualRoot = "/test/";
        mount.physicalRoot = tempDir;
        auto mountResult = vfs.Mount(mount);
        ASSERT_TRUE(mountResult.IsOk());
    }

    // 3. ResourceRegistry::Load<MeshResource>
    duct::resource::Registry registry(vfs);
    auto loadResult = registry.Load<duct::resource::MeshResource>("/test/out.ductmesh");
    ASSERT_TRUE(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    auto getResult = registry.Get<duct::resource::MeshResource>(handle);
    ASSERT_TRUE(getResult.IsOk());
    auto& mesh = std::move(getResult).Unwrap().get();

    // 4. ValidateMeshForUpload.
    auto validateResult = duct::gpu_upload::ValidateMeshForUpload(mesh);
    ASSERT_TRUE(validateResult.IsOk());

    // 5. Assert all expected properties.
    ASSERT_TRUE(mesh.GetVertexCount() > 0);
    ASSERT_TRUE(mesh.GetIndexCount() > 0);
    ASSERT_TRUE(mesh.GetSubMeshes().size() > 0);
    const auto& bb = mesh.GetBoundingBox();
    ASSERT_TRUE(bb.min.x <= bb.max.x);
    ASSERT_TRUE(bb.min.y <= bb.max.y);
    ASSERT_TRUE(bb.min.z <= bb.max.z);
}

} // namespace
