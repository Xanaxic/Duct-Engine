#include "environment_import.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/jobs/job_system.h"
#include "environment_compression.h"
#include "material_asset_output.h"
#include "texture_decode.h"
#include "tools/asset_database/project_asset_write_session.h"
#include "tools/asset_manifest_io/environment_metadata.h"

#include <array>
#include <chrono>
#include <limits>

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
    const auto readBegin = std::chrono::steady_clock::now();
    DUCT_TRY_ASSIGN(auto sourceRadiance, asset_importer::DecodeHdrMemory(bytes, sourceName));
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
    // Recover the previous pair before inspecting attribution. This standalone producer admits
    // large outputs explicitly; ordinary project writers retain their default byte budget.
    DUCT_TRY_ASSIGN(auto writer,
                    asset_database::WriteSession::Begin(destination.parent_path(),
                                                        std::numeric_limits<std::uint64_t>::max()));
    DUCT_TRY_ASSIGN(auto attribution,
                    asset_manifest_io::ReadEnvironmentSourceAttribution(metadataPath, inputHash));
    DUCT_TRY_ASSIGN(auto beforeOutput, writer->CaptureBeforeHash(destination.filename()));
    DUCT_TRY_ASSIGN(auto beforeMetadata, writer->CaptureBeforeHash(metadataPath.filename()));
    const auto metadata = asset_manifest_io::SerializeEnvironmentMetadata(
        {.input = inputName,
         .inputSha256 = inputHash,
         .output = outputName,
         .outputSha256 = core::FormatSha256Hex(core::Sha256(encoded)),
         .encoderProfile = profile,
         .envSize = parameters.envSize,
         .envMips = compressed.Unwrap().GetEnvCubemapMipLevels(),
         .irradianceSize = parameters.irradianceSize,
         .irradianceSamples = parameters.irradianceSamples,
         .prefilterSize = parameters.prefilterSize,
         .prefilterMips = compressed.Unwrap().GetPrefilterMipLevels(),
         .prefilterSamples = parameters.prefilterSamples},
        attribution);
    const auto metadataBytes = std::as_bytes(std::span{metadata});
    const auto encodedBytes = encoded.size();
    const std::array updates{
        asset_database::FileUpdate{destination.filename(), std::move(encoded), {}, beforeOutput},
        asset_database::FileUpdate{
            metadataPath.filename(),
            std::vector<std::byte>{metadataBytes.begin(), metadataBytes.end()},
            {},
            beforeMetadata}};
    DUCT_TRY_ASSIGN(auto outcome, writer->Commit(updates, cancelled));
    if (!outcome.cleanupDiagnostic.empty())
        DUCT_LOG_WARN(log::Category{"EnvironmentImport"}, "%s", outcome.cleanupDiagnostic.c_str());
    return Result<EnvironmentImportReport>::Ok({.encoderProfile = profile,
                                                .hdrReadSeconds = readSeconds,
                                                .convolutionSeconds = convolutionSeconds,
                                                .encodeSeconds = encodeSeconds,
                                                .bytes = encodedBytes});
}
} // namespace duct::asset_importer
