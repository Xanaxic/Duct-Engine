#include "environment_import.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/jobs/job_system.h"
#include "engine/resource/asset_kind_registry.h"
#include "engine/resource/resource_file_extensions.h"
#include "environment_compression.h"
#include "material_asset_output.h"
#include "project_asset_import.h"
#include "source_package.h"
#include "texture_decode.h"
#include "tools/asset_database/project_asset_write_session.h"
#include "tools/asset_manifest_io/environment_metadata.h"

#include <array>
#include <chrono>
#include <limits>

namespace duct::asset_importer {
namespace {

constexpr auto kEnvironmentEncoder = "environment.ductenv.v2.env-bc6h.irr-rgba16f.prefilter-bc6h";

auto BakeEnvironment(std::span<const std::byte> bytes, std::string_view sourceName,
                     const render_assets::EnvironmentConvolutionParameters& parameters,
                     jobs::JobSystem& jobs, const std::atomic_bool& cancelled,
                     EnvironmentImportReport& report) -> Result<resource::EnvironmentResource> {
    using Clock = std::chrono::steady_clock;
    const auto readBegin = Clock::now();
    DUCT_TRY_ASSIGN(auto radiance, DecodeHdrMemory(bytes, sourceName));
    const auto convolveBegin = Clock::now();
    report.hdrReadSeconds = std::chrono::duration<double>(convolveBegin - readBegin).count();
    DUCT_TRY_ASSIGN(auto faces,
                    render_assets::ConvolveEnvironment(radiance, parameters, jobs, cancelled));
    const auto encodeBegin = Clock::now();
    report.convolutionSeconds = std::chrono::duration<double>(encodeBegin - convolveBegin).count();
    DUCT_TRY_ASSIGN(auto environment, resource::CreateEnvironmentResource(std::move(faces)));
    auto result = CompressEnvironment(environment, jobs, cancelled);
    report.encodeSeconds = std::chrono::duration<double>(Clock::now() - encodeBegin).count();
    return result;
}

auto ReadHdr(const std::filesystem::path& path) -> Result<std::vector<std::byte>> {
    io::VFS vfs;
    DUCT_TRY(vfs.Mount({.virtualRoot = "/environment", .physicalRoot = path.parent_path()}));
    DUCT_TRY_ASSIGN(auto name, io::PathToUtf8(path.filename()));
    return vfs.ReadBinary("/environment/" + name);
}

} // namespace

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
    DUCT_TRY_ASSIGN(auto bytes, ReadHdr(source));
    const auto inputHash = core::FormatSha256Hex(core::Sha256(bytes));
    auto metadataPath = destination;
    metadataPath += ".meta.json";
    DUCT_TRY_ASSIGN(auto sourceName, io::PathToUtf8(source.filename()));
    jobs::JobSystem jobs;
    DUCT_TRY(jobs.Initialize({}));
    const std::atomic_bool cancelled = false;
    EnvironmentImportReport report;
    auto compressed = BakeEnvironment(bytes, sourceName, parameters, jobs, cancelled, report);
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
    report.encoderProfile = BuildImporterProfile(kEnvironmentEncoder);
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
         .encoderProfile = report.encoderProfile,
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
    report.bytes = encodedBytes;
    return Result<EnvironmentImportReport>::Ok(std::move(report));
}

auto ImportProjectEnvironment(const ProjectAssetImportRequest& request,
                              const std::atomic_bool& cancelled, jobs::JobSystem& jobs)
    -> Result<std::string> {
    using namespace asset_database;
    std::error_code ec;
    const auto root = std::filesystem::canonical(request.projectRoot, ec);
    if (ec)
        return Result<std::string>::Err(ErrorCode::InvalidPath, ec.message(),
                                        ErrorSubsystem::Tooling);
    const auto input =
        request.inputPath.is_absolute() ? request.inputPath : root / request.inputPath;
    const bool copying = !request.destinationSourcePath.empty();
    const auto source = copying ? root / request.destinationSourcePath : input;
    if (!io::IsPathStrictlyContained(root, source) ||
        (copying && request.destinationSourcePath.is_absolute()) ||
        request.outputPath.filename().extension() != resource::kEnvironmentFileExtension)
        return Result<std::string>::Err(ErrorCode::InvalidPath, "Invalid project HDRI output",
                                        ErrorSubsystem::Tooling);
    DUCT_TRY_ASSIGN(auto writer, WriteSession::Begin(root, kMaxSourceFileBytes,
                                                     kMaxSourcePackageBytes + kMaxStagingBytes));
    const auto relative = source.lexically_relative(root);
    const auto sidecar = SourceMetaPathFor(relative);
    DUCT_TRY_ASSIGN(auto beforeSidecar, writer->CaptureBeforeHash(sidecar));
    if (copying) {
        DUCT_TRY_ASSIGN(auto beforeSource, writer->CaptureBeforeHash(relative));
        if (!beforeSource.empty() || !beforeSidecar.empty())
            return Result<std::string>::Err(ErrorCode::AlreadyExists, "HDRI source already exists",
                                            ErrorSubsystem::Tooling);
    }
    if (request.expectedSourceId) {
        DUCT_TRY_ASSIGN(auto metadata, LoadSourceMeta(source));
        if (metadata.assetId != *request.expectedSourceId)
            return Result<std::string>::Err(ErrorCode::InvalidState,
                                            "HDRI source identity changed before reimport",
                                            ErrorSubsystem::Tooling);
    }
    const auto index = PathForProject(root).lexically_relative(root);
    DUCT_TRY_ASSIGN(auto beforeIndex, writer->CaptureBeforeHash(index));
    DUCT_TRY_ASSIGN(auto database, LoadOrCreateDatabase(root));
    DUCT_TRY_ASSIGN(auto package,
                    CaptureSourcePackage(input, writer->StagingRoot() / "inputs", cancelled));
    const auto& captured = package.files.front();
    DUCT_TRY_ASSIGN(auto name, io::PathToUtf8(source.filename()));
    const auto profile = BuildImporterProfile(kEnvironmentEncoder);
    constexpr std::string_view kFormat = "ductenv.v2";
    constexpr std::string_view kPlatform = "portable";
    const auto filename = request.outputPath.filename();
    DUCT_TRY_ASSIGN(auto asset,
                    database.PrepareAsset(
                        source, resource::asset_kind_ids::kEnvironmentMap, 0,
                        std::string(resource::Traits<resource::EnvironmentResource>::GetTypeName()),
                        root / filename));
    const auto cacheId = core::DeriveArtifactId({.assetId = asset,
                                                 .sourceContentHash = package.contentHash,
                                                 .importerProfile = profile,
                                                 .subassetKey = {},
                                                 .platform = kPlatform,
                                                 .format = kFormat});
    const auto output =
        std::filesystem::path(".duct/artifacts") / core::FormatGuid(cacheId) / filename;
    DUCT_TRY_ASSIGN(auto beforeOutput, writer->CaptureBeforeHash(output));
    DUCT_TRY(database
                 .RecordArtifact(asset, package.contentHash, profile, std::string(kPlatform),
                                 std::string(kFormat), output)
                 .Map([](auto) {}));
    SourceImportRecord record;
    record.importerProfile = profile;
    record.inputFingerprints.emplace(std::move(name), core::FormatSha256Hex(captured.digest));
    DUCT_TRY(database.RecordSourceImport(source, std::move(record)));
    DUCT_TRY_ASSIGN(auto hdr, ReadHdr(package.stagedInput));
    DUCT_TRY_ASSIGN(auto inputName, io::PathToUtf8(package.stagedInput.filename()));
    EnvironmentImportReport timings;
    DUCT_TRY_ASSIGN(auto cooked, BakeEnvironment(hdr, inputName, {}, jobs, cancelled, timings));
    DUCT_TRY_ASSIGN(auto encoded, resource::WriteEnvironmentToBytes(cooked));
    DUCT_TRY_ASSIGN(auto metadata,
                    SerializeSourceMeta(database.SourceMetadataUpdates().front().metadata));
    DUCT_TRY_ASSIGN(auto indexBytes, WriteDatabaseToJson(database));
    std::vector<FileUpdate> updates;
    if (copying)
        updates.push_back(FileUpdate::FromStaging(
            relative, {package.StagedPath(captured), captured.size, captured.digest}));
    updates.push_back({output, std::move(encoded), {}, std::move(beforeOutput)});
    updates.push_back({sidecar, std::move(metadata), {}, std::move(beforeSidecar)});
    updates.push_back({index, std::move(indexBytes), {}, std::move(beforeIndex)});
    DUCT_TRY(ValidateSourcePackage(package, cancelled));
    DUCT_TRY_ASSIGN(auto committed, writer->Commit(updates, cancelled));
    return Result<std::string>::Ok(std::move(committed.cleanupDiagnostic));
}

} // namespace duct::asset_importer
