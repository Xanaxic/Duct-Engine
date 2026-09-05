#include "project_asset_files.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "source_package.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_database/project_asset_trash.h"
#include <fstream>

#include <algorithm>

namespace duct::asset_importer {
namespace {
auto FileError(std::string message) -> Error {
    return Error(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Tooling);
}
auto IsContained(const std::filesystem::path& root, const std::filesystem::path& path) -> bool {
    const auto relative = path.lexically_relative(root);
    return !relative.empty() && !relative.is_absolute() &&
           std::ranges::none_of(relative,
                                [](const auto& part) { return part == ".." || part == "."; });
}
auto ReadOperationFile(const std::filesystem::path& path) -> Result<std::vector<std::byte>> {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto count = input.tellg();
    if (!input || count < 0 || count > 512LL * 1024 * 1024)
        return Result<std::vector<std::byte>>::Err(
            FileError("Cannot read bounded asset operation file"));
    std::vector<std::byte> bytes(static_cast<std::size_t>(count));
    input.seekg(0);
    input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!input || input.peek() != std::char_traits<char>::eof())
        return Result<std::vector<std::byte>>::Err(FileError("Asset operation input changed"));
    return Result<std::vector<std::byte>>::Ok(std::move(bytes));
}
} // namespace

auto MoveProjectAsset(const ProjectAssetMoveRequest& request, const std::atomic_bool& cancelled)
    -> Result<asset_database::ProjectAssetCommitOutcome> {
    using namespace asset_database;
    std::error_code ec;
    const auto root = std::filesystem::canonical(request.projectRoot, ec);
    if (ec)
        return Result<ProjectAssetCommitOutcome>::Err(FileError(ec.message()));
    const auto content =
        request.contentRoot.is_absolute() ? request.contentRoot : root / request.contentRoot;
    const auto source = root / request.sourcePath;
    const auto destination = root / request.destinationPath;
    if (request.sourcePath.is_absolute() || request.destinationPath.is_absolute() ||
        !IsContained(root, content) || !IsContained(content, source) ||
        !IsContained(content, destination) || request.expectedSourceId.IsNull() ||
        source == destination || source.extension() != destination.extension())
        return Result<ProjectAssetCommitOutcome>::Err(FileError(
            "Asset relocation requires distinct Content paths with the same source extension"));
    DUCT_TRY_ASSIGN(auto writer, ProjectAssetWriteSession::Begin(root));
    const bool destinationExists = std::filesystem::exists(destination, ec);
    if (ec)
        return Result<ProjectAssetCommitOutcome>::Err(FileError(ec.message()));
    const bool caseOnly = destinationExists && source.parent_path() == destination.parent_path() &&
                          std::filesystem::equivalent(source, destination, ec);
    if (ec || (destinationExists && !caseOnly))
        return Result<ProjectAssetCommitOutcome>::Err(
            FileError("Asset destination already exists"));
    const bool sidecarExists = std::filesystem::exists(SourceMetaPathFor(destination), ec);
    if (ec || (sidecarExists && !caseOnly))
        return Result<ProjectAssetCommitOutcome>::Err(
            FileError("Asset destination identity already exists"));
    DUCT_TRY_ASSIGN(auto metadata, LoadSourceMeta(source));
    if (metadata.assetId != request.expectedSourceId)
        return Result<ProjectAssetCommitOutcome>::Err(
            FileError("Asset source identity changed before relocation"));
    DUCT_TRY(ValidateProjectAssetIdentity(root, source, metadata.assetId));
    for (const auto& [key, id] : metadata.subassets) {
        (void)key;
        DUCT_TRY(ValidateProjectAssetIdentity(root, source, id));
    }
    DUCT_TRY_ASSIGN(auto metadataBefore, SerializeSourceMeta(metadata));
    DUCT_TRY_ASSIGN(auto package,
                    CaptureSourcePackage(source, writer->StagingRoot() / "inputs", cancelled));
    std::vector<ProjectAssetFileUpdate> updates;
    for (const auto& file : package.files) {
        const bool sourceFile = file.sourcePath == package.files.front().sourcePath;
        const auto target =
            sourceFile ? destination : destination.parent_path() / file.relativePath;
        if (!sourceFile && source.parent_path() == destination.parent_path())
            continue;
        if (!sourceFile) {
            const bool exists = std::filesystem::exists(target, ec);
            if (ec || exists)
                return Result<ProjectAssetCommitOutcome>::Err(
                    FileError("Asset dependency destination already exists: " + target.string()));
        }
        updates.push_back(
            {target.lexically_relative(root), file.bytes,
             caseOnly && sourceFile ? std::optional{request.sourcePath} : std::nullopt});
    }
    if (!caseOnly) {
        updates.push_back({request.sourcePath, std::nullopt});
        updates.push_back({SourceMetaPathFor(request.sourcePath), std::nullopt});
    }
    if (metadata.imported) {
        DUCT_TRY_ASSIGN(auto oldName, io::PathToGenericUtf8(source.filename()));
        DUCT_TRY_ASSIGN(auto newName, io::PathToGenericUtf8(destination.filename()));
        auto input = metadata.imported->inputFingerprints.extract(oldName);
        if (input.empty())
            return Result<ProjectAssetCommitOutcome>::Err(
                FileError("Source provenance does not contain the source input"));
        input.key() = newName;
        if (!metadata.imported->inputFingerprints.insert(std::move(input)).inserted)
            return Result<ProjectAssetCommitOutcome>::Err(
                FileError("Renamed source collides with a dependency locator"));
    }
    DUCT_TRY_ASSIGN(auto metadataAfter, SerializeSourceMeta(metadata));
    updates.push_back(
        {SourceMetaPathFor(request.destinationPath), std::move(metadataAfter),
         caseOnly ? std::optional{SourceMetaPathFor(request.sourcePath)} : std::nullopt});
    DUCT_TRY_ASSIGN(auto database, LoadOrCreateProjectAssetDatabase(root));
    DUCT_TRY_ASSIGN(auto oldLocator, io::PathToGenericUtf8(request.sourcePath));
    DUCT_TRY_ASSIGN(auto newLocator, io::PathToGenericUtf8(request.destinationPath));
    auto entries = database.GetEntries();
    for (auto& entry : entries) {
        if (entry.sourcePath == newLocator && entry.sourcePath != oldLocator)
            return Result<ProjectAssetCommitOutcome>::Err(
                FileError("Asset destination has an indexed identity"));
        if (entry.sourcePath == oldLocator)
            entry.sourcePath = newLocator;
    }
    database.SetEntries(std::move(entries));
    DUCT_TRY_ASSIGN(auto index, WriteAssetDatabaseToJson(database));
    updates.push_back(
        {AssetDatabasePathForProject(root).lexically_relative(root), std::move(index)});
    DUCT_TRY(ValidateSourcePackage(package, cancelled));
    DUCT_TRY_ASSIGN(auto currentMetadata, LoadSourceMeta(source));
    DUCT_TRY_ASSIGN(auto currentBytes, SerializeSourceMeta(currentMetadata));
    if (currentBytes != metadataBefore)
        return Result<ProjectAssetCommitOutcome>::Err(
            FileError("Asset metadata changed during relocation"));
    return writer->Commit(updates, cancelled);
}
auto TrashProjectAsset(
    const ProjectAssetMoveRequest& request,
    const std::function<Result<void>(std::span<const core::AssetId>)>& validateReferences,
    const std::atomic_bool& cancelled) -> Result<asset_database::ProjectAssetCommitOutcome> {
    using namespace asset_database;
    if (!validateReferences || request.expectedSourceId.IsNull())
        return Result<ProjectAssetCommitOutcome>::Err(
            FileError("Trash requires a complete reference check and source identity"));
    std::error_code ec;
    const auto root = std::filesystem::canonical(request.projectRoot, ec);
    if (ec)
        return Result<ProjectAssetCommitOutcome>::Err(FileError(ec.message()));
    const auto content =
        request.contentRoot.is_absolute() ? request.contentRoot : root / request.contentRoot;
    const auto source = root / request.sourcePath;
    if (request.sourcePath.is_absolute() || !IsContained(root, content) ||
        !IsContained(content, source))
        return Result<ProjectAssetCommitOutcome>::Err(
            FileError("Trash source must belong to Content"));
    DUCT_TRY_ASSIGN(auto writer, ProjectAssetWriteSession::Begin(root));
    const auto archive = AssetTrashRoot(root, request.expectedSourceId);
    const bool exists = std::filesystem::exists(archive / "record.json", ec);
    if (ec || exists)
        return Result<ProjectAssetCommitOutcome>::Err(
            FileError("Asset already has a Trash record"));
    DUCT_TRY_ASSIGN(auto metadata, LoadSourceMeta(source));
    if (metadata.assetId != request.expectedSourceId)
        return Result<ProjectAssetCommitOutcome>::Err(FileError("Trash source identity changed"));
    DUCT_TRY_ASSIGN(auto metadataBytes, SerializeSourceMeta(metadata));
    DUCT_TRY_ASSIGN(auto package,
                    CaptureSourcePackage(source, writer->StagingRoot() / "inputs", cancelled));
    std::vector<core::AssetId> identities{metadata.assetId};
    for (const auto& [key, id] : metadata.subassets) {
        (void)key;
        identities.push_back(id);
    }
    ProjectAssetTrashRecord record;
    record.sourceId = metadata.assetId;
    DUCT_TRY_ASSIGN(record.sourcePath, io::PathToGenericUtf8(request.sourcePath));
    record.metadataHash = core::FormatSha256Hex(core::Sha256(metadataBytes));
    std::vector<ProjectAssetFileUpdate> updates;
    for (const auto& file : package.files) {
        DUCT_TRY_ASSIGN(auto locator, io::PathToGenericUtf8(file.relativePath));
        record.inputHashes.emplace(locator, core::FormatSha256Hex(core::Sha256(file.bytes)));
        updates.push_back(
            {(archive / "package" / file.relativePath).lexically_relative(root), file.bytes});
    }
    updates.push_back(
        {SourceMetaPathFor(archive / "package" / source.filename()).lexically_relative(root),
         metadataBytes});
    DUCT_TRY_ASSIGN(auto recordBytes, SerializeAssetTrashRecord(record));
    updates.push_back({(archive / "record.json").lexically_relative(root), std::move(recordBytes)});
    updates.push_back({request.sourcePath, std::nullopt});
    updates.push_back({SourceMetaPathFor(request.sourcePath), std::nullopt});
    DUCT_TRY(validateReferences(identities));
    DUCT_TRY(ValidateSourcePackage(package, cancelled));
    DUCT_TRY_ASSIGN(auto current, LoadSourceMeta(source));
    DUCT_TRY_ASSIGN(auto currentBytes, SerializeSourceMeta(current));
    if (currentBytes != metadataBytes)
        return Result<ProjectAssetCommitOutcome>::Err(
            FileError("Trash metadata changed before publication"));
    return writer->Commit(updates, cancelled);
}

auto RestoreProjectAsset(const std::filesystem::path& projectRoot,
                         const std::filesystem::path& contentRoot, core::AssetId sourceId,
                         const std::atomic_bool& cancelled)
    -> Result<asset_database::ProjectAssetCommitOutcome> {
    using namespace asset_database;
    std::error_code ec;
    const auto root = std::filesystem::canonical(projectRoot, ec);
    if (ec || sourceId.IsNull())
        return Result<ProjectAssetCommitOutcome>::Err(
            FileError("Restore requires a project and source identity"));
    DUCT_TRY_ASSIGN(auto writer, ProjectAssetWriteSession::Begin(root));
    const auto archive = AssetTrashRoot(root, sourceId);
    DUCT_TRY_ASSIGN(auto record, LoadAssetTrashRecord(root, sourceId));
    DUCT_TRY_ASSIGN(auto relative, io::PathFromUtf8(record.sourcePath));
    const auto source = root / relative;
    const auto content = contentRoot.is_absolute() ? contentRoot : root / contentRoot;
    if (!IsContained(root, content) || !IsContained(content, source))
        return Result<ProjectAssetCommitOutcome>::Err(
            FileError("Restore destination must belong to Content"));
    for (const auto& target : {source, SourceMetaPathFor(source)}) {
        const bool exists = std::filesystem::exists(target, ec);
        if (ec || exists)
            return Result<ProjectAssetCommitOutcome>::Err(
                FileError("Restore destination conflicts with an existing file"));
    }
    DUCT_TRY_ASSIGN(auto metadataBytes,
                    ReadOperationFile(SourceMetaPathFor(archive / "package" / source.filename())));
    if (core::FormatSha256Hex(core::Sha256(metadataBytes)) != record.metadataHash)
        return Result<ProjectAssetCommitOutcome>::Err(
            FileError("Trash metadata fingerprint is invalid"));
    DUCT_TRY_ASSIGN(auto metadata, LoadSourceMeta(archive / "package" / source.filename()));
    if (metadata.assetId != sourceId)
        return Result<ProjectAssetCommitOutcome>::Err(
            FileError("Trash identity does not match its record"));
    const auto identitySource = archive / "package" / source.filename();
    DUCT_TRY(ValidateProjectAssetIdentity(root, identitySource, sourceId));
    for (const auto& [key, id] : metadata.subassets) {
        (void)key;
        DUCT_TRY(ValidateProjectAssetIdentity(root, identitySource, id));
    }
    DUCT_TRY_ASSIGN(auto sourceName, io::PathToGenericUtf8(source.filename()));
    if (!record.inputHashes.contains(sourceName))
        return Result<ProjectAssetCommitOutcome>::Err(
            FileError("Trash record does not contain its source"));
    std::vector<ProjectAssetFileUpdate> updates;
    std::size_t total = 0;
    for (const auto& [locator, expected] : record.inputHashes) {
        if (cancelled.load())
            return Result<ProjectAssetCommitOutcome>::Err(
                ErrorCode::OperationCancelled, "Restore cancelled", ErrorSubsystem::Tooling);
        DUCT_TRY_ASSIGN(auto path, io::PathFromUtf8(locator));
        const auto archived = archive / "package" / path;
        DUCT_TRY_ASSIGN(auto bytes, ReadOperationFile(archived));
        total += bytes.size();
        if (total > 1024ULL * 1024 * 1024 || core::FormatSha256Hex(core::Sha256(bytes)) != expected)
            return Result<ProjectAssetCommitOutcome>::Err(
                FileError("Trash input fingerprint or byte limit is invalid"));
        const auto target = source.parent_path() / path;
        const bool exists = std::filesystem::exists(target, ec);
        if (ec)
            return Result<ProjectAssetCommitOutcome>::Err(FileError(ec.message()));
        if (exists) {
            DUCT_TRY_ASSIGN(auto current, ReadOperationFile(target));
            if (current != bytes)
                return Result<ProjectAssetCommitOutcome>::Err(
                    FileError("Restore dependency conflicts with an existing file"));
        }
        updates.push_back({target.lexically_relative(root), std::move(bytes)});
        updates.push_back({archived.lexically_relative(root), std::nullopt});
    }
    updates.push_back({SourceMetaPathFor(relative), std::move(metadataBytes)});
    updates.push_back(
        {SourceMetaPathFor(archive / "package" / source.filename()).lexically_relative(root),
         std::nullopt});
    updates.push_back({(archive / "record.json").lexically_relative(root), std::nullopt});
    return writer->Commit(updates, cancelled);
}
} // namespace duct::asset_importer
