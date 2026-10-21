#include "environment_import.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/io/vfs.h"
#include "engine/jobs/job_system.h"
#include "environment_compression.h"
#include "material_asset_output.h"
#include "texture_decode.h"

#include <chrono>
#include <fstream>
#include <nlohmann/json.hpp>

namespace duct::asset_importer {
auto ImportEnvironment(const std::filesystem::path& input, const std::filesystem::path& output,
                       const render_assets::EnvironmentConvolutionParameters& parameters)
    -> Result<EnvironmentImportReport> {
    using namespace duct;
    std::error_code ec;
    const auto source = std::filesystem::weakly_canonical(input, ec);
    if (ec)
        return Result<EnvironmentImportReport>::Err(ErrorCode::InvalidPath, ec.message(),
                                                    ErrorSubsystem::Tooling);
    const auto destination = std::filesystem::weakly_canonical(output, ec);
    if (ec)
        return Result<EnvironmentImportReport>::Err(ErrorCode::InvalidPath, ec.message(),
                                                    ErrorSubsystem::Tooling);
    const bool sameFile = std::filesystem::equivalent(source, destination, ec);
    // A destination that does not exist yet is expected; canonical paths still catch aliases.
    if (ec && ec != std::errc::no_such_file_or_directory)
        return Result<EnvironmentImportReport>::Err(ErrorCode::InvalidPath, ec.message(),
                                                    ErrorSubsystem::Tooling);
    if (source == destination || sameFile)
        return Result<EnvironmentImportReport>::Err(
            ErrorCode::InvalidPath, "Environment input and output paths must differ",
            ErrorSubsystem::Tooling);
    if (source.extension().string() != ".hdr" || destination.extension().string() != ".ductenv")
        return Result<EnvironmentImportReport>::Err(
            ErrorCode::InvalidPath, "Environment import requires .hdr input and .ductenv output",
            ErrorSubsystem::Tooling);
    io::VFS vfs;
    DUCT_TRY(vfs.Mount({.virtualRoot = "/environment", .physicalRoot = source.parent_path()}));
    DUCT_TRY_ASSIGN(auto sourceName, io::PathToUtf8(source.filename()));
    DUCT_TRY_ASSIGN(auto bytes, vfs.ReadBinary("/environment/" + sourceName));
    const auto inputHash = core::FormatSha256Hex(core::Sha256(bytes));
    auto metadataPath = destination;
    metadataPath += ".meta.json";
    nlohmann::ordered_json previousMetadata;
    if (std::filesystem::exists(metadataPath, ec)) {
        std::ifstream metadataFile(metadataPath);
        previousMetadata = nlohmann::ordered_json::parse(metadataFile, nullptr, false);
        if (!previousMetadata.is_object())
            return Result<EnvironmentImportReport>::Err(ErrorCode::InvalidData,
                                                        "Environment metadata is not a JSON object",
                                                        ErrorSubsystem::Tooling);
    }
    if (ec)
        return Result<EnvironmentImportReport>::Err(ErrorCode::InvalidPath, ec.message(),
                                                    ErrorSubsystem::Tooling);
    const auto readBegin = std::chrono::steady_clock::now();
    DUCT_TRY_ASSIGN(auto sourceRadiance, asset_importer::DecodeHdrFile(source));
    const auto readSeconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - readBegin).count();
    jobs::JobSystem jobs;
    DUCT_TRY(jobs.Initialize({}));
    const std::atomic_bool cancelled = false;
    double convolutionSeconds = 0, encodeSeconds = 0;
    auto compressed = [&]() -> Result<resource::EnvironmentResource> {
        const auto begin = std::chrono::steady_clock::now();
        DUCT_TRY_ASSIGN(auto convolved, render_assets::ConvolveEnvironment(
                                            sourceRadiance, parameters, jobs, cancelled));
        convolutionSeconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
        DUCT_TRY_ASSIGN(auto environment,
                        resource::CreateEnvironmentResource(std::move(convolved)));
        const auto encodeBegin = std::chrono::steady_clock::now();
        auto result = asset_importer::CompressEnvironment(environment, jobs);
        encodeSeconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - encodeBegin).count();
        return result;
    }();
    auto stopped = jobs.Shutdown();
    if (compressed.IsErr()) {
        auto error = std::move(compressed).TakeError();
        if (stopped.IsErr())
            error = std::move(error).WithRelated(std::move(stopped).TakeError());
        return Result<EnvironmentImportReport>::Err(std::move(error));
    }
    DUCT_TRY(stopped);
    DUCT_TRY_ASSIGN(auto encoded, resource::WriteEnvironmentToBytes(compressed.Unwrap()));
    std::filesystem::create_directories(destination.parent_path(), ec);
    if (ec)
        return Result<EnvironmentImportReport>::Err(ErrorCode::InvalidPath, ec.message(),
                                                    ErrorSubsystem::Tooling);
    const auto workingDirectory = std::filesystem::current_path(ec);
    if (ec)
        return Result<EnvironmentImportReport>::Err(ErrorCode::InvalidPath, ec.message(),
                                                    ErrorSubsystem::Tooling);
    const auto metadataName = [&](const std::filesystem::path& path) {
        const auto relative = path.lexically_relative(workingDirectory);
        return io::PathToGenericUtf8(!relative.empty() && *relative.begin() != ".." ? relative
                                                                                    : path);
    };
    DUCT_TRY_ASSIGN(auto inputName, metadataName(source));
    DUCT_TRY_ASSIGN(auto outputName, metadataName(destination));
    const auto profile = asset_importer::BuildImporterProfile(
        "environment.ductenv.v2.env-bc6h.irr-rgba16f.prefilter-bc6h");
    nlohmann::ordered_json metadata{
        {"tool", "duct_asset_importer --import-environment"},
        {"baker_version", "ductenv-cpu-ibl-v3"},
        {"input", inputName},
        {"input_sha256", inputHash},
        {"output", outputName},
        {"output_sha256", core::FormatSha256Hex(core::Sha256(encoded))},
        {"format",
         {{"magic", "DENV"},
          {"version", 2},
          {"payload_layout", "face-major mip chains"},
          {"segment_formats",
           {{"env", "BC6H_UF16"}, {"irradiance", "RGBA16F"}, {"prefilter", "BC6H_UF16"}}}}},
        {"parameters",
         {{"env_size", parameters.envSize},
          {"env_mips", compressed.Unwrap().GetEnvCubemapMipLevels()},
          {"irradiance_size", parameters.irradianceSize},
          {"irradiance_samples", parameters.irradianceSamples},
          {"prefilter_size", parameters.prefilterSize},
          {"prefilter_mips", compressed.Unwrap().GetPrefilterMipLevels()},
          {"prefilter_samples", parameters.prefilterSamples}}},
        {"encoder_profile", profile}};
    // Keep supplied source attribution only when it still describes the identical HDR input.
    if (previousMetadata.contains("input_sha256") && previousMetadata["input_sha256"] == inputHash)
        for (const auto key : {"source_url", "source_license"})
            if (previousMetadata.contains(key) && previousMetadata[key].is_string())
                metadata[key] = previousMetadata[key];
    const auto metadataText = metadata.dump(2) + "\n";
    DUCT_TRY(io::WriteBinaryFileAtomic(destination, encoded));
    DUCT_TRY(io::WriteTextFileAtomic(metadataPath, metadataText));
    return Result<EnvironmentImportReport>::Ok({.encoderProfile = profile,
                                                .hdrReadSeconds = readSeconds,
                                                .convolutionSeconds = convolutionSeconds,
                                                .encodeSeconds = encodeSeconds,
                                                .bytes = encoded.size()});
}
} // namespace duct::asset_importer
