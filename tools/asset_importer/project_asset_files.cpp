#include "project_asset_files.h"

#include "engine/core/config/project_config.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/io/path_codec.h"
#include "material_asset_output.h"
#include "source_package.h"
#include "source_path_internal.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_database/project_asset_trash.h"
#include "tools/asset_manifest_io/asset_manifest_json.h"
#include "tools/asset_manifest_io/gltf_source_description.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <functional>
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
// Same error mapping as the write session: path/symlink -> InvalidPath; filesystem
// inspect/read/remove -> PlatformFailure; limits and persistent payload -> InvalidData;
// destination/identity collision -> AlreadyExists; missing -> FileNotFound;
// identity/metadata race or mixed precondition -> InvalidState.

[[nodiscard]] auto SameFilename(const std::filesystem::path& left,
                                const std::filesystem::path& right) noexcept -> bool {
    return left.filename().native() == right.filename().native();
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
auto UnderTree(const std::filesystem::path& root, const std::filesystem::path& path) -> bool {
    const auto relative = path.lexically_relative(root);
    if (relative.empty() || relative.is_absolute())
        return false;
    if (relative == ".")
        return true;
    return std::ranges::none_of(relative,
                                [](const auto& part) { return part == ".." || part == "."; });
}
auto IsArtifactCacheLocator(std::string_view locator) -> bool {
    return locator == ".duct/artifacts" || locator.starts_with(".duct/artifacts/");
}
auto ValidateMetadataIdentities(const asset_database::IdentityIndex& index,
                                const std::filesystem::path& source,
                                const asset_database::SourceMeta& metadata) -> Result<void> {
    DUCT_TRY(index.Validate(source, metadata.assetId));
    for (const auto& [key, id] : metadata.subassets) {
        (void)key;
        DUCT_TRY(index.Validate(source, id));
    }
    return Result<void>::Ok();
}

// Publication rechecks the live sidecar against the bytes prepared for the write set.
auto ValidateSourceMetadataUnchanged(const std::filesystem::path& source,
                                     const std::vector<std::byte>& expectedBytes,
                                     std::string_view message) -> Result<void> {
    DUCT_TRY_ASSIGN(auto current, asset_database::LoadSourceMeta(source));
    DUCT_TRY_ASSIGN(auto currentBytes, asset_database::SerializeSourceMeta(current));
    if (currentBytes != expectedBytes)
        return Result<void>::Err(
            Error(ErrorCode::InvalidState, std::string(message), ErrorSubsystem::Tooling));
    return Result<void>::Ok();
}

auto ValidateAttachedFilesCaptured(const asset_database::SourceMeta& metadata,
                                   const SourcePackage& package) -> Result<void> {
    for (const auto& locator : metadata.attachedFiles) {
        DUCT_TRY_ASSIGN(auto relative, io::PathFromUtf8(locator));
        if (std::ranges::none_of(package.files, [&](const auto& file) {
                return &file != &package.files.front() && file.relativePath == relative;
            })) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Recorded attached input is not in the current package; reimport before moving "
                "or deleting the source",
                ErrorSubsystem::Tooling);
        }
    }
    return Result<void>::Ok();
}
auto ContentReferenceKind(std::string_view extension) -> std::string_view {
    if (extension == ".gltf" || extension == ".glb")
        return "gltf";
    if (extension == ".ductmeta")
        return "sidecar";
    if (extension == ".ductscene")
        return "scene";
    if (extension == ".ductmanifest")
        return "manifest";
    if (extension == ".ductmat")
        return "material";
    if (extension == ".ductbake")
        return "bake_recipe";
    constexpr std::array leaves{".bin", ".png", ".jpg",      ".jpeg",    ".tga",    ".bmp",
                                ".hdr", ".exr", ".ductmesh", ".ducttex", ".ductenv"};
    if (std::ranges::find(leaves, extension) != leaves.end())
        return "leaf";
    return "unsupported";
}
auto RelocateRelativeLocator(const std::filesystem::path& parent, std::string_view locator,
                             const std::filesystem::path& fromFolder,
                             const std::filesystem::path& toFolder)
    -> Result<std::optional<std::string>> {
    DUCT_TRY_ASSIGN(auto relative, io::PathFromUtf8(locator));
    const auto resolved = (parent / relative).lexically_normal();
    if (!UnderTree(fromFolder, resolved))
        return Result<std::optional<std::string>>::Ok(std::nullopt);
    const auto newParent =
        UnderTree(fromFolder, parent) ? RelocateUnder(parent, fromFolder, toFolder) : parent;
    const auto newTarget = RelocateUnder(resolved, fromFolder, toFolder);
    DUCT_TRY_ASSIGN(auto next, io::PathToGenericUtf8(newTarget.lexically_relative(newParent)));
    if (next == locator)
        return Result<std::optional<std::string>>::Ok(std::nullopt);
    return Result<std::optional<std::string>>::Ok(std::move(next));
}
auto CommitRelativePath(const std::filesystem::path& absolute, const std::filesystem::path& root,
                        const std::filesystem::path& fromFolder,
                        const std::filesystem::path& toFolder) -> std::filesystem::path {
    const auto relocated =
        UnderTree(fromFolder, absolute) ? RelocateUnder(absolute, fromFolder, toFolder) : absolute;
    return relocated.lexically_relative(root);
}
auto RemoveEmptiedDirectories(std::vector<std::filesystem::path> directories) -> Result<void> {
    std::ranges::sort(directories, [](const auto& left, const auto& right) {
        return std::distance(left.begin(), left.end()) > std::distance(right.begin(), right.end());
    });
    for (const auto& directory : directories) {
        std::error_code ec;
        std::filesystem::remove(directory, ec);
        if (ec)
            return Result<void>::Err(Error(ErrorCode::PlatformFailure,
                                           "Cannot remove emptied folder: " + ec.message(),
                                           ErrorSubsystem::Tooling));
    }
    return Result<void>::Ok();
}
auto ExceedsBudget(std::uint64_t used, std::uint64_t add, std::uint64_t limit) -> bool {
    return add > limit || used > limit - add;
}
struct PrepareBudgetAccount {
    asset_database::PrepareBudget limits;
    std::size_t fileCount = 0;
    std::uint64_t inputBytes = 0;
    std::uint64_t stagingBytes = 0;
    std::uint64_t residentBytes = 0;

    auto ConsumeCount(std::size_t count = 1) -> Result<void> {
        if (ExceedsBudget(fileCount, count, limits.maxFileCount))
            return Result<void>::Err(Error(ErrorCode::InvalidData,
                                           "Asset prepare exceeds the file-count budget",
                                           ErrorSubsystem::Tooling));
        fileCount += count;
        return Result<void>::Ok();
    }
    auto ConsumeInput(std::uint64_t size) -> Result<void> {
        if (size > limits.maxFileBytes)
            return Result<void>::Err(Error(ErrorCode::InvalidData,
                                           "Asset prepare exceeds the per-file byte budget",
                                           ErrorSubsystem::Tooling));
        if (ExceedsBudget(inputBytes, size, limits.maxInputBytes))
            return Result<void>::Err(Error(ErrorCode::InvalidData,
                                           "Asset prepare exceeds the input byte budget",
                                           ErrorSubsystem::Tooling));
        inputBytes += size;
        return Result<void>::Ok();
    }
    auto ConsumeResident(std::uint64_t size) -> Result<void> {
        if (ExceedsBudget(residentBytes, size, limits.maxResidentBytes))
            return Result<void>::Err(Error(ErrorCode::InvalidData,
                                           "Asset prepare exceeds the resident memory budget",
                                           ErrorSubsystem::Tooling));
        residentBytes += size;
        return Result<void>::Ok();
    }
    auto ConsumeStaging(std::uint64_t size) -> Result<void> {
        if (ExceedsBudget(stagingBytes, size, limits.maxStagingBytes))
            return Result<void>::Err(Error(ErrorCode::InvalidData,
                                           "Asset prepare exceeds the staging byte budget",
                                           ErrorSubsystem::Tooling));
        stagingBytes += size;
        return Result<void>::Ok();
    }
    auto ChargeRead(std::uint64_t size) -> Result<void> {
        DUCT_TRY(ConsumeInput(size));
        return ConsumeResident(size);
    }
};
auto FileSizeOrError(const std::filesystem::path& path) -> Result<std::uint64_t> {
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec)
        return Result<std::uint64_t>::Err(
            Error(ErrorCode::PlatformFailure, "Cannot inspect asset prepare input: " + ec.message(),
                  ErrorSubsystem::Tooling));
    return Result<std::uint64_t>::Ok(size);
}
auto ChargeExistingFile(PrepareBudgetAccount& budget, const std::filesystem::path& path)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto size, FileSizeOrError(path));
    return budget.ChargeRead(size);
}
auto ReadOperationFile(const std::filesystem::path& path, PrepareBudgetAccount& budget)
    -> Result<std::vector<std::byte>> {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto count = input.tellg();
    if (!input || count < 0)
        return Result<std::vector<std::byte>>::Err(Error(ErrorCode::PlatformFailure,
                                                         "Cannot read bounded asset operation file",
                                                         ErrorSubsystem::Tooling));
    const auto size = static_cast<std::uint64_t>(count);
    DUCT_TRY(budget.ChargeRead(size));
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    input.seekg(0);
    input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!input || input.peek() != std::char_traits<char>::eof())
        return Result<std::vector<std::byte>>::Err(Error(
            ErrorCode::InvalidState, "Asset operation input changed", ErrorSubsystem::Tooling));
    return Result<std::vector<std::byte>>::Ok(std::move(bytes));
}
auto ListSourcePackageInputs(const std::filesystem::path& source, PrepareBudgetAccount& budget)
    -> Result<std::vector<std::filesystem::path>> {
    std::error_code ec;
    const auto absolute = std::filesystem::canonical(source, ec);
    if (ec)
        return Result<std::vector<std::filesystem::path>>::Err(
            Error(ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::Tooling));
    std::vector<std::filesystem::path> inputs{absolute};
    if (detail::LowerExtension(absolute) == ".ductscene") {
        DUCT_TRY_ASSIGN(auto size, FileSizeOrError(absolute));
        DUCT_TRY(budget.ConsumeInput(size));
        return Result<std::vector<std::filesystem::path>>::Ok(std::move(inputs));
    }
    DUCT_TRY_ASSIGN(auto bytes, ReadOperationFile(absolute, budget));
    DUCT_TRY_ASSIGN(auto description, asset_manifest_io::ParseGltfSourceDescription(bytes));
    for (const auto& uri : description.externalInputUris) {
        DUCT_TRY_ASSIGN(auto input, ResolveTextureUriToFile(absolute, uri));
        const auto canonical = std::filesystem::canonical(input, ec);
        if (ec)
            return Result<std::vector<std::filesystem::path>>::Err(Error(
                ErrorCode::PlatformFailure, "Cannot inspect source package input: " + ec.message(),
                ErrorSubsystem::Tooling));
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
    std::vector<asset_database::FileUpdate> updates;
    std::vector<std::filesystem::path> packageContentFiles;
};
auto ChargePackageSnapshot(PrepareBudgetAccount& budget,
                           const std::vector<std::filesystem::path>& inputs) -> Result<void> {
    std::uint64_t packageBytes = 0;
    for (std::size_t index = 0; index < inputs.size(); ++index) {
        DUCT_TRY_ASSIGN(auto size, FileSizeOrError(inputs[index]));
        if (size > budget.limits.maxFileBytes)
            return Result<void>::Err(Error(ErrorCode::InvalidData,
                                           "Asset prepare exceeds the per-file byte budget",
                                           ErrorSubsystem::Tooling));
        if (index > 0)
            DUCT_TRY(budget.ConsumeInput(size));
        if (ExceedsBudget(packageBytes, size, budget.limits.maxResidentBytes))
            return Result<void>::Err(Error(ErrorCode::InvalidData,
                                           "Asset prepare exceeds the resident memory budget",
                                           ErrorSubsystem::Tooling));
        packageBytes += size;
    }
    DUCT_TRY(budget.ConsumeResident(packageBytes));
    return budget.ConsumeStaging(packageBytes);
}
auto PrepareTrashArchive(const std::filesystem::path& root, const std::filesystem::path& source,
                         const std::filesystem::path& relativeSource, core::AssetId expectedId,
                         const std::filesystem::path& stagingInputs,
                         const std::atomic_bool& cancelled, PrepareBudgetAccount& budget)
    -> Result<PreparedTrashArchive> {
    using namespace asset_database;
    std::error_code ec;
    const auto archive = TrashRoot(root, expectedId);
    const bool exists = std::filesystem::exists(archive / "record.json", ec);
    if (ec || exists)
        return Result<PreparedTrashArchive>::Err(Error(
            ErrorCode::AlreadyExists, "Asset already has a Trash record", ErrorSubsystem::Tooling));
    DUCT_TRY_ASSIGN(auto rawMetadata, ReadOperationFile(SourceMetaPathFor(source), budget));
    const auto metadataHash = core::FormatSha256Hex(core::Sha256(rawMetadata));
    DUCT_TRY_ASSIGN(auto metadata, ParseSourceMeta(rawMetadata));
    if (metadata.assetId != expectedId)
        return Result<PreparedTrashArchive>::Err(Error(
            ErrorCode::InvalidState, "Trash source identity changed", ErrorSubsystem::Tooling));
    DUCT_TRY_ASSIGN(auto metadataBytes, SerializeSourceMeta(metadata));
    DUCT_TRY_ASSIGN(auto inputs, ListSourcePackageInputs(source, budget));
    DUCT_TRY(ChargePackageSnapshot(budget, inputs));
    DUCT_TRY_ASSIGN(auto package, CaptureSourcePackage(source, stagingInputs, cancelled));
    DUCT_TRY(ValidateAttachedFilesCaptured(metadata, package));
    PreparedTrashArchive prepared;
    prepared.identities.push_back(metadata.assetId);
    for (const auto& [key, id] : metadata.subassets) {
        (void)key;
        prepared.identities.push_back(id);
    }
    TrashRecord record;
    record.sourceId = metadata.assetId;
    DUCT_TRY_ASSIGN(record.sourcePath, io::PathToGenericUtf8(relativeSource));
    record.metadataHash = core::FormatSha256Hex(core::Sha256(metadataBytes));
    for (const auto& file : package.files) {
        DUCT_TRY_ASSIGN(auto locator, io::PathToGenericUtf8(file.relativePath));
        record.inputHashes.emplace(locator, core::FormatSha256Hex(core::Sha256(file.bytes)));
        DUCT_TRY(budget.ConsumeCount());
        prepared.updates.push_back(
            {(archive / "package" / file.relativePath).lexically_relative(root), file.bytes});
        prepared.packageContentFiles.push_back(file.sourcePath);
        if (std::ranges::find(metadata.attachedFiles, locator) != metadata.attachedFiles.end()) {
            DUCT_TRY(budget.ConsumeCount());
            prepared.updates.push_back({file.sourcePath.lexically_relative(root),
                                        std::nullopt,
                                        {},
                                        core::FormatSha256Hex(core::Sha256(file.bytes))});
        }
    }
    DUCT_TRY(budget.ConsumeCount());
    prepared.updates.push_back(
        {SourceMetaPathFor(archive / "package" / source.filename()).lexically_relative(root),
         metadataBytes});
    DUCT_TRY_ASSIGN(auto recordBytes, SerializeTrashRecord(record));
    DUCT_TRY(budget.ConsumeCount());
    prepared.updates.push_back(
        {(archive / "record.json").lexically_relative(root), std::move(recordBytes)});
    DUCT_TRY(budget.ConsumeCount());
    prepared.updates.push_back({relativeSource,
                                std::nullopt,
                                {},
                                core::FormatSha256Hex(core::Sha256(package.files.front().bytes))});
    DUCT_TRY(budget.ConsumeCount());
    prepared.updates.push_back({SourceMetaPathFor(relativeSource), std::nullopt, {}, metadataHash});
    prepared.package = std::move(package);
    prepared.metadataBytes = std::move(metadataBytes);
    return Result<PreparedTrashArchive>::Ok(std::move(prepared));
}

auto PrepareRelocatedDefaultSceneUpdate(const std::filesystem::path& root,
                                        const std::filesystem::path& manifestRelative,
                                        const std::filesystem::path& relocatedDefaultScene,
                                        core::ProjectId expectedProjectId,
                                        PrepareBudgetAccount& budget)
    -> Result<asset_database::FileUpdate> {
    if (manifestRelative.empty() || manifestRelative.is_absolute() ||
        manifestRelative.has_root_name() || expectedProjectId.IsNull())
        return Result<asset_database::FileUpdate>::Err(
            Error(ErrorCode::InvalidPath,
                  "Project manifest rewrite requires a project-relative path and ProjectId",
                  ErrorSubsystem::Tooling));
    const auto manifestPath = root / manifestRelative;
    DUCT_TRY_ASSIGN(auto bytes, ReadOperationFile(manifestPath, budget));
    const auto digest = core::FormatSha256Hex(core::Sha256(bytes));
    DUCT_TRY_ASSIGN(auto project, config::ParseProjectManifest(bytes, manifestPath));
    if (project.id != expectedProjectId)
        return Result<asset_database::FileUpdate>::Err(Error(
            ErrorCode::InvalidState, "Project identity changed before default scene relocation",
            ErrorSubsystem::Tooling));
    project.defaultScene = relocatedDefaultScene;
    DUCT_TRY_ASSIGN(auto after, config::BuildProjectManifestBytes(project));
    return Result<asset_database::FileUpdate>::Ok({manifestRelative, std::move(after), {}, digest});
}
} // namespace

auto MoveProjectAsset(
    const ProjectAssetMoveRequest& request, const std::atomic_bool& cancelled,
    const std::function<Result<void>(std::span<const std::filesystem::path>)>& validateReferences)
    -> Result<asset_database::CommitOutcome> {
    using namespace asset_database;
    std::error_code ec;
    const auto root = std::filesystem::canonical(request.projectRoot, ec);
    if (ec)
        return Result<CommitOutcome>::Err(
            Error(ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::Tooling));
    const auto content =
        request.contentRoot.is_absolute() ? request.contentRoot : root / request.contentRoot;
    const auto source = root / request.sourcePath;
    const auto destination = root / request.destinationPath;
    if (request.sourcePath.is_absolute() || request.destinationPath.is_absolute() ||
        !io::IsPathStrictlyContained(root, content) ||
        !io::IsPathStrictlyContained(content, source) ||
        !io::IsPathStrictlyContained(content, destination) || request.expectedSourceId.IsNull() ||
        source == destination || source.extension() != destination.extension())
        return Result<CommitOutcome>::Err(
            Error(ErrorCode::InvalidState,
                  "Asset relocation requires distinct Content paths with the same source extension",
                  ErrorSubsystem::Tooling));
    DUCT_TRY_ASSIGN(auto writer, WriteSession::Begin(root));
    PrepareBudgetAccount budget{PrepareBudget{}};
    const bool destinationExists = std::filesystem::exists(destination, ec);
    if (ec)
        return Result<CommitOutcome>::Err(
            Error(ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::Tooling));
    const bool caseOnly = destinationExists && source.parent_path() == destination.parent_path() &&
                          std::filesystem::equivalent(source, destination, ec);
    if (ec || (destinationExists && !caseOnly))
        return Result<CommitOutcome>::Err(Error(
            ErrorCode::AlreadyExists, "Asset destination already exists", ErrorSubsystem::Tooling));
    const bool sidecarExists = std::filesystem::exists(SourceMetaPathFor(destination), ec);
    if (ec || (sidecarExists && !caseOnly))
        return Result<CommitOutcome>::Err(Error(ErrorCode::AlreadyExists,
                                                "Asset destination identity already exists",
                                                ErrorSubsystem::Tooling));
    DUCT_TRY_ASSIGN(auto rawMetadata, ReadOperationFile(SourceMetaPathFor(source), budget));
    const auto metadataHash = core::FormatSha256Hex(core::Sha256(rawMetadata));
    DUCT_TRY_ASSIGN(auto metadata, ParseSourceMeta(rawMetadata));
    if (metadata.assetId != request.expectedSourceId)
        return Result<CommitOutcome>::Err(Error(ErrorCode::InvalidState,
                                                "Asset source identity changed before relocation",
                                                ErrorSubsystem::Tooling));
    DUCT_TRY_ASSIGN(auto identityIndex, IdentityIndex::Build(root));
    DUCT_TRY(ValidateMetadataIdentities(identityIndex, source, metadata));
    DUCT_TRY_ASSIGN(auto metadataBefore, SerializeSourceMeta(metadata));
    DUCT_TRY_ASSIGN(auto package,
                    CaptureSourcePackage(source, writer->StagingRoot() / "inputs", cancelled));
    DUCT_TRY(ValidateAttachedFilesCaptured(metadata, package));
    std::vector<FileUpdate> updates;
    for (const auto& file : package.files) {
        const bool sourceFile = file.sourcePath == package.files.front().sourcePath;
        const auto target =
            sourceFile ? destination : destination.parent_path() / file.relativePath;
        if (!sourceFile && source.parent_path() == destination.parent_path())
            continue;
        if (!sourceFile) {
            const bool exists = std::filesystem::exists(target, ec);
            if (ec || exists)
                return Result<CommitOutcome>::Err(
                    Error(ErrorCode::AlreadyExists,
                          "Asset dependency destination already exists: " + target.string(),
                          ErrorSubsystem::Tooling));
        }
        updates.push_back(
            {target.lexically_relative(root), file.bytes,
             caseOnly && sourceFile ? std::optional{request.sourcePath} : std::nullopt,
             caseOnly && sourceFile ? core::FormatSha256Hex(core::Sha256(file.bytes))
                                    : std::string{}});
        if (!sourceFile) {
            DUCT_TRY_ASSIGN(auto locator, io::PathToGenericUtf8(file.relativePath));
            if (std::ranges::find(metadata.attachedFiles, locator) !=
                metadata.attachedFiles.end()) {
                updates.push_back({file.sourcePath.lexically_relative(root),
                                   std::nullopt,
                                   {},
                                   core::FormatSha256Hex(core::Sha256(file.bytes))});
            }
        }
    }
    if (!caseOnly) {
        updates.push_back({request.sourcePath,
                           std::nullopt,
                           {},
                           core::FormatSha256Hex(core::Sha256(package.files.front().bytes))});
        updates.push_back({SourceMetaPathFor(request.sourcePath), std::nullopt, {}, metadataHash});
    }
    if (metadata.imported) {
        DUCT_TRY_ASSIGN(auto oldName, io::PathToGenericUtf8(source.filename()));
        DUCT_TRY_ASSIGN(auto newName, io::PathToGenericUtf8(destination.filename()));
        auto input = metadata.imported->inputFingerprints.extract(oldName);
        if (input.empty())
            return Result<CommitOutcome>::Err(
                Error(ErrorCode::InvalidData, "Source provenance does not contain the source input",
                      ErrorSubsystem::Tooling));
        input.key() = newName;
        if (!metadata.imported->inputFingerprints.insert(std::move(input)).inserted)
            return Result<CommitOutcome>::Err(
                Error(ErrorCode::AlreadyExists, "Renamed source collides with a dependency locator",
                      ErrorSubsystem::Tooling));
    }
    DUCT_TRY_ASSIGN(auto metadataAfter, SerializeSourceMeta(metadata));
    updates.push_back(
        {SourceMetaPathFor(request.destinationPath), std::move(metadataAfter),
         caseOnly ? std::optional{SourceMetaPathFor(request.sourcePath)} : std::nullopt,
         caseOnly ? metadataHash : std::string{}});
    DUCT_TRY_ASSIGN(auto databaseBefore,
                    writer->CaptureBeforeHash(PathForProject(root).lexically_relative(root)));
    DUCT_TRY_ASSIGN(auto database, LoadOrCreateDatabase(root));
    DUCT_TRY_ASSIGN(auto oldLocator, io::PathToGenericUtf8(request.sourcePath));
    DUCT_TRY_ASSIGN(auto newLocator, io::PathToGenericUtf8(request.destinationPath));
    auto entries = database.GetEntries();
    for (auto& entry : entries) {
        if (entry.sourcePath == newLocator && entry.sourcePath != oldLocator)
            return Result<CommitOutcome>::Err(Error(ErrorCode::AlreadyExists,
                                                    "Asset destination has an indexed identity",
                                                    ErrorSubsystem::Tooling));
        if (entry.sourcePath == oldLocator)
            entry.sourcePath = newLocator;
    }
    database.SetEntries(std::move(entries));
    DUCT_TRY_ASSIGN(auto index, WriteDatabaseToJson(database));
    updates.push_back(
        {PathForProject(root).lexically_relative(root), std::move(index), {}, databaseBefore});
    DUCT_TRY(ValidateSourcePackage(package, cancelled));
    DUCT_TRY(ValidateSourceMetadataUnchanged(source, metadataBefore,
                                             "Asset metadata changed during relocation"));
    if (request.relocatedDefaultScene.has_value() != request.expectedProjectId.has_value() ||
        request.relocatedDefaultScene.has_value() != !request.projectManifestRelativePath.empty())
        return Result<CommitOutcome>::Err(
            Error(ErrorCode::InvalidData, "Asset relocation project manifest rewrite is incomplete",
                  ErrorSubsystem::Tooling));
    if (request.relocatedDefaultScene) {
        DUCT_TRY_ASSIGN(auto manifestUpdate,
                        PrepareRelocatedDefaultSceneUpdate(
                            root, request.projectManifestRelativePath,
                            *request.relocatedDefaultScene, *request.expectedProjectId, budget));
        updates.push_back(std::move(manifestUpdate));
    }
    if (validateReferences && !metadata.attachedFiles.empty() &&
        source.parent_path() != destination.parent_path()) {
        std::vector<std::filesystem::path> deletion;
        for (const auto& update : updates) {
            if (!update.bytes)
                deletion.push_back(root / update.relativePath);
        }
        DUCT_TRY(validateReferences(deletion));
    }
    return writer->Commit(updates, cancelled);
}

auto RenameProjectFolder(
    const ProjectAssetFolderRenameRequest& request, const std::atomic_bool& cancelled,
    const std::function<void()>& afterPrepared,
    const std::function<void(asset_database::CommitStage, std::size_t)>& observe,
    const std::function<void()>& afterParsed) -> Result<ProjectAssetFolderRenameOutcome> {
    using namespace asset_database;
    DUCT_TRY(ValidateContentName(request.newName));
    if (request.folderPath.empty() || request.folderPath.is_absolute() || request.newName.empty())
        return Result<ProjectAssetFolderRenameOutcome>::Err(Error(
            ErrorCode::InvalidPath, "Folder rename requires a Content folder and a legal name",
            ErrorSubsystem::Tooling));
    DUCT_TRY_ASSIGN(auto namePath, io::PathFromUtf8(request.newName));
    if (namePath.empty() || namePath != namePath.filename() || namePath.filename() == "." ||
        namePath.filename() == "..")
        return Result<ProjectAssetFolderRenameOutcome>::Err(
            Error(ErrorCode::InvalidPath, "Folder name must be a single path component",
                  ErrorSubsystem::Tooling));
    std::error_code ec;
    const auto root = std::filesystem::canonical(request.projectRoot, ec);
    if (ec)
        return Result<ProjectAssetFolderRenameOutcome>::Err(
            Error(ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::Tooling));
    const auto content =
        request.contentRoot.is_absolute() ? request.contentRoot : root / request.contentRoot;
    const auto folder = root / request.folderPath;
    const auto destination = RelocateUnder(folder, folder, folder.parent_path() / namePath);
    if (!io::IsPathStrictlyContained(root, content) ||
        !io::IsPathStrictlyContained(content, folder) ||
        !io::IsPathStrictlyContained(content, destination) || folder == content)
        return Result<ProjectAssetFolderRenameOutcome>::Err(Error(
            ErrorCode::InvalidPath, "Folder rename cannot target Content root or leave Content",
            ErrorSubsystem::Tooling));
    DUCT_TRY_ASSIGN(auto writer, WriteSession::Begin(root));
    const auto folderStatus = std::filesystem::symlink_status(folder, ec);
    if (ec || !std::filesystem::is_directory(folderStatus) ||
        std::filesystem::is_symlink(folderStatus))
        return Result<ProjectAssetFolderRenameOutcome>::Err(
            Error(ErrorCode::FileNotFound, "Folder rename requires an existing Content directory",
                  ErrorSubsystem::Tooling));
    const bool destinationExists = std::filesystem::exists(destination, ec);
    if (ec)
        return Result<ProjectAssetFolderRenameOutcome>::Err(
            Error(ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::Tooling));
    bool equivalentDestination = false;
    if (destinationExists) {
        equivalentDestination = std::filesystem::equivalent(folder, destination, ec);
        if (ec)
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                Error(ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::Tooling));
    }
    const bool caseOnly = equivalentDestination && !SameFilename(folder, destination);
    if (equivalentDestination && !caseOnly)
        return Result<ProjectAssetFolderRenameOutcome>::Err(
            Error(ErrorCode::InvalidPath, "Folder rename destination already names this directory",
                  ErrorSubsystem::Tooling));
    if (destinationExists && !caseOnly)
        return Result<ProjectAssetFolderRenameOutcome>::Err(
            Error(ErrorCode::AlreadyExists, "Folder destination already exists",
                  ErrorSubsystem::Tooling));
    PrepareBudgetAccount budget{request.prepareBudget};
    std::vector<std::filesystem::path> files;
    std::filesystem::recursive_directory_iterator it(folder, ec), end;
    if (ec)
        return Result<ProjectAssetFolderRenameOutcome>::Err(
            Error(ErrorCode::PlatformFailure, "Cannot read folder contents: " + ec.message(),
                  ErrorSubsystem::Tooling));
    while (it != end) {
        if (cancelled.load())
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                ErrorCode::OperationCancelled, "Folder rename cancelled", ErrorSubsystem::Tooling);
        DUCT_TRY(budget.ConsumeCount());
        const auto status = it->symlink_status(ec);
        if (ec || std::filesystem::is_symlink(status))
            return Result<ProjectAssetFolderRenameOutcome>::Err(Error(
                ErrorCode::InvalidPath, "Folder rename cannot inspect a path or symbolic link",
                ErrorSubsystem::Tooling));
        if (std::filesystem::is_regular_file(status))
            files.push_back(it->path());
        else if (!std::filesystem::is_directory(status))
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                Error(ErrorCode::InvalidData,
                      "Folder rename requires a tree of regular files and directories",
                      ErrorSubsystem::Tooling));
        it.increment(ec);
        if (ec)
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                Error(ErrorCode::PlatformFailure, "Cannot read folder contents: " + ec.message(),
                      ErrorSubsystem::Tooling));
    }
    std::size_t unregistered = 0;
    std::vector<FileUpdate> updates;
    std::set<std::filesystem::path> updateTargets;
    const auto appendUpdate = [&](FileUpdate update) -> Result<void> {
        if (!updateTargets.insert(update.relativePath).second)
            return Result<void>::Err(Error(ErrorCode::AlreadyExists,
                                           "Folder rename has a duplicated write target",
                                           ErrorSubsystem::Tooling));
        updates.push_back(std::move(update));
        return Result<void>::Ok();
    };
    DUCT_TRY_ASSIGN(auto identityIndex, IdentityIndex::Build(root));
    for (const auto& file : files) {
        if (cancelled.load())
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                ErrorCode::OperationCancelled, "Folder rename cancelled", ErrorSubsystem::Tooling);
        if (IsSidecarPath(file))
            continue;
        const bool sidecarExists = std::filesystem::exists(SourceMetaPathFor(file), ec);
        if (ec)
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                Error(ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::Tooling));
        if (!sidecarExists) {
            ++unregistered;
            continue;
        }
        DUCT_TRY(ChargeExistingFile(budget, SourceMetaPathFor(file)));
        DUCT_TRY_ASSIGN(auto metadata, LoadSourceMeta(file));
        DUCT_TRY(ValidateMetadataIdentities(identityIndex, file, metadata));
    }
    std::vector<std::filesystem::path> contentFiles;
    std::filesystem::recursive_directory_iterator contentIt(content, ec), contentEnd;
    if (ec)
        return Result<ProjectAssetFolderRenameOutcome>::Err(Error(
            ErrorCode::PlatformFailure, "Cannot read Content for path dependents: " + ec.message(),
            ErrorSubsystem::Tooling));
    while (contentIt != contentEnd) {
        if (cancelled.load())
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                ErrorCode::OperationCancelled, "Folder rename cancelled", ErrorSubsystem::Tooling);
        DUCT_TRY(budget.ConsumeCount());
        const auto status = contentIt->symlink_status(ec);
        if (ec || std::filesystem::is_symlink(status))
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                Error(ErrorCode::InvalidPath,
                      "Folder rename cannot inspect a Content path or symbolic link",
                      ErrorSubsystem::Tooling));
        if (std::filesystem::is_regular_file(status))
            contentFiles.push_back(contentIt->path());
        else if (!std::filesystem::is_directory(status))
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                Error(ErrorCode::InvalidData,
                      "Folder rename requires a tree of regular files and directories",
                      ErrorSubsystem::Tooling));
        contentIt.increment(ec);
        if (ec)
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                Error(ErrorCode::PlatformFailure,
                      "Cannot read Content for path dependents: " + ec.message(),
                      ErrorSubsystem::Tooling));
    }
    std::vector<std::filesystem::path> referrers;
    std::map<std::filesystem::path, std::vector<std::byte>> rewrittenSources;
    for (const auto& file : contentFiles) {
        if (cancelled.load())
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                ErrorCode::OperationCancelled, "Folder rename cancelled", ErrorSubsystem::Tooling);
        if (IsSidecarPath(file))
            continue;
        const auto kind = ContentReferenceKind(detail::LowerExtension(file));
        const bool inside = UnderTree(folder, file);
        if (kind == "unsupported") {
            if (!inside)
                referrers.push_back(file);
            continue;
        }
        if (kind == "leaf" || kind == "scene" || kind == "material" || kind == "bake_recipe")
            continue;
        if (kind == "gltf") {
            DUCT_TRY_ASSIGN(auto bytes, ReadOperationFile(file, budget));
            auto description = asset_manifest_io::ParseGltfSourceDescription(bytes);
            if (description.IsErr()) {
                referrers.push_back(file);
                continue;
            }
            std::vector<asset_manifest_io::GltfUriRewrite> rewrites;
            bool unsupported = false;
            for (const auto& uri : description.Unwrap().externalInputUris) {
                auto resolved = ResolveTextureUriToFile(file, uri);
                if (resolved.IsErr()) {
                    unsupported = true;
                    break;
                }
                const auto input = std::move(resolved).Unwrap();
                if (!UnderTree(folder, input))
                    continue;
                const auto newFile =
                    UnderTree(folder, file) ? RelocateUnder(file, folder, destination) : file;
                const auto newInput = RelocateUnder(input, folder, destination);
                DUCT_TRY_ASSIGN(auto nextUri, io::PathToGenericUtf8(newInput.lexically_relative(
                                                  newFile.parent_path())));
                if (nextUri != uri)
                    rewrites.push_back({uri, std::move(nextUri)});
            }
            if (unsupported) {
                referrers.push_back(file);
                continue;
            }
            if (rewrites.empty())
                continue;
            auto rewritten = asset_manifest_io::RewriteGltfSourceUris(bytes, rewrites);
            if (rewritten.IsErr()) {
                referrers.push_back(file);
                continue;
            }
            auto nextBytes = std::move(rewritten).Unwrap();
            const auto beforeHash = core::FormatSha256Hex(core::Sha256(bytes));
            DUCT_TRY(appendUpdate(
                {CommitRelativePath(file, root, folder, destination), nextBytes, {}, beforeHash}));
            rewrittenSources.emplace(file, std::move(nextBytes));
            continue;
        }
        if (kind != "manifest" || inside)
            continue;
        DUCT_TRY_ASSIGN(auto bytes, ReadOperationFile(file, budget));
        auto parsed = asset_manifest_io::ParseManifestFromJson(bytes);
        if (parsed.IsErr()) {
            referrers.push_back(file);
            continue;
        }
        auto manifest = std::move(parsed).Unwrap();
        bool changed = false;
        bool unsupported = false;
        for (auto& entry : manifest.assets) {
            DUCT_TRY_ASSIGN(auto relative, io::PathFromUtf8(entry.path));
            if (relative.is_absolute() || relative.has_root_name()) {
                unsupported = true;
                break;
            }
            const auto resolved = (file.parent_path() / relative).lexically_normal();
            if (!UnderTree(folder, resolved))
                continue;
            const auto next =
                RelocateUnder(resolved, folder, destination).lexically_relative(file.parent_path());
            DUCT_TRY_ASSIGN(auto locator, io::PathToGenericUtf8(next));
            if (locator != entry.path) {
                entry.path = std::move(locator);
                changed = true;
            }
        }
        if (unsupported) {
            referrers.push_back(file);
            continue;
        }
        if (!changed)
            continue;
        auto written = asset_manifest_io::WriteManifestToJson(manifest);
        if (written.IsErr()) {
            referrers.push_back(file);
            continue;
        }
        DUCT_TRY(appendUpdate({file.lexically_relative(root),
                               std::move(written).Unwrap(),
                               {},
                               core::FormatSha256Hex(core::Sha256(bytes))}));
    }
    if (!referrers.empty()) {
        DUCT_TRY_ASSIGN(
            auto message,
            ListingMessage("Unsupported path references prevent folder rename: ", root, referrers));
        return Result<ProjectAssetFolderRenameOutcome>::Err(
            Error(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Tooling));
    }
    struct SidecarSnapshot {
        std::filesystem::path file;
        SourceMeta metadata;
        std::string digest;
    };
    std::vector<SidecarSnapshot> sidecars;
    for (const auto& file : contentFiles) {
        if (cancelled.load())
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                ErrorCode::OperationCancelled, "Folder rename cancelled", ErrorSubsystem::Tooling);
        if (IsSidecarPath(file))
            continue;
        const bool sidecarExists = std::filesystem::exists(SourceMetaPathFor(file), ec);
        if (ec)
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                Error(ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::Tooling));
        if (!sidecarExists)
            continue;
        if (!UnderTree(folder, file) && !UnderTree(content, file))
            continue;
        DUCT_TRY_ASSIGN(auto currentBytes, ReadOperationFile(SourceMetaPathFor(file), budget));
        DUCT_TRY_ASSIGN(auto metadata, ParseSourceMeta(currentBytes));
        sidecars.push_back(
            {file, std::move(metadata), core::FormatSha256Hex(core::Sha256(currentBytes))});
    }
    if (afterParsed)
        afterParsed();
    for (const auto& sidecar : sidecars) {
        DUCT_TRY_ASSIGN(auto latestBytes,
                        ReadOperationFile(SourceMetaPathFor(sidecar.file), budget));
        DUCT_TRY_ASSIGN(auto latest, ParseSourceMeta(latestBytes));
        if (latest.assetId != sidecar.metadata.assetId)
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                Error(ErrorCode::InvalidState, "Source identity changed before folder rename",
                      ErrorSubsystem::Tooling));
        if (core::FormatSha256Hex(core::Sha256(latestBytes)) != sidecar.digest)
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                Error(ErrorCode::InvalidState, "Source metadata changed before folder rename",
                      ErrorSubsystem::Tooling));
    }
    for (auto& sidecar : sidecars) {
        if (cancelled.load())
            return Result<ProjectAssetFolderRenameOutcome>::Err(
                ErrorCode::OperationCancelled, "Folder rename cancelled", ErrorSubsystem::Tooling);
        const auto& file = sidecar.file;
        auto& metadata = sidecar.metadata;
        bool changed = false;
        for (auto& locator : metadata.attachedFiles) {
            DUCT_TRY_ASSIGN(auto relocated, RelocateRelativeLocator(file.parent_path(), locator,
                                                                    folder, destination));
            if (relocated) {
                locator = std::move(*relocated);
                changed = true;
            }
        }
        if (metadata.imported) {
            std::map<std::string, std::string> nextFingerprints;
            for (const auto& [locator, hash] : metadata.imported->inputFingerprints) {
                DUCT_TRY_ASSIGN(auto relocated, RelocateRelativeLocator(file.parent_path(), locator,
                                                                        folder, destination));
                auto key = relocated ? *relocated : locator;
                auto digest = hash;
                DUCT_TRY_ASSIGN(auto sourceName, io::PathToGenericUtf8(file.filename()));
                if (locator == sourceName || key == sourceName) {
                    auto rewritten = rewrittenSources.find(file);
                    if (rewritten != rewrittenSources.end())
                        digest = core::FormatSha256Hex(core::Sha256(rewritten->second));
                }
                if (key != locator || digest != hash)
                    changed = true;
                if (!nextFingerprints.emplace(std::move(key), std::move(digest)).second)
                    return Result<ProjectAssetFolderRenameOutcome>::Err(
                        Error(ErrorCode::AlreadyExists,
                              "Folder rename collides with a dependency locator",
                              ErrorSubsystem::Tooling));
            }
            metadata.imported->inputFingerprints = std::move(nextFingerprints);
        }
        if (rewrittenSources.contains(file))
            changed = true;
        if (!changed)
            continue;
        DUCT_TRY_ASSIGN(auto afterBytes, SerializeSourceMeta(metadata));
        DUCT_TRY(
            appendUpdate({CommitRelativePath(SourceMetaPathFor(file), root, folder, destination),
                          std::move(afterBytes),
                          {},
                          sidecar.digest}));
    }
    const auto indexPath = PathForProject(root);
    DUCT_TRY_ASSIGN(auto indexBefore,
                    writer->CaptureBeforeHash(indexPath.lexically_relative(root)));
    const bool indexExists = std::filesystem::exists(indexPath, ec);
    if (ec)
        return Result<ProjectAssetFolderRenameOutcome>::Err(
            Error(ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::Tooling));
    if (indexExists) {
        DUCT_TRY_ASSIGN(auto database, LoadOrCreateDatabase(root));
        DUCT_TRY_ASSIGN(auto fromLocator, io::PathToGenericUtf8(request.folderPath));
        DUCT_TRY_ASSIGN(auto toLocator,
                        io::PathToGenericUtf8(destination.lexically_relative(root)));
        auto entries = database.GetEntries();
        std::set<std::string> remapped;
        std::map<std::string, std::string> relocatedSources;
        bool indexChanged = false;
        for (const auto& entry : entries) {
            auto relocated = RelocateGenericLocator(entry.sourcePath, fromLocator, toLocator);
            if (!relocated)
                continue;
            auto [mapped, inserted] = relocatedSources.emplace(*relocated, entry.sourcePath);
            if (!inserted && mapped->second != entry.sourcePath)
                return Result<ProjectAssetFolderRenameOutcome>::Err(Error(
                    ErrorCode::AlreadyExists, "Folder rename collides with an indexed identity",
                    ErrorSubsystem::Tooling));
            remapped.insert(*relocated);
        }
        for (const auto& entry : entries) {
            if (RelocateGenericLocator(entry.sourcePath, fromLocator, toLocator))
                continue;
            if (remapped.contains(entry.sourcePath))
                return Result<ProjectAssetFolderRenameOutcome>::Err(
                    Error(ErrorCode::AlreadyExists, "Folder destination has an indexed identity",
                          ErrorSubsystem::Tooling));
        }
        for (auto& entry : entries) {
            auto relocated = RelocateGenericLocator(entry.sourcePath, fromLocator, toLocator);
            if (relocated) {
                entry.sourcePath = std::move(*relocated);
                indexChanged = true;
            }
            if (!IsArtifactCacheLocator(entry.latestOutputPath)) {
                auto relocatedOutput =
                    RelocateGenericLocator(entry.latestOutputPath, fromLocator, toLocator);
                if (relocatedOutput) {
                    entry.latestOutputPath = std::move(*relocatedOutput);
                    indexChanged = true;
                }
            }
        }
        if (indexChanged) {
            database.SetEntries(std::move(entries));
            DUCT_TRY_ASSIGN(auto index, WriteDatabaseToJson(database));
            DUCT_TRY(appendUpdate(
                {indexPath.lexically_relative(root), std::move(index), {}, indexBefore}));
        }
    }
    if (request.relocatedDefaultScene.has_value() != request.expectedProjectId.has_value() ||
        request.relocatedDefaultScene.has_value() != !request.projectManifestRelativePath.empty())
        return Result<ProjectAssetFolderRenameOutcome>::Err(
            Error(ErrorCode::InvalidData, "Folder rename project manifest rewrite is incomplete",
                  ErrorSubsystem::Tooling));
    if (request.relocatedDefaultScene) {
        DUCT_TRY_ASSIGN(auto manifestUpdate,
                        PrepareRelocatedDefaultSceneUpdate(
                            root, request.projectManifestRelativePath,
                            *request.relocatedDefaultScene, *request.expectedProjectId, budget));
        DUCT_TRY(appendUpdate(std::move(manifestUpdate)));
    }
    if (afterPrepared)
        afterPrepared();
    DUCT_TRY_ASSIGN(auto committed,
                    writer->Commit(updates, cancelled, {},
                                   DirectoryRelocation{request.folderPath,
                                                       destination.lexically_relative(root)},
                                   observe));
    ProjectAssetFolderRenameOutcome outcome;
    outcome.unregisteredFileCount = unregistered;
    outcome.cleanupDiagnostic = std::move(committed.cleanupDiagnostic);
    return Result<ProjectAssetFolderRenameOutcome>::Ok(std::move(outcome));
}

auto CollectProjectFolderTrash(const ProjectAssetFolderTrashRequest& request,
                               const std::atomic_bool& cancelled)
    -> Result<ProjectAssetFolderTrashPlan> {
    using namespace asset_database;
    if (request.folderPath.empty() || request.folderPath.is_absolute())
        return Result<ProjectAssetFolderTrashPlan>::Err(
            Error(ErrorCode::InvalidPath, "Folder trash requires a Content folder",
                  ErrorSubsystem::Tooling));
    std::error_code ec;
    const auto root = std::filesystem::canonical(request.projectRoot, ec);
    if (ec)
        return Result<ProjectAssetFolderTrashPlan>::Err(
            Error(ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::Tooling));
    const auto content =
        request.contentRoot.is_absolute() ? request.contentRoot : root / request.contentRoot;
    const auto folder = root / request.folderPath;
    if (!io::IsPathStrictlyContained(root, content) ||
        !io::IsPathStrictlyContained(content, folder) || folder == content)
        return Result<ProjectAssetFolderTrashPlan>::Err(Error(
            ErrorCode::InvalidPath, "Folder trash cannot target Content root or leave Content",
            ErrorSubsystem::Tooling));
    const auto folderStatus = std::filesystem::symlink_status(folder, ec);
    if (ec || !std::filesystem::is_directory(folderStatus) ||
        std::filesystem::is_symlink(folderStatus))
        return Result<ProjectAssetFolderTrashPlan>::Err(
            Error(ErrorCode::FileNotFound, "Folder trash requires an existing Content directory",
                  ErrorSubsystem::Tooling));
    ProjectAssetFolderTrashPlan plan;
    plan.folder = folder;
    plan.directories.push_back(folder);
    PrepareBudgetAccount budget{request.prepareBudget};
    std::vector<std::filesystem::path> files;
    std::filesystem::recursive_directory_iterator it(folder, ec), end;
    if (ec)
        return Result<ProjectAssetFolderTrashPlan>::Err(
            Error(ErrorCode::PlatformFailure, "Cannot read folder contents: " + ec.message(),
                  ErrorSubsystem::Tooling));
    while (it != end) {
        if (cancelled.load())
            return Result<ProjectAssetFolderTrashPlan>::Err(
                ErrorCode::OperationCancelled, "Folder trash cancelled", ErrorSubsystem::Tooling);
        DUCT_TRY(budget.ConsumeCount());
        const auto status = it->symlink_status(ec);
        if (ec || std::filesystem::is_symlink(status))
            return Result<ProjectAssetFolderTrashPlan>::Err(
                Error(ErrorCode::InvalidPath, "Folder trash cannot inspect a path or symbolic link",
                      ErrorSubsystem::Tooling));
        if (std::filesystem::is_directory(status))
            plan.directories.push_back(it->path());
        else if (std::filesystem::is_regular_file(status))
            files.push_back(it->path());
        else
            return Result<ProjectAssetFolderTrashPlan>::Err(
                Error(ErrorCode::InvalidData,
                      "Folder trash requires a tree of regular files and directories",
                      ErrorSubsystem::Tooling));
        it.increment(ec);
        if (ec)
            return Result<ProjectAssetFolderTrashPlan>::Err(
                Error(ErrorCode::PlatformFailure, "Cannot read folder contents: " + ec.message(),
                      ErrorSubsystem::Tooling));
    }
    std::set<std::filesystem::path> ownedInputs;
    std::vector<core::AssetId> sourceIds;
    std::vector<std::filesystem::path> unregistered;
    DUCT_TRY_ASSIGN(auto identityIndex, IdentityIndex::Build(root));
    for (const auto& file : files) {
        if (cancelled.load())
            return Result<ProjectAssetFolderTrashPlan>::Err(
                ErrorCode::OperationCancelled, "Folder trash cancelled", ErrorSubsystem::Tooling);
        if (IsSidecarPath(file)) {
            auto source = file;
            source.replace_extension();
            const bool sourceExists = std::filesystem::is_regular_file(source, ec);
            if (ec)
                return Result<ProjectAssetFolderTrashPlan>::Err(
                    Error(ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::Tooling));
            if (!sourceExists)
                unregistered.push_back(file);
            continue;
        }
        const bool sidecarExists = std::filesystem::exists(SourceMetaPathFor(file), ec);
        if (ec)
            return Result<ProjectAssetFolderTrashPlan>::Err(
                Error(ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::Tooling));
        if (!sidecarExists)
            continue;
        DUCT_TRY(ChargeExistingFile(budget, SourceMetaPathFor(file)));
        DUCT_TRY_ASSIGN(auto metadata, LoadSourceMeta(file));
        DUCT_TRY(ValidateMetadataIdentities(identityIndex, file, metadata));
        if (std::ranges::find(sourceIds, metadata.assetId) != sourceIds.end())
            return Result<ProjectAssetFolderTrashPlan>::Err(
                Error(ErrorCode::AlreadyExists, "Folder trash found a duplicated source identity",
                      ErrorSubsystem::Tooling));
        sourceIds.push_back(metadata.assetId);
        DUCT_TRY_ASSIGN(auto inputs, ListSourcePackageInputs(file, budget));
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
            return Result<ProjectAssetFolderTrashPlan>::Err(
                Error(ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::Tooling));
        if (sidecarExists)
            continue;
        const auto canonical = std::filesystem::canonical(file, ec);
        if (ec)
            return Result<ProjectAssetFolderTrashPlan>::Err(
                Error(ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::Tooling));
        if (ownedInputs.contains(canonical))
            continue;
        unregistered.push_back(file);
    }
    if (!unregistered.empty()) {
        DUCT_TRY_ASSIGN(auto message,
                        ListingMessage("Folder contains unregistered files: ", root, unregistered));
        return Result<ProjectAssetFolderTrashPlan>::Err(
            Error(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Tooling));
    }
    return Result<ProjectAssetFolderTrashPlan>::Ok(std::move(plan));
}

auto TrashProjectFolder(
    const ProjectAssetFolderTrashRequest& request,
    const std::function<Result<void>(std::span<const core::AssetId>,
                                     std::span<const std::filesystem::path>)>& validateReferences,
    const std::atomic_bool& cancelled) -> Result<asset_database::CommitOutcome> {
    using namespace asset_database;
    if (!validateReferences)
        return Result<CommitOutcome>::Err(Error(ErrorCode::InvalidState,
                                                "Folder trash requires a complete reference check",
                                                ErrorSubsystem::Tooling));
    std::error_code ec;
    const auto root = std::filesystem::canonical(request.projectRoot, ec);
    if (ec)
        return Result<CommitOutcome>::Err(
            Error(ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::Tooling));
    DUCT_TRY_ASSIGN(auto writer, WriteSession::Begin(root));
    PrepareBudgetAccount budget{request.prepareBudget};
    DUCT_TRY_ASSIGN(auto plan, CollectProjectFolderTrash(request, cancelled));
    std::vector<core::AssetId> identities;
    std::vector<FileUpdate> updates;
    std::vector<PreparedTrashArchive> prepared;
    const auto pathLess = [](const auto& left, const auto& right) {
        return asset_database::ComparePathTextHostCase(left, right) < 0;
    };
    std::map<std::filesystem::path, std::string, decltype(pathLess)> deleteTargets(pathLess);
    const auto appendUpdate = [&](FileUpdate update) -> Result<bool> {
        if (!update.bytes) {
            const auto [found, inserted] =
                deleteTargets.emplace(update.relativePath, update.expectedBeforeHash);
            if (!inserted) {
                if (found->second != update.expectedBeforeHash)
                    return Result<bool>::Err(ErrorCode::InvalidState,
                                             "Shared trash input changed during preparation",
                                             ErrorSubsystem::Tooling);
                return Result<bool>::Ok(false);
            }
        }
        updates.push_back(std::move(update));
        return Result<bool>::Ok(true);
    };
    for (std::size_t index = 0; index < plan.sources.size(); ++index) {
        if (cancelled.load())
            return Result<CommitOutcome>::Err(ErrorCode::OperationCancelled,
                                              "Folder trash cancelled", ErrorSubsystem::Tooling);
        const auto& source = plan.sources[index];
        const auto absolute = root / source.sourcePath;
        DUCT_TRY_ASSIGN(auto archive, PrepareTrashArchive(
                                          root, absolute, source.sourcePath, source.sourceId,
                                          writer->StagingRoot() / "inputs" / std::to_string(index),
                                          cancelled, budget));
        for (const auto id : archive.identities)
            identities.push_back(id);
        for (auto& update : archive.updates) {
            DUCT_TRY_ASSIGN([[maybe_unused]] auto inserted, appendUpdate(std::move(update)));
        }
        prepared.push_back(std::move(archive));
    }
    for (const auto& archive : prepared) {
        for (const auto& packageFile : archive.packageContentFiles) {
            if (!io::IsPathStrictlyContained(plan.folder, packageFile) &&
                packageFile != plan.folder)
                continue;
            const auto relative = packageFile.lexically_relative(root);
            const auto captured = std::ranges::find(archive.package.files, packageFile,
                                                    &SourcePackageFile::sourcePath);
            if (captured == archive.package.files.end())
                return Result<CommitOutcome>::Err(Error(ErrorCode::FileNotFound,
                                                        "Missing captured dependency",
                                                        ErrorSubsystem::Tooling));
            DUCT_TRY_ASSIGN(auto inserted,
                            appendUpdate({relative,
                                          std::nullopt,
                                          {},
                                          core::FormatSha256Hex(core::Sha256(captured->bytes))}));
            if (inserted)
                DUCT_TRY(budget.ConsumeCount());
        }
    }
    const std::array deletion{plan.folder};
    DUCT_TRY(validateReferences(identities, deletion));
    for (const auto& archive : prepared) {
        DUCT_TRY(ValidateSourcePackage(archive.package, cancelled));
        DUCT_TRY(ValidateSourceMetadataUnchanged(archive.package.files.front().sourcePath,
                                                 archive.metadataBytes,
                                                 "Trash metadata changed before publication"));
    }
    if (updates.size() > kMaxFileCount)
        return Result<CommitOutcome>::Err(Error(ErrorCode::InvalidData,
                                                "Folder trash exceeds the write-set entry limit",
                                                ErrorSubsystem::Tooling));
    CommitOutcome outcome;
    if (!updates.empty()) {
        DUCT_TRY_ASSIGN(outcome, writer->Commit(updates, cancelled));
    }
    auto removed = RemoveEmptiedDirectories(std::move(plan.directories));
    if (removed.IsErr()) {
        if (!outcome.cleanupDiagnostic.empty())
            outcome.cleanupDiagnostic += " ";
        outcome.cleanupDiagnostic += std::string(removed.GetError().Message());
    }
    return Result<CommitOutcome>::Ok(std::move(outcome));
}

auto TrashProjectAsset(
    const ProjectAssetMoveRequest& request,
    const std::function<Result<void>(std::span<const core::AssetId>,
                                     std::span<const std::filesystem::path>)>& validateReferences,
    const std::atomic_bool& cancelled) -> Result<asset_database::CommitOutcome> {
    using namespace asset_database;
    if (!validateReferences || request.expectedSourceId.IsNull())
        return Result<CommitOutcome>::Err(
            Error(ErrorCode::InvalidState,
                  "Trash requires a complete reference check and source identity",
                  ErrorSubsystem::Tooling));
    std::error_code ec;
    const auto root = std::filesystem::canonical(request.projectRoot, ec);
    if (ec)
        return Result<CommitOutcome>::Err(
            Error(ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::Tooling));
    const auto content =
        request.contentRoot.is_absolute() ? request.contentRoot : root / request.contentRoot;
    const auto source = root / request.sourcePath;
    if (request.sourcePath.is_absolute() || !io::IsPathStrictlyContained(root, content) ||
        !io::IsPathStrictlyContained(content, source))
        return Result<CommitOutcome>::Err(Error(ErrorCode::InvalidPath,
                                                "Trash source must belong to Content",
                                                ErrorSubsystem::Tooling));
    DUCT_TRY_ASSIGN(auto writer, WriteSession::Begin(root));
    PrepareBudgetAccount budget{PrepareBudget{}};
    DUCT_TRY_ASSIGN(auto prepared,
                    PrepareTrashArchive(root, source, request.sourcePath, request.expectedSourceId,
                                        writer->StagingRoot() / "inputs", cancelled, budget));
    std::vector<std::filesystem::path> deletion;
    for (const auto& update : prepared.updates) {
        if (!update.bytes)
            deletion.push_back(root / update.relativePath);
    }
    DUCT_TRY(validateReferences(prepared.identities, deletion));
    DUCT_TRY(ValidateSourcePackage(prepared.package, cancelled));
    DUCT_TRY(ValidateSourceMetadataUnchanged(source, prepared.metadataBytes,
                                             "Trash metadata changed before publication"));
    return writer->Commit(prepared.updates, cancelled);
}

auto RestoreProjectAsset(const std::filesystem::path& projectRoot,
                         const std::filesystem::path& contentRoot, core::AssetId sourceId,
                         const std::atomic_bool& cancelled)
    -> Result<asset_database::CommitOutcome> {
    using namespace asset_database;
    std::error_code ec;
    const auto root = std::filesystem::canonical(projectRoot, ec);
    if (ec || sourceId.IsNull())
        return Result<CommitOutcome>::Err(Error(ErrorCode::InvalidState,
                                                "Restore requires a project and source identity",
                                                ErrorSubsystem::Tooling));
    DUCT_TRY_ASSIGN(auto writer, WriteSession::Begin(root));
    PrepareBudgetAccount budget{PrepareBudget{}};
    const auto archive = TrashRoot(root, sourceId);
    DUCT_TRY_ASSIGN(auto recordHash,
                    writer->CaptureBeforeHash((archive / "record.json").lexically_relative(root)));
    DUCT_TRY_ASSIGN(auto record, LoadTrashRecord(root, sourceId));
    DUCT_TRY_ASSIGN(auto relative, io::PathFromUtf8(record.sourcePath));
    const auto source = root / relative;
    const auto content = contentRoot.is_absolute() ? contentRoot : root / contentRoot;
    if (!io::IsPathStrictlyContained(root, content) ||
        !io::IsPathStrictlyContained(content, source))
        return Result<CommitOutcome>::Err(Error(ErrorCode::InvalidPath,
                                                "Restore destination must belong to Content",
                                                ErrorSubsystem::Tooling));
    for (const auto& target : {source, SourceMetaPathFor(source)}) {
        const bool exists = std::filesystem::exists(target, ec);
        if (ec || exists)
            return Result<CommitOutcome>::Err(Error(
                ErrorCode::AlreadyExists, "Restore destination conflicts with an existing file",
                ErrorSubsystem::Tooling));
    }
    DUCT_TRY_ASSIGN(
        auto metadataBytes,
        ReadOperationFile(SourceMetaPathFor(archive / "package" / source.filename()), budget));
    if (core::FormatSha256Hex(core::Sha256(metadataBytes)) != record.metadataHash)
        return Result<CommitOutcome>::Err(Error(ErrorCode::InvalidData,
                                                "Trash metadata fingerprint is invalid",
                                                ErrorSubsystem::Tooling));
    DUCT_TRY_ASSIGN(auto metadata, LoadSourceMeta(archive / "package" / source.filename()));
    if (metadata.assetId != sourceId)
        return Result<CommitOutcome>::Err(Error(ErrorCode::InvalidState,
                                                "Trash identity does not match its record",
                                                ErrorSubsystem::Tooling));
    const auto identitySource = archive / "package" / source.filename();
    DUCT_TRY_ASSIGN(auto identityIndex, IdentityIndex::Build(root));
    DUCT_TRY(ValidateMetadataIdentities(identityIndex, identitySource, metadata));
    DUCT_TRY_ASSIGN(auto sourceName, io::PathToGenericUtf8(source.filename()));
    if (!record.inputHashes.contains(sourceName))
        return Result<CommitOutcome>::Err(Error(ErrorCode::InvalidData,
                                                "Trash record does not contain its source",
                                                ErrorSubsystem::Tooling));
    std::vector<FileUpdate> updates;
    std::size_t total = 0;
    for (const auto& [locator, expected] : record.inputHashes) {
        if (cancelled.load())
            return Result<CommitOutcome>::Err(ErrorCode::OperationCancelled, "Restore cancelled",
                                              ErrorSubsystem::Tooling);
        DUCT_TRY_ASSIGN(auto path, io::PathFromUtf8(locator));
        const auto archived = archive / "package" / path;
        DUCT_TRY_ASSIGN(auto bytes, ReadOperationFile(archived, budget));
        total += bytes.size();
        if (total > 1024ULL * 1024 * 1024 || core::FormatSha256Hex(core::Sha256(bytes)) != expected)
            return Result<CommitOutcome>::Err(
                Error(ErrorCode::InvalidData, "Trash input fingerprint or byte limit is invalid",
                      ErrorSubsystem::Tooling));
        const auto target = source.parent_path() / path;
        const bool exists = std::filesystem::exists(target, ec);
        if (ec)
            return Result<CommitOutcome>::Err(
                Error(ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::Tooling));
        if (exists) {
            DUCT_TRY_ASSIGN(auto current, ReadOperationFile(target, budget));
            if (current != bytes)
                return Result<CommitOutcome>::Err(Error(
                    ErrorCode::AlreadyExists, "Restore dependency conflicts with an existing file",
                    ErrorSubsystem::Tooling));
        }
        const auto capturedHash = core::FormatSha256Hex(core::Sha256(bytes));
        if (!exists)
            updates.push_back({target.lexically_relative(root), std::move(bytes)});
        updates.push_back({archived.lexically_relative(root), std::nullopt, {}, capturedHash});
    }
    updates.push_back({SourceMetaPathFor(relative), std::move(metadataBytes)});
    updates.push_back(
        {SourceMetaPathFor(archive / "package" / source.filename()).lexically_relative(root),
         std::nullopt,
         {},
         record.metadataHash});
    updates.push_back(
        {(archive / "record.json").lexically_relative(root), std::nullopt, {}, recordHash});
    return writer->Commit(updates, cancelled);
}
} // namespace duct::asset_importer
