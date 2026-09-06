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

auto CacheError(std::string message, ErrorCode code = ErrorCode::InvalidData) -> Error {
    return Error(code, std::move(message), ErrorSubsystem::Tooling);
}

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
        return Result<std::optional<std::vector<std::byte>>>::Err(
            CacheError("Rebuildable cache requires a regular file: " + path.string(),
                       ErrorCode::InvalidPath));
    }
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (!file || size < 0 || static_cast<std::uintmax_t>(size) > limit) {
        return Result<std::optional<std::vector<std::byte>>>::Err(CacheError(
            "Rebuildable cache file cannot be read within its byte limit: " + path.string()));
    }
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!file || file.peek() != std::char_traits<char>::eof()) {
        return Result<std::optional<std::vector<std::byte>>>::Err(
            CacheError("Rebuildable cache file changed or could not be read: " + path.string()));
    }
    return Result<std::optional<std::vector<std::byte>>>::Ok(std::move(bytes));
}

auto GenericRelative(const std::filesystem::path& path) -> Result<std::string> {
    if (path.empty() || path.is_absolute() || path.has_root_name() ||
        std::ranges::any_of(path, [](const auto& part) { return part == "." || part == ".."; })) {
        return Result<std::string>::Err(CacheError(
            "Rebuildable cache locator must be project-relative", ErrorCode::InvalidPath));
    }
    return io::PathToGenericUtf8(path);
}

struct ProtectionSet {
    std::set<std::string> groups;
    std::set<std::string> wholeRoots;
};

auto ProtectLocator(ProtectionSet& protection, std::string_view locator) -> void {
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
    const auto indexPath = asset_database::AssetDatabasePathForProject(root);
    DUCT_TRY_ASSIGN(auto bytes, ReadBoundedFile(indexPath, kMaxIndexBytes));
    if (!bytes)
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(auto database, asset_database::ParseAssetDatabaseFromJson(*bytes));
    for (const auto& entry : database.GetEntries()) {
        DUCT_TRY(ProtectIndexLocator(protection, entry.latestOutputPath));
        ProtectLocator(protection, std::string(".duct/artifacts/") +
                                       core::FormatGuid(entry.artifactId));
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
        ProtectLocator(protection,
                       std::string(".duct/artifacts/") + core::FormatGuid(artifactId));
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
            CacheError("Rebuildable cache root cannot be inspected: " + directory.string(),
                       ErrorCode::InvalidPath));
    }
    const auto foldedRoot = Folded(std::string(purgeRoot));
    const bool keepAll = protection.wholeRoots.contains(foldedRoot);
    std::vector<std::filesystem::path> unreferenced;
    for (auto it = std::filesystem::directory_iterator(directory, ec);
         it != std::filesystem::directory_iterator(); it.increment(ec)) {
        if (ec) {
            return Result<void>::Err(
                CacheError("Cannot enumerate rebuildable cache: " + ec.message(),
                           ErrorCode::InvalidPath));
        }
        const auto childStatus = it->symlink_status(ec);
        if (ec) {
            return Result<void>::Err(
                CacheError("Cannot inspect rebuildable cache entry: " + ec.message(),
                           ErrorCode::InvalidPath));
        }
        if (std::filesystem::is_symlink(childStatus) ||
            !std::filesystem::is_directory(childStatus))
            continue;
        const auto relative = it->path().lexically_relative(projectRoot);
        DUCT_TRY_ASSIGN(auto locator, GenericRelative(relative));
        if (keepAll || protection.groups.contains(Folded(locator)))
            continue;
        unreferenced.push_back(it->path());
    }
    for (const auto& victim : unreferenced) {
        std::filesystem::remove_all(victim, ec);
        if (ec) {
            return Result<void>::Err(
                CacheError("Cannot remove unreferenced cache directory: " + ec.message(),
                           ErrorCode::PlatformFailure));
        }
        ++removed;
    }
    return Result<void>::Ok();
}

auto PurgeRootExists(const std::filesystem::path& projectRoot, std::string_view purgeRoot)
    -> bool {
    auto relative = io::PathFromUtf8(purgeRoot);
    if (relative.IsErr())
        return false;
    std::error_code ec;
    return std::filesystem::is_directory(projectRoot / relative.Unwrap(), ec);
}
} // namespace

auto PurgeRebuildableProjectCache(const std::filesystem::path& projectRoot,
                                  const PurgeProjectCacheRequest& request)
    -> Result<PurgeProjectCacheOutcome> {
    std::error_code ec;
    const auto root = std::filesystem::canonical(projectRoot, ec);
    if (ec) {
        return Result<PurgeProjectCacheOutcome>::Err(
            CacheError(ec.message(), ErrorCode::InvalidPath));
    }
    ProtectionSet protection;
    DUCT_TRY(LoadLastGoodLocators(root, protection));
    DUCT_TRY_ASSIGN(const bool journalPresent, LoadJournalLocators(root, protection));
    DUCT_TRY(ProtectRequestBindings(root, request, protection));

    const bool hasPurgeRoot = std::ranges::any_of(
        kPurgeRoots, [&](std::string_view purgeRoot) { return PurgeRootExists(root, purgeRoot); });
    std::unique_ptr<asset_database::ProjectAssetWriteSession> writer;
    if (hasPurgeRoot && !journalPresent) {
        DUCT_TRY_ASSIGN(writer, asset_database::ProjectAssetWriteSession::Begin(root));
    }
    (void)writer;

    PurgeProjectCacheOutcome outcome;
    for (const auto purgeRoot : kPurgeRoots)
        DUCT_TRY(PurgeRootChildren(root, purgeRoot, protection, outcome.removedDirectoryCount));
    return Result<PurgeProjectCacheOutcome>::Ok(std::move(outcome));
}
} // namespace duct::asset_importer
