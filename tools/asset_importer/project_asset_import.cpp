#include "project_asset_import.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/resource/resource_file_extensions.h"
#include "source_package.h"
#include "tools/asset_database/project_asset_write_session.h"
#include "tools/asset_manifest_io/asset_manifest_json.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <set>

namespace duct::asset_importer {
auto ImportProjectAsset(const ProjectAssetImportRequest& request, const std::atomic_bool& cancelled,
                        jobs::JobSystem* jobs) -> Result<ProjectAssetImportOutcome> {
    using namespace asset_database;
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    const auto since = [](Clock::time_point point) {
        return std::chrono::duration<double>(Clock::now() - point).count();
    };
    ProjectAssetImportTimings timings;

    if (request.inputPath.empty() || request.outputPath.empty() || request.importerProfile.empty())
        return Result<ProjectAssetImportOutcome>::Err(
            ErrorCode::InvalidData, "Asset import requires input, output, and importer profile",
            ErrorSubsystem::Tooling);
    auto extension = request.outputPath.extension().string();
    std::ranges::transform(extension, extension.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (extension != resource::kMeshFileExtension)
        return Result<ProjectAssetImportOutcome>::Err(
            ErrorCode::InvalidPath, "Asset output must use the mesh resource extension",
            ErrorSubsystem::Tooling);
    std::error_code ec;
    const auto root = std::filesystem::canonical(request.projectRoot, ec);
    if (ec)
        return Result<ProjectAssetImportOutcome>::Err(ErrorCode::InvalidPath, ec.message(),
                                                      ErrorSubsystem::Tooling);
    auto input = request.inputPath.is_absolute()
                     ? std::filesystem::weakly_canonical(request.inputPath, ec)
                     : root / request.inputPath;
    if (ec)
        return Result<ProjectAssetImportOutcome>::Err(ErrorCode::InvalidPath, ec.message(),
                                                      ErrorSubsystem::Tooling);
    const bool copyPackage = !request.destinationSourcePath.empty();
    auto identityPath = copyPackage ? root / request.destinationSourcePath : input;
    if (copyPackage && (request.destinationSourcePath.is_absolute() ||
                        request.destinationSourcePath.has_root_name()))
        return Result<ProjectAssetImportOutcome>::Err(ErrorCode::InvalidPath,
                                                      "Asset destination must be project-relative",
                                                      ErrorSubsystem::Tooling);
    auto output = request.outputPath.is_absolute() ? request.outputPath : root / request.outputPath;
    if (request.outputPath.is_absolute()) {
        std::error_code outputEc;
        if (auto canonicalOutput = std::filesystem::weakly_canonical(output, outputEc); !outputEc) {
            output = std::move(canonicalOutput);
        }
    }
    const auto requestedOutput = output.lexically_relative(root);
    if (requestedOutput.empty() || requestedOutput.is_absolute() ||
        std::ranges::any_of(requestedOutput, [](const auto& part) { return part == ".."; }))
        return Result<ProjectAssetImportOutcome>::Err(ErrorCode::InvalidPath,
                                                      "Asset output must belong to the project",
                                                      ErrorSubsystem::Tooling);
    DUCT_TRY_ASSIGN(auto writer, WriteSession::Begin(root, kMaxSourceFileBytes,
                                                     kMaxSourcePackageBytes + kMaxStagingBytes));
    const auto captureStarted = Clock::now();
    DUCT_TRY_ASSIGN(auto package,
                    CaptureSourcePackage(input, writer->StagingRoot() / "inputs", cancelled));
    timings.sourceCaptureSeconds = since(captureStarted);
    std::vector<std::filesystem::path> sourceDirectories;
    if (copyPackage) {
        if (package.files.size() > 1) {
            const auto directory = identityPath.parent_path() / identityPath.stem();
            const bool exists = std::filesystem::exists(directory, ec);
            if (ec)
                return Result<ProjectAssetImportOutcome>::Err(
                    ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::Tooling);
            if (exists)
                return Result<ProjectAssetImportOutcome>::Err(
                    ErrorCode::AlreadyExists,
                    "Asset package directory already exists: " + directory.string(),
                    ErrorSubsystem::Tooling);
            identityPath = directory / identityPath.filename();
            sourceDirectories.push_back(directory.lexically_relative(root));
        }
        const bool identityExists = std::filesystem::exists(SourceMetaPathFor(identityPath), ec);
        if (ec || identityExists)
            return Result<ProjectAssetImportOutcome>::Err(
                ErrorCode::AlreadyExists,
                "Asset destination identity already exists or cannot be inspected",
                ErrorSubsystem::Tooling);
    }
    const auto meshStarted = Clock::now();
    DUCT_TRY_ASSIGN(
        auto imported,
        ImportMesh(package.stagedInput, {.generateLightmapUvs = request.generateLightmapUvs}));
    timings.geometrySeconds = since(meshStarted) - imported.lightmapUvSeconds;
    const auto profile = BuildImporterProfile(request.importerProfile, request.generateLightmapUvs);
    SourceImportRecord importRecord;
    importRecord.importerProfile = profile;
    for (const auto& file : package.files) {
        DUCT_TRY_ASSIGN(auto locator, io::PathToGenericUtf8(file.relativePath));
        importRecord.inputFingerprints.emplace(std::move(locator),
                                               core::FormatSha256Hex(file.digest));
    }
    std::set<std::string> materialNames;
    bool unambiguousMaterials = true;
    for (const auto& material : imported.materialSlots) {
        const bool generatedDefault =
            material.materialName.empty() &&
            material.materialSlot == package.materialNames.size() &&
            imported.materialSlots.size() == package.materialNames.size() + 1;
        unambiguousMaterials &=
            generatedDefault ||
            (!material.materialName.empty() && materialNames.insert(material.materialName).second &&
             material.materialSlot < package.materialNames.size() &&
             package.materialNames[material.materialSlot] == material.materialName);
        std::string key = std::to_string(material.materialSlot) + ":" +
                          std::to_string(material.materialName.size()) + ":" +
                          material.materialName;
        for (const auto* uri : {&material.albedoTextureUri, &material.metallicRoughnessTextureUri,
                                &material.normalTextureUri, &material.emissiveTextureUri})
            key += uri->empty() ? ":absent" : ":present";
        importRecord.materialSlots.push_back(std::move(key));
    }
    DUCT_TRY_ASSIGN(
        auto identityBefore,
        writer->CaptureBeforeHash(SourceMetaPathFor(identityPath).lexically_relative(root)));
    std::optional<std::vector<std::byte>> sourceMetadataBefore;
    std::optional<SourceMeta> sourceMetadata;
    const bool metadataExists = std::filesystem::exists(SourceMetaPathFor(input), ec);
    if (ec)
        return Result<ProjectAssetImportOutcome>::Err(ErrorCode::InvalidPath, ec.message(),
                                                      ErrorSubsystem::Tooling);
    if (metadataExists) {
        DUCT_TRY_ASSIGN(auto metadata, LoadSourceMeta(input));
        DUCT_TRY_ASSIGN(sourceMetadataBefore, SerializeSourceMeta(metadata));
        DUCT_TRY_ASSIGN(auto sourceLocator,
                        io::PathToGenericUtf8(package.files.front().relativePath));
        const bool sameSource = metadata.imported &&
                                metadata.imported->inputFingerprints.contains(sourceLocator) &&
                                metadata.imported->inputFingerprints.at(sourceLocator) ==
                                    importRecord.inputFingerprints.at(sourceLocator);
        if (!metadata.subassets.empty() &&
            (!metadata.imported || (!unambiguousMaterials && !sameSource) ||
             metadata.imported->materialSlots != importRecord.materialSlots))
            return Result<ProjectAssetImportOutcome>::Err(
                ErrorCode::InvalidState,
                "NeedsRemap: source subassets cannot be matched to their recorded material "
                "identities",
                ErrorSubsystem::Tooling);
        sourceMetadata = std::move(metadata);
    }
    if (request.expectedSourceId &&
        (!sourceMetadata || sourceMetadata->assetId != *request.expectedSourceId))
        return Result<ProjectAssetImportOutcome>::Err(
            ErrorCode::InvalidState, "Asset source identity changed before reimport",
            ErrorSubsystem::Tooling);
    DUCT_TRY_ASSIGN(auto databaseBefore,
                    writer->CaptureBeforeHash(PathForProject(root).lexically_relative(root)));
    DUCT_TRY_ASSIGN(auto database, LoadOrCreateDatabase(root));
    DUCT_TRY_ASSIGN(
        auto meshId,
        database.PrepareAsset(identityPath, duct::resource::asset_kind_ids::kMesh, 0,
                              std::string(resource::Traits<resource::MeshResource>::GetTypeName()),
                              output, sourceMetadata ? &*sourceMetadata : nullptr));
    if (request.useArtifactCache) {
        // The published directory is the mesh ArtifactId. That identity hashes the complete
        // source-package digest (every captured buffer/image, not only the root glTF), the
        // importer profile (settings, parser version, ductmesh/ductmat/ducttex formats),
        // platform, and mesh format. Staging remains the write-session operation directory.
        const auto cacheId = core::DeriveArtifactId({
            .assetId = meshId,
            .sourceContentHash = package.contentHash,
            .importerProfile = profile,
            .subassetKey = {},
            .platform = kImporterPlatform,
            .format = "ductmesh.v3",
        });
        output = root / ".duct/artifacts" / core::FormatGuid(cacheId) / output.filename();
    }
    DUCT_TRY_ASSIGN(auto sidecars,
                    BuildSidecarOutputs(imported, package.stagedInput, output, package.contentHash,
                                        profile, database, identityPath, jobs, &cancelled));
    timings.textures = sidecars.timings;
    const auto writeStarted = Clock::now();
    DUCT_TRY_ASSIGN(auto meshBytes, resource::WriteMeshToBytes(imported.mesh));
    DUCT_TRY_ASSIGN(auto meshArtifact,
                    database.RecordArtifact(meshId, package.contentHash, profile,
                                            std::string(kImporterPlatform), "ductmesh.v3", output));
    const auto manifestPath = MakeManifestOutputPath(output);
    DUCT_TRY_ASSIGN(auto manifest, BuildImportManifest(meshId, meshArtifact, sidecars.assetInfos,
                                                       output, manifestPath));
    DUCT_TRY_ASSIGN(auto manifestBytes, asset_manifest_io::WriteManifestToJson(manifest));
    if (copyPackage) {
        DUCT_TRY_ASSIGN(auto previousName,
                        io::PathToGenericUtf8(package.files.front().relativePath));
        DUCT_TRY_ASSIGN(auto destinationName, io::PathToGenericUtf8(identityPath.filename()));
        const auto fingerprint = importRecord.inputFingerprints.at(previousName);
        importRecord.inputFingerprints.erase(previousName);
        importRecord.inputFingerprints.emplace(std::move(destinationName), fingerprint);
    }
    std::vector<std::string> attachedFiles;
    for (std::size_t index = 1; index < package.files.size(); ++index) {
        DUCT_TRY_ASSIGN(auto locator, io::PathToGenericUtf8(package.files[index].relativePath));
        attachedFiles.push_back(std::move(locator));
    }
    DUCT_TRY(database.RecordSourceImport(identityPath, std::move(importRecord),
                                         std::move(attachedFiles)));
    DUCT_TRY_ASSIGN(auto databaseBytes, WriteDatabaseToJson(database));
    std::vector<FileUpdate> updates;
    const auto appendArtifact =
        [&](const std::filesystem::path& target,
            std::shared_ptr<const std::vector<std::byte>> bytes) -> Result<void> {
        std::error_code inspectError;
        const bool exists = std::filesystem::exists(target, inspectError);
        if (inspectError)
            return Result<void>::Err(ErrorCode::InvalidPath, inspectError.message(),
                                     ErrorSubsystem::Tooling);
        const auto cacheRelative = target.lexically_relative(root / ".duct/artifacts");
        const bool cacheOutput = request.useArtifactCache && !cacheRelative.empty() &&
                                 !cacheRelative.is_absolute() && *cacheRelative.begin() != "..";
        if (exists && !cacheOutput)
            return Result<void>::Err(ErrorCode::AlreadyExists,
                                     "Asset output already exists: " + target.string(),
                                     ErrorSubsystem::Tooling);
        DUCT_TRY_ASSIGN(auto before, writer->CaptureBeforeHash(target.lexically_relative(root)));
        const bool unchanged =
            !before.empty() && before == core::FormatSha256Hex(core::Sha256(*bytes));
        // Cached outputs are reused only when the live digest matches the rebuilt artifact.
        // A path that exists is not a cache hit: missing or corrupt bytes are rewritten in
        // place. The manifest is included in this digest check with the mesh and sidecars.
        if (unchanged) {
            if (cacheOutput && target == manifestPath) {
                DUCT_TRY_ASSIGN(auto parsed, asset_manifest_io::ParseManifestFromJson(*bytes));
                (void)parsed;
            }
            return Result<void>::Ok();
        }
        auto update = FileUpdate::FromBytes(target.lexically_relative(root), std::move(bytes));
        update.expectedBeforeHash = std::move(before);
        updates.push_back(std::move(update));
        return Result<void>::Ok();
    };
    if (copyPackage) {
        for (const auto& file : package.files) {
            const auto target = &file == &package.files.front()
                                    ? identityPath
                                    : identityPath.parent_path() / file.relativePath;
            updates.push_back(
                FileUpdate::FromStaging(target.lexically_relative(root),
                                        {package.StagedPath(file), file.size, file.digest}));
        }
    }
    DUCT_TRY(appendArtifact(output,
                            std::make_shared<const std::vector<std::byte>>(std::move(meshBytes))));
    for (auto& plan : sidecars.plans)
        DUCT_TRY(appendArtifact(plan.finalPath, std::move(plan.bytes)));
    DUCT_TRY(appendArtifact(
        manifestPath, std::make_shared<const std::vector<std::byte>>(std::move(manifestBytes))));
    for (const auto& metadata : database.SourceMetadataUpdates()) {
        DUCT_TRY_ASSIGN(auto bytes, SerializeSourceMeta(metadata.metadata));
        if (identityBefore == core::FormatSha256Hex(core::Sha256(bytes)))
            continue;
        updates.push_back({SourceMetaPathFor(metadata.sourcePath).lexically_relative(root),
                           std::move(bytes),
                           {},
                           identityBefore});
    }
    if (databaseBefore != core::FormatSha256Hex(core::Sha256(databaseBytes)))
        updates.push_back({PathForProject(root).lexically_relative(root),
                           std::move(databaseBytes),
                           {},
                           databaseBefore});
    const auto validationStarted = Clock::now();
    DUCT_TRY(ValidateSourcePackage(package, cancelled));
    timings.sourceValidationSeconds = since(validationStarted);
    const bool metadataStillExists = std::filesystem::exists(SourceMetaPathFor(input), ec);
    if (ec || metadataStillExists != metadataExists)
        return Result<ProjectAssetImportOutcome>::Err(ErrorCode::InvalidState,
                                                      "Source identity changed before publication",
                                                      ErrorSubsystem::Tooling);
    if (sourceMetadataBefore) {
        DUCT_TRY_ASSIGN(auto metadata, LoadSourceMeta(input));
        DUCT_TRY_ASSIGN(auto currentMetadata, SerializeSourceMeta(metadata));
        if (currentMetadata != *sourceMetadataBefore)
            return Result<ProjectAssetImportOutcome>::Err(
                ErrorCode::InvalidState, "Source identity changed before publication",
                ErrorSubsystem::Tooling);
    }
    CommitOutcome committed;
    if (!updates.empty()) {
        DUCT_TRY_ASSIGN(committed, writer->Commit(updates, cancelled, sourceDirectories));
    }
    timings.writeSeconds = since(writeStarted) - timings.sourceValidationSeconds;
    timings.totalSeconds = since(start);
    ProjectAssetImportOutcome outcome{std::move(imported), {}, {}, {}, {}, {}, timings};
    outcome.outputPath = output;
    outcome.manifestPath = manifestPath;
    outcome.assets = std::move(sidecars.assetInfos);
    outcome.assets.insert(
        outcome.assets.begin(),
        ProducedAssetInfo{duct::resource::asset_kind_ids::kMesh, 0, output, meshId, meshArtifact});
    outcome.warnings = std::move(sidecars.warnings);
    outcome.cleanupDiagnostic = std::move(committed.cleanupDiagnostic);
    return Result<ProjectAssetImportOutcome>::Ok(std::move(outcome));
}
} // namespace duct::asset_importer
