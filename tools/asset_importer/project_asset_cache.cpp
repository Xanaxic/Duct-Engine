#include "project_asset_import.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/identity/guid.h"
#include "engine/core/io/path_codec.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_database/project_asset_write_session.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::asset_importer {
namespace {
constexpr std::size_t kMaxIndexBytes = 64U * 1024U * 1024U;
constexpr std::array<std::string_view, 2> kPurgeRoots{".duct/artifacts", ".duct/thumbnails"};

auto Folded(std::string text) -> std::string {
#if defined(_WIN32)
    std::ranges::transform(text, text.begin(), [](unsigned char value) {
        return static_cast<char>(value >= 'A' && value <= 'Z' ? value - 'A' + 'a' : value);
    });
#endif
    return text;
}

auto ReadBoundedFile(const std::filesystem::path& path, std::size_t limit)
    -> Result<std::optional<std::vector<std::byte>>> {
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(path, ec);
    if (status.type() == std::filesystem::file_type::not_found &&
        (!ec || ec == std::errc::no_such_file_or_directory)) {
        return Result<std::optional<std::vector<std::byte>>>::Ok(std::nullopt);
    }
    if (ec || !std::filesystem::is_regular_file(status)) {
        return Result<std::optional<std::vector<std::byte>>>::Err(Error(
            ErrorCode::InvalidPath, "Rebuildable cache requires a regular file: " + path.string(),
            ErrorSubsystem::Tooling));
    }
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (!file || size < 0 || static_cast<std::uintmax_t>(size) > limit) {
        return Result<std::optional<std::vector<std::byte>>>::Err(
            Error(ErrorCode::InvalidData,
                  "Rebuildable cache file cannot be read within its byte limit: " + path.string(),
                  ErrorSubsystem::Tooling));
    }
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!file || file.peek() != std::char_traits<char>::eof()) {
        return Result<std::optional<std::vector<std::byte>>>::Err(
            Error(ErrorCode::InvalidData,
                  "Rebuildable cache file changed or could not be read: " + path.string(),
                  ErrorSubsystem::Tooling));
    }
    return Result<std::optional<std::vector<std::byte>>>::Ok(std::move(bytes));
}

auto GenericRelative(const std::filesystem::path& path) -> Result<std::string> {
    if (path.empty() || path.is_absolute() || path.has_root_name() ||
        std::ranges::any_of(path, [](const auto& part) { return part == "." || part == ".."; })) {
        return Result<std::string>::Err(Error(ErrorCode::InvalidPath,
                                              "Rebuildable cache locator must be project-relative",
                                              ErrorSubsystem::Tooling));
    }
    return io::PathToGenericUtf8(path);
}

struct ProtectionSet {
    std::set<std::string> groups;
    std::set<std::string> wholeRoots;
};

void ProtectLocator(ProtectionSet& protection, std::string_view locator) {
    const auto folded = Folded(std::string(locator));
    for (const auto root : kPurgeRoots) {
        const auto foldedRoot = Folded(std::string(root));
        if (folded == foldedRoot) {
            protection.wholeRoots.insert(std::move(foldedRoot));
            continue;
        }
        const auto prefix = foldedRoot + "/";
        if (!folded.starts_with(prefix))
            continue;
        const auto rest = folded.substr(prefix.size());
        const auto slash = rest.find('/');
        const auto group = slash == std::string::npos ? rest : rest.substr(0, slash);
        if (!group.empty())
            protection.groups.insert(foldedRoot + "/" + std::string(group));
    }
}

auto ProtectIndexLocator(ProtectionSet& protection, std::string_view locator) -> Result<void> {
    if (locator.empty())
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(auto path, io::PathFromUtf8(locator));
    DUCT_TRY_ASSIGN(auto relative, GenericRelative(path));
    ProtectLocator(protection, relative);
    return Result<void>::Ok();
}

auto LoadLastGoodLocators(const std::filesystem::path& root, ProtectionSet& protection)
    -> Result<void> {
    const auto indexPath = asset_database::PathForProject(root);
    DUCT_TRY_ASSIGN(auto bytes, ReadBoundedFile(indexPath, kMaxIndexBytes));
    if (!bytes)
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(auto database, asset_database::ParseDatabaseFromJson(*bytes));
    for (const auto& entry : database.GetEntries()) {
        DUCT_TRY(ProtectIndexLocator(protection, entry.latestOutputPath));
        ProtectLocator(protection,
                       std::string(".duct/artifacts/") + core::FormatGuid(entry.artifactId));
    }
    return Result<void>::Ok();
}

auto LoadJournalLocators(const std::filesystem::path& root, ProtectionSet& protection)
    -> Result<bool> {
    DUCT_TRY_ASSIGN(auto locators, asset_database::CollectUncommittedTransactionLocators(root));
    if (!locators)
        return Result<bool>::Ok(false);
    for (const auto& locator : *locators)
        DUCT_TRY(ProtectIndexLocator(protection, locator));
    return Result<bool>::Ok(true);
}

auto ProtectRequestBindings(const std::filesystem::path& root,
                            const PurgeProjectCacheRequest& request, ProtectionSet& protection)
    -> Result<void> {
    for (const auto& artifactId : request.inUseArtifactIds) {
        ProtectLocator(protection, std::string(".duct/artifacts/") + core::FormatGuid(artifactId));
    }
    for (const auto& path : request.inUsePaths) {
        const auto relative = path.is_absolute() ? path.lexically_relative(root) : path;
        DUCT_TRY_ASSIGN(auto locator, GenericRelative(relative));
        ProtectLocator(protection, locator);
    }
    return Result<void>::Ok();
}

auto PurgeRootChildren(const std::filesystem::path& projectRoot, std::string_view purgeRoot,
                       const ProtectionSet& protection, std::size_t& removed) -> Result<void> {
    DUCT_TRY_ASSIGN(auto relativeRoot, io::PathFromUtf8(purgeRoot));
    const auto directory = projectRoot / relativeRoot;
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(directory, ec);
    if (status.type() == std::filesystem::file_type::not_found &&
        (!ec || ec == std::errc::no_such_file_or_directory)) {
        return Result<void>::Ok();
    }
    if (ec || std::filesystem::is_symlink(status) || !std::filesystem::is_directory(status)) {
        return Result<void>::Err(
            Error(ErrorCode::InvalidPath,
                  "Rebuildable cache root cannot be inspected: " + directory.string(),
                  ErrorSubsystem::Tooling));
    }
    const auto foldedRoot = Folded(std::string(purgeRoot));
    const bool keepAll = protection.wholeRoots.contains(foldedRoot);
    std::vector<std::pair<std::filesystem::path, bool>> unreferenced;
    for (auto it = std::filesystem::directory_iterator(directory, ec);
         it != std::filesystem::directory_iterator(); it.increment(ec)) {
        if (ec) {
            return Result<void>::Err(Error(ErrorCode::InvalidPath,
                                           "Cannot enumerate rebuildable cache: " + ec.message(),
                                           ErrorSubsystem::Tooling));
        }
        const auto childStatus = it->symlink_status(ec);
        if (ec) {
            return Result<void>::Err(Error(
                ErrorCode::InvalidPath, "Cannot inspect rebuildable cache entry: " + ec.message(),
                ErrorSubsystem::Tooling));
        }
        if (std::filesystem::is_symlink(childStatus))
            continue;
        const bool isDirectory = std::filesystem::is_directory(childStatus);
        std::string artifactGroup;
        if (!isDirectory) {
            if (purgeRoot != ".duct/artifacts" || !std::filesystem::is_regular_file(childStatus) ||
                it->path().extension() != ".ductreflection")
                continue;
            DUCT_TRY_ASSIGN(auto stem, io::PathToGenericUtf8(it->path().stem()));
            auto identity = core::ParseGuid(stem);
            if (identity.IsErr() || identity.Unwrap().IsNull())
                continue;
            // Flat reflection outputs use the same ArtifactId protections as directory groups.
            artifactGroup =
                Folded(std::string(purgeRoot) + "/" + core::FormatGuid(identity.Unwrap()));
        }
        const auto relative = it->path().lexically_relative(projectRoot);
        DUCT_TRY_ASSIGN(auto locator, GenericRelative(relative));
        if (keepAll || protection.groups.contains(Folded(locator)) ||
            (!artifactGroup.empty() && protection.groups.contains(artifactGroup)))
            continue;
        unreferenced.emplace_back(it->path(), isDirectory);
    }
    for (const auto& [victim, isDirectory] : unreferenced) {
        std::filesystem::remove_all(victim, ec);
        if (ec) {
            return Result<void>::Err(
                Error(ErrorCode::PlatformFailure,
                      "Cannot remove unreferenced cache entry: " + ec.message(),
                      ErrorSubsystem::Tooling));
        }
        if (isDirectory)
            ++removed;
    }
    return Result<void>::Ok();
}
} // namespace

auto PurgeRebuildableProjectCache(const std::filesystem::path& projectRoot,
                                  const PurgeProjectCacheRequest& request)
    -> Result<PurgeProjectCacheOutcome> {
    std::error_code ec;
    const auto root = std::filesystem::canonical(projectRoot, ec);
    if (ec) {
        return Result<PurgeProjectCacheOutcome>::Err(
            Error(ErrorCode::InvalidPath, ec.message(), ErrorSubsystem::Tooling));
    }
    DUCT_TRY_ASSIGN(auto writer, asset_database::WriteSession::BeginExclusiveLock(root));
    ProtectionSet protection;
    DUCT_TRY(LoadLastGoodLocators(root, protection));
    DUCT_TRY_ASSIGN(const bool journalPresent, LoadJournalLocators(root, protection));
    DUCT_TRY(ProtectRequestBindings(root, request, protection));
    (void)journalPresent;
    (void)writer;

    PurgeProjectCacheOutcome outcome;
    for (const auto purgeRoot : kPurgeRoots)
        DUCT_TRY(PurgeRootChildren(root, purgeRoot, protection, outcome.removedDirectoryCount));
    return Result<PurgeProjectCacheOutcome>::Ok(std::move(outcome));
}
} // namespace duct::asset_importer
