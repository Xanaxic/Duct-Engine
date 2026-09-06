#include "project_asset_files.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "material_asset_output.h"
#include "source_package.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_database/project_asset_trash.h"
#include "tools/asset_manifest_io/gltf_source_description.h"
#include <fstream>

#include <algorithm>
#include <array>
#include <cctype>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::asset_importer {
namespace {
auto FileError(std::string message) -> Error {
    return Error(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Tooling);
}
auto PathError(std::string message) -> Error {
    return Error(ErrorCode::InvalidPath, std::move(message), ErrorSubsystem::Tooling);
}
auto IsContained(const std::filesystem::path& root, const std::filesystem::path& path) -> bool {
    const auto relative = path.lexically_relative(root);
    return !relative.empty() && !relative.is_absolute() &&
           std::ranges::none_of(relative,
                                [](const auto& part) { return part == ".." || part == "."; });
}
auto IsSidecarPath(const std::filesystem::path& path) -> bool {
    return path.extension() == ".ductmeta";
}
auto RelocateUnder(const std::filesystem::path& path, const std::filesystem::path& fromFolder,
                   const std::filesystem::path& toFolder) -> std::filesystem::path {
    if (path == fromFolder)
        return toFolder;
    return toFolder / path.lexically_relative(fromFolder);
}
auto RelocateGenericLocator(std::string_view locator, std::string_view fromFolder,
                            std::string_view toFolder) -> std::optional<std::string> {
    if (locator.size() <= fromFolder.size() || !locator.starts_with(fromFolder) ||
        locator[fromFolder.size()] != '/')
        return std::nullopt;
    return std::string(toFolder) + std::string(locator.substr(fromFolder.size()));
}
auto FolderNameIsIllegal(std::string_view name) -> bool {
    if (name.empty() || name == "." || name == "..")
        return true;
    return name.find_first_of("/\\") != std::string_view::npos;
}
auto RemoveEmptiedDirectories(std::vector<std::filesystem::path> directories) -> Result<void> {
    std::ranges::sort(directories, [](const auto& left, const auto& right) {
        return std::distance(left.begin(), left.end()) > std::distance(right.begin(), right.end());
    });
    for (const auto& directory : directories) {
        std::error_code ec;
        std::filesystem::remove(directory, ec);
        if (ec)
            return Result<void>::Err(FileError("Cannot remove emptied folder: " + ec.message()));
    }
    return Result<void>::Ok();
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
auto LowerExtension(const std::filesystem::path& path) -> std::string {
    auto extension = path.extension().string();
    std::ranges::transform(extension, extension.begin(), [](unsigned char value) {
        return static_cast<char>(std::tolower(value));
    });
    return extension;
}
auto ListSourcePackageInputs(const std::filesystem::path& source)
    -> Result<std::vector<std::filesystem::path>> {
    std::error_code ec;
    const auto absolute = std::filesystem::canonical(source, ec);
    if (ec)
        return Result<std::vector<std::filesystem::path>>::Err(FileError(ec.message()));
    std::vector<std::filesystem::path> inputs{absolute};
    if (LowerExtension(absolute) == ".ductscene")
        return Result<std::vector<std::filesystem::path>>::Ok(std::move(inputs));
    DUCT_TRY_ASSIGN(auto bytes, ReadOperationFile(absolute));
    DUCT_TRY_ASSIGN(auto description, asset_manifest_io::ParseGltfSourceDescription(bytes));
    for (const auto& uri : description.externalInputUris) {
        DUCT_TRY_ASSIGN(auto input, ResolveTextureUriToFile(absolute, uri));
        const auto canonical = std::filesystem::canonical(input, ec);
        if (ec)
            return Result<std::vector<std::filesystem::path>>::Err(
                FileError("Cannot inspect source package input: " + ec.message()));
        inputs.push_back(canonical);
    }
    return Result<std::vector<std::filesystem::path>>::Ok(std::move(inputs));
}
auto ListingMessage(std::string prefix, const std::filesystem::path& root,
                    std::span<const std::filesystem::path> files) -> Result<std::string> {
    for (std::size_t index = 0; index < files.size(); ++index) {
        if (index != 0)
            prefix += ", ";
        DUCT_TRY_ASSIGN(auto relative,
                        io::PathToGenericUtf8(files[index].lexically_relative(root)));
        prefix += relative;
    }
    return Result<std::string>::Ok(std::move(prefix));
}
struct PreparedTrashArchive {
    std::vector<core::AssetId> identities;
    SourcePackage package;
    std::vector<std::byte> metadataBytes;
    std::vector<asset_database::ProjectAssetFileUpdate> updates;
    std::vector<std::filesystem::path> packageContentFiles;
};
auto PrepareTrashArchive(const std::filesystem::path& root, const std::filesystem::path& source,
                         const std::filesystem::path& relativeSource, core::AssetId expectedId,
                         const std::filesystem::path& stagingInputs,
                         const std::atomic_bool& cancelled) -> Result<PreparedTrashArchive> {
    using namespace asset_database;
    std::error_code ec;
    const auto archive = AssetTrashRoot(root, expectedId);
    const bool exists = std::filesystem::exists(archive / "record.json", ec);
    if (ec || exists)
        return Result<PreparedTrashArchive>::Err(FileError("Asset already has a Trash record"));
    DUCT_TRY_ASSIGN(auto metadata, LoadSourceMeta(source));
    if (metadata.assetId != expectedId)
        return Result<PreparedTrashArchive>::Err(FileError("Trash source identity changed"));
    DUCT_TRY_ASSIGN(auto metadataBytes, SerializeSourceMeta(metadata));
    DUCT_TRY_ASSIGN(auto package, CaptureSourcePackage(source, stagingInputs, cancelled));
    PreparedTrashArchive prepared;
    prepared.identities.push_back(metadata.assetId);
    for (const auto& [key, id] : metadata.subassets) {
        (void)key;
        prepared.identities.push_back(id);
    }
    ProjectAssetTrashRecord record;
    record.sourceId = metadata.assetId;
    DUCT_TRY_ASSIGN(record.sourcePath, io::PathToGenericUtf8(relativeSource));
    record.metadataHash = core::FormatSha256Hex(core::Sha256(metadataBytes));
    for (const auto& file : package.files) {
        DUCT_TRY_ASSIGN(auto locator, io::PathToGenericUtf8(file.relativePath));
        record.inputHashes.emplace(locator, core::FormatSha256Hex(core::Sha256(file.bytes)));
        prepared.updates.push_back(
            {(archive / "package" / file.relativePath).lexically_relative(root), file.bytes});
        prepared.packageContentFiles.push_back(file.sourcePath);
    }
    prepared.updates.push_back(
        {SourceMetaPathFor(archive / "package" / source.filename()).lexically_relative(root),
         metadataBytes});
    DUCT_TRY_ASSIGN(auto recordBytes, SerializeAssetTrashRecord(record));
    prepared.updates.push_back(
        {(archive / "record.json").lexically_relative(root), std::move(recordBytes)});
    prepared.updates.push_back({relativeSource, std::nullopt});
    prepared.updates.push_back({SourceMetaPathFor(relativeSource), std::nullopt});
    prepared.package = std::move(package);
    prepared.metadataBytes = std::move(metadataBytes);
    return Result<PreparedTrashArchive>::Ok(std::move(prepared));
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

auto RenameProjectFolder(const ProjectAssetFolderRenameRequest& request,
                         const std::atomic_bool& cancelled)
    -> Result<ProjectAssetFolderRenameOutcome> {
    using namespace asset_database;
    if (FolderNameIsIllegal(request.newName) || request.folderPath.empty() ||
        request.folderPath.is_absolute() || request.newName.empty())
        return Result<ProjectAssetFolderRenameOutcome>::Err(
            PathError("Folder rename requires a Content folder and a legal name"));
    DUCT_TRY_ASSIGN(auto namePath, io::PathFromUtf8(request.newName));
    if (namePath.empty() || namePath != namePath.filename() || namePath.filename() == "." ||
        namePath.filename() == "..")
        return Result<ProjectAssetFolderRenameOutcome>::Err(
            PathError("Folder name must be a single path component"));
    std::error_code ec;
    const auto root = std::filesystem::canonical(request.projectRoot, ec);
    if (ec)
        return Result<ProjectAssetFolderRenameOutcome>::Err(FileError(ec.message()));
    const auto content =
        request.contentRoot.is_absolute() ? request.contentRoot : root / request.contentRoot;
    const auto folder = root / request.folderPath;
    const auto destination = RelocateUnder(folder, folder, folder.parent_path() / namePath);
    if (!IsContained(root, content) || !IsContained(content, folder) ||
        !IsContained(content, destination) || folder == destination)
        return Result<ProjectAssetFolderRenameOutcome>::Err(
            PathError("Folder rename cannot target Content root or leave Content"));
    DUCT_TRY_ASSIGN(auto writer, ProjectAssetWriteSession::Begin(root));
    const auto folderStatus = std::filesystem::symlink_status(folder, ec);
    if (ec || !std::filesystem::is_directory(folderStatus) ||
        std::filesystem::is_symlink(folderStatus))
        return Result<ProjectAssetFolderRenameOutcome>::Err(
            FileError("Folder rename requires an existing Content directory"));
    const bool destinationExists = std::filesystem::exists(destination, ec);
    if (ec || destinationExists)
        return Result<ProjectAssetFolderRenameOutcome>::Err(
            FileError("Folder destination already exists"));
    std::vector<std::filesystem::path> directories{folder};
    std::vector<std::filesystem::path> files;
    std::filesystem::recursive_directory_iterator it(folder, ec), end;
    if (ec)
        return Result<ProjectAssetFolderRenameOutcome>::Err(
            FileError("Cannot read folder contents: " + ec.message()));
    std::size_t visited = 0;
    while (it != end) {
        if (cancelled.load())
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                ErrorCode::OperationCancelled, "Folder rename cancelled", ErrorSubsystem::Tooling);
        if (++visited > 10000)
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                FileError("Folder rename exceeds the write-set entry limit"));
        const auto status = it->symlink_status(ec);
        if (ec || std::filesystem::is_symlink(status))
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                FileError("Folder rename cannot inspect a path or symbolic link"));
        if (std::filesystem::is_directory(status))
            directories.push_back(it->path());
        else if (std::filesystem::is_regular_file(status))
            files.push_back(it->path());
        else
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                FileError("Folder rename requires a tree of regular files and directories"));
        it.increment(ec);
        if (ec)
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                FileError("Cannot read folder contents: " + ec.message()));
    }
    std::vector<std::filesystem::path> newDirectories;
    for (const auto& directory : directories) {
        const auto relocated = RelocateUnder(directory, folder, destination);
        if (!IsContained(content, relocated))
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                PathError("Folder rename destination escapes Content"));
        newDirectories.push_back(relocated.lexically_relative(root));
        const bool exists = std::filesystem::exists(relocated, ec);
        if (ec || exists)
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                FileError("Folder destination already exists"));
    }
    std::size_t unregistered = 0;
    std::vector<ProjectAssetFileUpdate> updates;
    for (const auto& file : files) {
        if (cancelled.load())
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                ErrorCode::OperationCancelled, "Folder rename cancelled", ErrorSubsystem::Tooling);
        DUCT_TRY_ASSIGN(auto bytes, ReadOperationFile(file));
        const auto relocated = RelocateUnder(file, folder, destination);
        if (!IsContained(content, relocated))
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                PathError("Folder rename destination escapes Content"));
        const bool exists = std::filesystem::exists(relocated, ec);
        if (ec || exists)
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                FileError("Folder destination already exists"));
        updates.push_back({relocated.lexically_relative(root), std::move(bytes)});
        updates.push_back({file.lexically_relative(root), std::nullopt});
        if (IsSidecarPath(file))
            continue;
        const bool sidecarExists = std::filesystem::exists(SourceMetaPathFor(file), ec);
        if (ec)
            return Result<ProjectAssetFolderRenameOutcome>::Err(FileError(ec.message()));
        if (!sidecarExists) {
            ++unregistered;
            continue;
        }
        DUCT_TRY_ASSIGN(auto metadata, LoadSourceMeta(file));
        DUCT_TRY(ValidateProjectAssetIdentity(root, file, metadata.assetId));
        for (const auto& [key, id] : metadata.subassets) {
            (void)key;
            DUCT_TRY(ValidateProjectAssetIdentity(root, file, id));
        }
    }
    const auto indexPath = AssetDatabasePathForProject(root);
    const bool indexExists = std::filesystem::exists(indexPath, ec);
    if (ec)
        return Result<ProjectAssetFolderRenameOutcome>::Err(FileError(ec.message()));
    if (indexExists) {
        DUCT_TRY_ASSIGN(auto database, LoadOrCreateProjectAssetDatabase(root));
        DUCT_TRY_ASSIGN(auto fromLocator, io::PathToGenericUtf8(request.folderPath));
        DUCT_TRY_ASSIGN(auto toLocator,
                        io::PathToGenericUtf8(destination.lexically_relative(root)));
        auto entries = database.GetEntries();
        std::set<std::string> remapped;
        std::map<std::string, std::string> relocatedSources;
        for (const auto& entry : entries) {
            auto relocated = RelocateGenericLocator(entry.sourcePath, fromLocator, toLocator);
            if (!relocated)
                continue;
            auto [mapped, inserted] = relocatedSources.emplace(*relocated, entry.sourcePath);
            if (!inserted && mapped->second != entry.sourcePath)
                return Result<ProjectAssetFolderRenameOutcome>::Err(
                    FileError("Folder rename collides with an indexed identity"));
            remapped.insert(*relocated);
        }
        for (const auto& entry : entries) {
            if (RelocateGenericLocator(entry.sourcePath, fromLocator, toLocator))
                continue;
            if (remapped.contains(entry.sourcePath))
                return Result<ProjectAssetFolderRenameOutcome>::Err(
                    FileError("Folder destination has an indexed identity"));
        }
        if (!remapped.empty()) {
            for (auto& entry : entries) {
                auto relocated = RelocateGenericLocator(entry.sourcePath, fromLocator, toLocator);
                if (relocated)
                    entry.sourcePath = std::move(*relocated);
            }
            database.SetEntries(std::move(entries));
            DUCT_TRY_ASSIGN(auto index, WriteAssetDatabaseToJson(database));
            updates.push_back({indexPath.lexically_relative(root), std::move(index)});
        }
    }
    if (updates.size() + newDirectories.size() > 10000)
        return Result<ProjectAssetFolderRenameOutcome>::Err(
            FileError("Folder rename exceeds the write-set entry limit"));
    DUCT_TRY_ASSIGN(auto committed, writer->Commit(updates, cancelled, newDirectories));
    ProjectAssetFolderRenameOutcome outcome;
    outcome.unregisteredFileCount = unregistered;
    outcome.cleanupDiagnostic = std::move(committed.cleanupDiagnostic);
    auto removed = RemoveEmptiedDirectories(std::move(directories));
    if (removed.IsErr()) {
        if (!outcome.cleanupDiagnostic.empty())
            outcome.cleanupDiagnostic += " ";
        outcome.cleanupDiagnostic += std::string(removed.GetError().Message());
    }
    return Result<ProjectAssetFolderRenameOutcome>::Ok(std::move(outcome));
}

auto CollectProjectFolderTrash(const ProjectAssetFolderTrashRequest& request,
                               const std::atomic_bool& cancelled)
    -> Result<ProjectAssetFolderTrashPlan> {
    using namespace asset_database;
    if (request.folderPath.empty() || request.folderPath.is_absolute())
        return Result<ProjectAssetFolderTrashPlan>::Err(
            PathError("Folder trash requires a Content folder"));
    std::error_code ec;
    const auto root = std::filesystem::canonical(request.projectRoot, ec);
    if (ec)
        return Result<ProjectAssetFolderTrashPlan>::Err(FileError(ec.message()));
    const auto content =
        request.contentRoot.is_absolute() ? request.contentRoot : root / request.contentRoot;
    const auto folder = root / request.folderPath;
    if (!IsContained(root, content) || !IsContained(content, folder) || folder == content)
        return Result<ProjectAssetFolderTrashPlan>::Err(
            PathError("Folder trash cannot target Content root or leave Content"));
    const auto folderStatus = std::filesystem::symlink_status(folder, ec);
    if (ec || !std::filesystem::is_directory(folderStatus) ||
        std::filesystem::is_symlink(folderStatus))
        return Result<ProjectAssetFolderTrashPlan>::Err(
            FileError("Folder trash requires an existing Content directory"));
    ProjectAssetFolderTrashPlan plan;
    plan.folder = folder;
    plan.directories.push_back(folder);
    std::vector<std::filesystem::path> files;
    std::filesystem::recursive_directory_iterator it(folder, ec), end;
    if (ec)
        return Result<ProjectAssetFolderTrashPlan>::Err(
            FileError("Cannot read folder contents: " + ec.message()));
    std::size_t visited = 0;
    while (it != end) {
        if (cancelled.load())
            return Result<ProjectAssetFolderTrashPlan>::Err(
                ErrorCode::OperationCancelled, "Folder trash cancelled", ErrorSubsystem::Tooling);
        if (++visited > 10000)
            return Result<ProjectAssetFolderTrashPlan>::Err(
                FileError("Folder trash exceeds the write-set entry limit"));
        const auto status = it->symlink_status(ec);
        if (ec || std::filesystem::is_symlink(status))
            return Result<ProjectAssetFolderTrashPlan>::Err(
                FileError("Folder trash cannot inspect a path or symbolic link"));
        if (std::filesystem::is_directory(status))
            plan.directories.push_back(it->path());
        else if (std::filesystem::is_regular_file(status))
            files.push_back(it->path());
        else
            return Result<ProjectAssetFolderTrashPlan>::Err(
                FileError("Folder trash requires a tree of regular files and directories"));
        it.increment(ec);
        if (ec)
            return Result<ProjectAssetFolderTrashPlan>::Err(
                FileError("Cannot read folder contents: " + ec.message()));
    }
    std::set<std::filesystem::path> ownedInputs;
    std::vector<core::AssetId> sourceIds;
    std::vector<std::filesystem::path> unregistered;
    for (const auto& file : files) {
        if (cancelled.load())
            return Result<ProjectAssetFolderTrashPlan>::Err(
                ErrorCode::OperationCancelled, "Folder trash cancelled", ErrorSubsystem::Tooling);
        if (IsSidecarPath(file)) {
            auto source = file;
            source.replace_extension();
            const bool sourceExists = std::filesystem::is_regular_file(source, ec);
            if (ec)
                return Result<ProjectAssetFolderTrashPlan>::Err(FileError(ec.message()));
            if (!sourceExists)
                unregistered.push_back(file);
            continue;
        }
        const bool sidecarExists = std::filesystem::exists(SourceMetaPathFor(file), ec);
        if (ec)
            return Result<ProjectAssetFolderTrashPlan>::Err(FileError(ec.message()));
        if (!sidecarExists)
            continue;
        DUCT_TRY_ASSIGN(auto metadata, LoadSourceMeta(file));
        DUCT_TRY(ValidateProjectAssetIdentity(root, file, metadata.assetId));
        for (const auto& [key, id] : metadata.subassets) {
            (void)key;
            DUCT_TRY(ValidateProjectAssetIdentity(root, file, id));
        }
        if (std::ranges::find(sourceIds, metadata.assetId) != sourceIds.end())
            return Result<ProjectAssetFolderTrashPlan>::Err(
                FileError("Folder trash found a duplicated source identity"));
        sourceIds.push_back(metadata.assetId);
        DUCT_TRY_ASSIGN(auto inputs, ListSourcePackageInputs(file));
        ownedInputs.insert(inputs.begin(), inputs.end());
        ProjectAssetFolderTrashSource source;
        source.sourceId = metadata.assetId;
        source.sourcePath = file.lexically_relative(root);
        source.identities.push_back(metadata.assetId);
        for (const auto& [key, id] : metadata.subassets) {
            (void)key;
            source.identities.push_back(id);
        }
        plan.sources.push_back(std::move(source));
    }
    for (const auto& file : files) {
        if (IsSidecarPath(file))
            continue;
        const bool sidecarExists = std::filesystem::exists(SourceMetaPathFor(file), ec);
        if (ec)
            return Result<ProjectAssetFolderTrashPlan>::Err(FileError(ec.message()));
        if (sidecarExists)
            continue;
        const auto canonical = std::filesystem::canonical(file, ec);
        if (ec)
            return Result<ProjectAssetFolderTrashPlan>::Err(FileError(ec.message()));
        if (ownedInputs.contains(canonical))
            continue;
        unregistered.push_back(file);
    }
    if (!unregistered.empty()) {
        DUCT_TRY_ASSIGN(auto message,
                        ListingMessage("Folder contains unregistered files: ", root, unregistered));
        return Result<ProjectAssetFolderTrashPlan>::Err(FileError(std::move(message)));
    }
    return Result<ProjectAssetFolderTrashPlan>::Ok(std::move(plan));
}

auto TrashProjectFolder(
    const ProjectAssetFolderTrashRequest& request,
    const std::function<Result<void>(std::span<const core::AssetId>,
                                     std::span<const std::filesystem::path>)>& validateReferences,
    const std::atomic_bool& cancelled) -> Result<asset_database::ProjectAssetCommitOutcome> {
    using namespace asset_database;
    if (!validateReferences)
        return Result<ProjectAssetCommitOutcome>::Err(
            FileError("Folder trash requires a complete reference check"));
    std::error_code ec;
    const auto root = std::filesystem::canonical(request.projectRoot, ec);
    if (ec)
        return Result<ProjectAssetCommitOutcome>::Err(FileError(ec.message()));
    DUCT_TRY_ASSIGN(auto writer, ProjectAssetWriteSession::Begin(root));
    DUCT_TRY_ASSIGN(auto plan, CollectProjectFolderTrash(request, cancelled));
    std::vector<core::AssetId> identities;
    std::vector<ProjectAssetFileUpdate> updates;
    std::vector<PreparedTrashArchive> prepared;
    std::set<std::filesystem::path> deleteTargets;
    for (std::size_t index = 0; index < plan.sources.size(); ++index) {
        if (cancelled.load())
            return Result<ProjectAssetCommitOutcome>::Err(
                ErrorCode::OperationCancelled, "Folder trash cancelled", ErrorSubsystem::Tooling);
        const auto& source = plan.sources[index];
        const auto absolute = root / source.sourcePath;
        DUCT_TRY_ASSIGN(auto archive,
                        PrepareTrashArchive(
                            root, absolute, source.sourcePath, source.sourceId,
                            writer->StagingRoot() / "inputs" / std::to_string(index), cancelled));
        for (const auto id : archive.identities)
            identities.push_back(id);
        for (auto& update : archive.updates) {
            if (!update.bytes)
                deleteTargets.insert(update.relativePath);
            updates.push_back(std::move(update));
        }
        prepared.push_back(std::move(archive));
    }
    for (const auto& archive : prepared) {
        for (const auto& packageFile : archive.packageContentFiles) {
            if (!IsContained(plan.folder, packageFile) && packageFile != plan.folder)
                continue;
            const auto relative = packageFile.lexically_relative(root);
            if (deleteTargets.contains(relative))
                continue;
            deleteTargets.insert(relative);
            updates.push_back({relative, std::nullopt});
        }
    }
    const std::array deletion{plan.folder};
    DUCT_TRY(validateReferences(identities, deletion));
    for (const auto& archive : prepared) {
        DUCT_TRY(ValidateSourcePackage(archive.package, cancelled));
        DUCT_TRY_ASSIGN(auto current, LoadSourceMeta(archive.package.files.front().sourcePath));
        DUCT_TRY_ASSIGN(auto currentBytes, SerializeSourceMeta(current));
        if (currentBytes != archive.metadataBytes)
            return Result<ProjectAssetCommitOutcome>::Err(
                FileError("Trash metadata changed before publication"));
    }
    if (updates.size() > 10000)
        return Result<ProjectAssetCommitOutcome>::Err(
            FileError("Folder trash exceeds the write-set entry limit"));
    ProjectAssetCommitOutcome outcome;
    if (!updates.empty()) {
        DUCT_TRY_ASSIGN(outcome, writer->Commit(updates, cancelled));
    }
    auto removed = RemoveEmptiedDirectories(std::move(plan.directories));
    if (removed.IsErr()) {
        if (!outcome.cleanupDiagnostic.empty())
            outcome.cleanupDiagnostic += " ";
        outcome.cleanupDiagnostic += std::string(removed.GetError().Message());
    }
    return Result<ProjectAssetCommitOutcome>::Ok(std::move(outcome));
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
    DUCT_TRY_ASSIGN(auto prepared,
                    PrepareTrashArchive(root, source, request.sourcePath, request.expectedSourceId,
                                        writer->StagingRoot() / "inputs", cancelled));
    DUCT_TRY(validateReferences(prepared.identities));
    DUCT_TRY(ValidateSourcePackage(prepared.package, cancelled));
    DUCT_TRY_ASSIGN(auto current, LoadSourceMeta(source));
    DUCT_TRY_ASSIGN(auto currentBytes, SerializeSourceMeta(current));
    if (currentBytes != prepared.metadataBytes)
        return Result<ProjectAssetCommitOutcome>::Err(
            FileError("Trash metadata changed before publication"));
    return writer->Commit(prepared.updates, cancelled);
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
