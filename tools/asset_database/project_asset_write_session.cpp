#include "project_asset_write_session.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/identity/guid.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/log.h"

#include <algorithm>
#include <cctype>
#include <cwctype>
#include <fstream>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace duct::asset_database {
namespace {
using Json = nlohmann::ordered_json;
constexpr std::size_t kMaxFileBytes = 512U * 1024U * 1024U;
constexpr std::size_t kMaxUpdateCount = 10000;
constexpr std::size_t kMaxJournalBytes = 8U * 1024U * 1024U;
constexpr std::string_view kJournalName = ".duct/asset-transaction.json";

struct ProjectPathLess {
    bool operator()(const std::filesystem::path& left, const std::filesystem::path& right) const {
#if defined(_WIN32)
        const auto leftText = left.generic_wstring();
        const auto rightText = right.generic_wstring();
        return CompareStringOrdinal(leftText.c_str(), static_cast<int>(leftText.size()),
                                    rightText.c_str(), static_cast<int>(rightText.size()),
                                    TRUE) == CSTR_LESS_THAN;
#else
        return left < right;
#endif
    }
};

Error WriteError(std::string message) {
    return Error(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Tooling);
}

auto ContainedPath(const std::filesystem::path& root, const std::filesystem::path& relative)
    -> Result<std::filesystem::path> {
    if (relative.empty() || relative.is_absolute() || relative.has_root_name() ||
        std::ranges::any_of(relative,
                            [](const auto& part) { return part == ".." || part == "."; })) {
        return Result<std::filesystem::path>::Err(
            WriteError("Asset write path must be project-relative"));
    }
    auto path = root;
    for (const auto& part : relative) {
#if defined(_WIN32)
        const auto& component = part.native();
        auto device = component.substr(0, component.find(L'.'));
        std::ranges::transform(device, device.begin(), [](wchar_t c) { return std::towupper(c); });
        const bool reserved =
            device == L"CON" || device == L"PRN" || device == L"AUX" || device == L"NUL" ||
            device == L"CONIN$" || device == L"CONOUT$" ||
            (device.size() == 4 && (device.starts_with(L"COM") || device.starts_with(L"LPT")) &&
             ((device[3] >= L'1' && device[3] <= L'9') || device[3] == L'\u00b9' ||
              device[3] == L'\u00b2' || device[3] == L'\u00b3'));
        if (component.empty() || component.back() == L'.' || component.back() == L' ' ||
            component.find_first_of(L":<>\"|?*") != std::wstring::npos ||
            std::ranges::any_of(component, [](wchar_t c) { return c < 32; }) ||
            component.size() > 255 || reserved) {
            return Result<std::filesystem::path>::Err(
                WriteError("Asset path contains an unsupported Windows component"));
        }
#endif
        path /= part;
        std::error_code ec;
        const auto status = std::filesystem::symlink_status(path, ec);
        if (ec && ec != std::errc::no_such_file_or_directory) {
            return Result<std::filesystem::path>::Err(
                WriteError("Cannot inspect asset write path: " + ec.message()));
        }
        if (std::filesystem::is_symlink(status)) {
            return Result<std::filesystem::path>::Err(
                WriteError("Asset write paths cannot traverse symbolic links"));
        }
    }
    return Result<std::filesystem::path>::Ok(std::move(path));
}

auto ReadOptional(const std::filesystem::path& path, std::size_t limit = kMaxFileBytes)
    -> Result<std::optional<std::vector<std::byte>>> {
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(path, ec);
    if (status.type() == std::filesystem::file_type::not_found &&
        (!ec || ec == std::errc::no_such_file_or_directory)) {
        return Result<std::optional<std::vector<std::byte>>>::Ok(std::nullopt);
    }
    if (ec || !std::filesystem::is_regular_file(status)) {
        return Result<std::optional<std::vector<std::byte>>>::Err(
            WriteError("Asset transaction requires a regular file: " + path.string()));
    }
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (!file || size < 0 || static_cast<std::uintmax_t>(size) > limit) {
        return Result<std::optional<std::vector<std::byte>>>::Err(WriteError(
            "Asset transaction file cannot be read within its byte limit: " + path.string()));
    }
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!file || file.peek() != std::char_traits<char>::eof()) {
        return Result<std::optional<std::vector<std::byte>>>::Err(
            WriteError("Asset transaction file changed or could not be read: " + path.string()));
    }
    return Result<std::optional<std::vector<std::byte>>>::Ok(std::move(bytes));
}

auto Digest(const std::optional<std::vector<std::byte>>& bytes) -> std::string {
    return bytes ? core::FormatSha256Hex(core::Sha256(*bytes)) : std::string{};
}

auto ApplyFile(const std::filesystem::path& path,
               const std::optional<std::vector<std::byte>>& bytes) -> Result<void> {
    if (bytes) {
        return io::WriteBinaryFileAtomic(path, *bytes, "Asset transaction");
    }
    std::error_code ec;
    std::filesystem::remove(path, ec);
    if (ec) {
        return Result<void>::Err(WriteError("Cannot remove transaction file: " + ec.message()));
    }
    return Result<void>::Ok();
}

auto ValidateTarget(const std::filesystem::path& root, const std::filesystem::path& relative)
    -> Result<std::filesystem::path> {
    DUCT_TRY_ASSIGN(auto text, io::PathToGenericUtf8(relative));
#if defined(_WIN32)
    std::ranges::transform(text, text.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
#endif
    if (text == kJournalName || text == ".duct/assets.lock" ||
        text.starts_with(".duct/transactions/") || text.starts_with(".git/") || text == ".git" ||
        text == ".duct" || text == ".duct/transactions") {
        return Result<std::filesystem::path>::Err(
            WriteError("Asset update targets transaction or repository control data"));
    }
    return ContainedPath(root, relative);
}
} // namespace

struct ProjectAssetReadSession::Impl {
    std::filesystem::path lockPath;
    bool lockAbsent = false;
#if defined(_WIN32)
    HANDLE lock = INVALID_HANDLE_VALUE;
    ~Impl() {
        if (lock != INVALID_HANDLE_VALUE)
            CloseHandle(lock);
    }
#else
    int lock = -1;
    ~Impl() {
        if (lock >= 0)
            close(lock);
    }
#endif
};

ProjectAssetReadSession::ProjectAssetReadSession(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}
ProjectAssetReadSession::~ProjectAssetReadSession() = default;

auto ProjectAssetReadSession::Begin(const std::filesystem::path& root)
    -> Result<std::unique_ptr<ProjectAssetReadSession>> {
    auto impl = std::make_unique<Impl>();
    DUCT_TRY_ASSIGN(impl->lockPath, ContainedPath(root, ".duct/assets.lock"));
    std::error_code ec;
    impl->lockAbsent = !std::filesystem::exists(impl->lockPath, ec);
    if (ec)
        return Result<std::unique_ptr<ProjectAssetReadSession>>::Err(
            WriteError("Cannot inspect asset query lock: " + ec.message()));
    if (!impl->lockAbsent) {
#if defined(_WIN32)
        impl->lock = CreateFileW(impl->lockPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (impl->lock == INVALID_HANDLE_VALUE) {
            return Result<std::unique_ptr<ProjectAssetReadSession>>::Err(WriteError(
                "Asset writer is active or query lock is inaccessible; refresh when idle"));
        }
#else
        impl->lock = open(impl->lockPath.c_str(), O_RDONLY | O_CLOEXEC);
        if (impl->lock < 0 || flock(impl->lock, LOCK_SH | LOCK_NB) != 0) {
            return Result<std::unique_ptr<ProjectAssetReadSession>>::Err(WriteError(
                "Asset writer is active or query lock is inaccessible; refresh when idle"));
        }
#endif
    }
    DUCT_TRY_ASSIGN(auto journal, ContainedPath(root, std::filesystem::path(kJournalName)));
    const bool recoveryRequired = std::filesystem::exists(journal, ec);
    if (ec || recoveryRequired) {
        return Result<std::unique_ptr<ProjectAssetReadSession>>::Err(
            WriteError("Project asset transaction requires recovery before querying"));
    }
    return Result<std::unique_ptr<ProjectAssetReadSession>>::Ok(
        std::unique_ptr<ProjectAssetReadSession>(new ProjectAssetReadSession(std::move(impl))));
}

auto ProjectAssetReadSession::ValidatePublication() const -> Result<void> {
    if (!impl_->lockAbsent)
        return Result<void>::Ok();
    std::error_code ec;
    const bool writerAppeared = std::filesystem::exists(impl_->lockPath, ec);
    if (ec || writerAppeared)
        return Result<void>::Err(
            WriteError("Asset writer appeared during query; refresh to read a consistent catalog"));
    return Result<void>::Ok();
}

struct ProjectAssetWriteSession::Impl {
    std::filesystem::path root;
    std::filesystem::path staging;
#if defined(_WIN32)
    HANDLE lock = INVALID_HANDLE_VALUE;
#else
    int lock = -1;
#endif
    bool committed = false;

    ~Impl() {
        if (!staging.empty()) {
            std::error_code ec;
            const bool journalExists =
                std::filesystem::exists(root / std::filesystem::path(kJournalName), ec);
            if (!ec && !journalExists) {
                std::filesystem::remove_all(staging, ec);
                if (ec)
                    DUCT_LOG_WARN(log::Category{"AssetTransaction"}, "Cannot clean staging: %s",
                                  ec.message().c_str());
            }
        }
#if defined(_WIN32)
        if (lock != INVALID_HANDLE_VALUE)
            CloseHandle(lock);
#else
        if (lock >= 0)
            close(lock);
#endif
    }

    auto Recover() -> Result<void> {
        DUCT_TRY_ASSIGN(auto journalPath, ContainedPath(root, std::filesystem::path(kJournalName)));
        DUCT_TRY_ASSIGN(auto bytes, ReadOptional(journalPath, kMaxJournalBytes));
        if (!bytes)
            return Result<void>::Ok();
        Json journal;
        try {
            journal = Json::parse(reinterpret_cast<const char*>(bytes->data()),
                                  reinterpret_cast<const char*>(bytes->data() + bytes->size()));
            if (!journal.is_object() ||
                (journal.at("schemaVersion") != 1 && journal.at("schemaVersion") != 2) ||
                !journal.at("operation").is_string() || !journal.at("committed").is_boolean() ||
                !journal.at("files").is_array() || journal.at("files").size() > kMaxUpdateCount ||
                !journal.at("directories").is_array() ||
                journal.at("directories").size() > kMaxUpdateCount) {
                return Result<void>::Err(WriteError("Asset transaction journal schema is invalid"));
            }
            const auto operation = journal.at("operation").get<std::string>();
            auto id = core::ParseGuid(operation);
            if (id.IsErr() || core::FormatGuid(id.Unwrap()) != operation) {
                return Result<void>::Err(
                    WriteError("Asset transaction journal operation id is invalid"));
            }
            DUCT_TRY_ASSIGN(
                auto archive,
                ContainedPath(root, std::filesystem::path(".duct/transactions") / operation));
            struct RecoveryFile {
                std::filesystem::path target;
                std::optional<std::vector<std::byte>> before;
            };
            std::vector<RecoveryFile> recovery;
            std::vector<std::filesystem::path> directories;
            std::set<std::filesystem::path, ProjectPathLess> unique;
            std::set<std::filesystem::path, ProjectPathLess> requestedDirectories;
            if (journal.at("schemaVersion") == 2) {
                const auto& requested = journal.at("newDirectories");
                if (!requested.is_array() || requested.size() > kMaxUpdateCount)
                    return Result<void>::Err(WriteError("Invalid directory creation journal"));
                for (const auto& value : requested) {
                    DUCT_TRY_ASSIGN(auto relative, io::PathFromUtf8(value.get<std::string>()));
                    DUCT_TRY_ASSIGN(auto path, ValidateTarget(root, relative));
                    if (!requestedDirectories.insert(path).second)
                        return Result<void>::Err(WriteError("Duplicate directory creation target"));
                }
            }
            // Validate the entire recovery set before restoring any file.
            for (std::size_t index = 0; index < journal.at("files").size(); ++index) {
                const auto& entry = journal.at("files")[index];
                DUCT_TRY_ASSIGN(auto relative,
                                io::PathFromUtf8(entry.at("path").get<std::string>()));
                DUCT_TRY_ASSIGN(auto target, ValidateTarget(root, relative));
                auto recoveryTarget = target;
                if (entry.contains("previousPathSpelling")) {
                    DUCT_TRY_ASSIGN(
                        auto previous,
                        io::PathFromUtf8(entry.at("previousPathSpelling").get<std::string>()));
                    DUCT_TRY_ASSIGN(recoveryTarget, ValidateTarget(root, previous));
                    if (recoveryTarget.parent_path() != target.parent_path() ||
                        ProjectPathLess{}(recoveryTarget, target) ||
                        ProjectPathLess{}(target, recoveryTarget))
                        return Result<void>::Err(WriteError("Invalid case-only recovery target"));
                }
                if (!unique.insert(target).second)
                    return Result<void>::Err(WriteError("Duplicate journal target"));
                if (journal.at("committed").get<bool>())
                    continue;
                DUCT_TRY_ASSIGN(auto beforePath,
                                ContainedPath(archive, std::filesystem::path("before") /
                                                           std::to_string(index)));
                DUCT_TRY_ASSIGN(auto before, ReadOptional(beforePath));
                if (Digest(before) != entry.at("beforeHash").get<std::string>()) {
                    return Result<void>::Err(
                        WriteError("Asset recovery backup is missing or corrupted"));
                }
                DUCT_TRY_ASSIGN(auto live, ReadOptional(target));
                const auto liveHash = Digest(live);
                if (liveHash != entry.at("beforeHash").get<std::string>() &&
                    liveHash != entry.at("afterHash").get<std::string>()) {
                    return Result<void>::Err(
                        WriteError("Asset recovery conflicts with an external file change: " +
                                   target.string()));
                }
                recovery.push_back({std::move(recoveryTarget), std::move(before)});
            }
            for (const auto& directory : journal.at("directories")) {
                DUCT_TRY_ASSIGN(auto relative, io::PathFromUtf8(directory.get<std::string>()));
                DUCT_TRY_ASSIGN(auto path, ValidateTarget(root, relative));
                auto isAncestor = [&](const auto& target) {
                    for (auto parent = target.parent_path(); parent != root && !parent.empty();
                         parent = parent.parent_path()) {
                        if (!ProjectPathLess{}(parent, path) && !ProjectPathLess{}(path, parent))
                            return true;
                    }
                    return false;
                };
                const bool isParent = requestedDirectories.contains(path) ||
                                      std::ranges::any_of(requestedDirectories, isAncestor) ||
                                      std::ranges::any_of(unique, isAncestor);
                std::error_code directoryError;
                const auto status = std::filesystem::symlink_status(path, directoryError);
                if (!isParent ||
                    (directoryError && directoryError != std::errc::no_such_file_or_directory) ||
                    (std::filesystem::exists(status) && !std::filesystem::is_directory(status))) {
                    return Result<void>::Err(WriteError("Invalid asset recovery directory"));
                }
                directories.push_back(std::move(path));
            }
            for (const auto& requested : requestedDirectories)
                if (std::ranges::find(directories, requested) == directories.end())
                    return Result<void>::Err(
                        WriteError("Missing directory creation recovery record"));
            std::ranges::sort(directories, ProjectPathLess{});
            if (std::adjacent_find(directories.begin(), directories.end(),
                                   [](const auto& a, const auto& b) {
                                       return !ProjectPathLess{}(a, b) && !ProjectPathLess{}(b, a);
                                   }) != directories.end())
                return Result<void>::Err(WriteError("Duplicate asset recovery directory"));
            if (!journal.at("committed").get<bool>()) {
                for (auto it = recovery.rbegin(); it != recovery.rend(); ++it) {
                    DUCT_TRY(ApplyFile(it->target, it->before));
                }
                for (auto it = directories.rbegin(); it != directories.rend(); ++it) {
                    std::error_code ec;
                    std::filesystem::remove(*it, ec);
                    if (ec)
                        return Result<void>::Err(
                            WriteError("Asset recovery directory conflict: " + ec.message()));
                }
            }
            std::error_code ec;
            // The journal is retired before its validated, operation-owned archive.
            std::filesystem::remove(journalPath, ec);
            if (ec)
                return Result<void>::Err(
                    WriteError("Cannot retire asset transaction journal: " + ec.message()));
            std::filesystem::remove_all(archive, ec);
            if (ec)
                return Result<void>::Err(
                    WriteError("Cannot clean asset transaction archive: " + ec.message()));
            return Result<void>::Ok();
        } catch (const Json::exception& error) {
            return Result<void>::Err(
                WriteError("Invalid asset transaction journal: " + std::string(error.what())));
        }
    }
};

ProjectAssetWriteSession::ProjectAssetWriteSession(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}
ProjectAssetWriteSession::~ProjectAssetWriteSession() = default;
auto ProjectAssetWriteSession::StagingRoot() const noexcept -> const std::filesystem::path& {
    return impl_->staging;
}

auto ProjectAssetWriteSession::Begin(const std::filesystem::path& projectRoot)
    -> Result<std::unique_ptr<ProjectAssetWriteSession>> {
    auto impl = std::make_unique<Impl>();
    std::error_code ec;
    impl->root = std::filesystem::canonical(projectRoot, ec);
    if (ec)
        return Result<std::unique_ptr<ProjectAssetWriteSession>>::Err(
            WriteError("Project root is unavailable: " + ec.message()));
    DUCT_TRY_ASSIGN(auto control, ContainedPath(impl->root, ".duct"));
    std::filesystem::create_directories(control, ec);
    if (ec)
        return Result<std::unique_ptr<ProjectAssetWriteSession>>::Err(
            WriteError("Cannot create project asset control directory: " + ec.message()));
    DUCT_TRY_ASSIGN(auto lockPath, ContainedPath(impl->root, ".duct/assets.lock"));
#if defined(_WIN32)
    impl->lock = CreateFileW(lockPath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                             OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (impl->lock == INVALID_HANDLE_VALUE) {
        return Result<std::unique_ptr<ProjectAssetWriteSession>>::Err(
            WriteError("Project asset writer is busy or its lock cannot be opened"));
    }
#else
    impl->lock = open(lockPath.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (impl->lock < 0 || flock(impl->lock, LOCK_EX | LOCK_NB) != 0) {
        return Result<std::unique_ptr<ProjectAssetWriteSession>>::Err(
            WriteError("Project asset writer is busy or its lock cannot be opened"));
    }
#endif
    DUCT_TRY(impl->Recover());
    const auto operation = core::FormatGuid(core::GenerateGuidV4());
    DUCT_TRY_ASSIGN(
        impl->staging,
        ContainedPath(impl->root, std::filesystem::path(".duct/transactions") / operation));
    if (!std::filesystem::create_directories(impl->staging, ec) || ec) {
        return Result<std::unique_ptr<ProjectAssetWriteSession>>::Err(
            WriteError("Cannot create unique asset staging directory"));
    }
    return Result<std::unique_ptr<ProjectAssetWriteSession>>::Ok(
        std::unique_ptr<ProjectAssetWriteSession>(new ProjectAssetWriteSession(std::move(impl))));
}

auto ProjectAssetWriteSession::Commit(std::span<const ProjectAssetFileUpdate> updates,
                                      const std::atomic_bool& cancelled,
                                      std::span<const std::filesystem::path> newDirectories)
    -> Result<ProjectAssetCommitOutcome> {
    if (impl_->committed || (updates.empty() && newDirectories.empty()) ||
        updates.size() + newDirectories.size() > kMaxUpdateCount) {
        return Result<ProjectAssetCommitOutcome>::Err(
            WriteError("Asset commit requires a nonempty, bounded, unpublished write set"));
    }
    Json journal{{"schemaVersion", 2},           {"operation", impl_->staging.filename().string()},
                 {"committed", false},           {"files", Json::array()},
                 {"directories", Json::array()}, {"newDirectories", Json::array()}};
    std::set<std::filesystem::path, ProjectPathLess> unique;
    std::set<std::filesystem::path, ProjectPathLess> directories;
    std::vector<std::filesystem::path> targets;
    std::size_t totalBytes = 0;
    for (const auto& relative : newDirectories) {
        DUCT_TRY_ASSIGN(auto target, ValidateTarget(impl_->root, relative));
        std::error_code ec;
        const bool exists = std::filesystem::exists(target, ec);
        if (ec || exists || !unique.insert(target).second)
            return Result<ProjectAssetCommitOutcome>::Err(WriteError(
                "Directory creation target exists, is duplicated, or cannot be inspected"));
        DUCT_TRY_ASSIGN(auto text, io::PathToGenericUtf8(relative));
        journal["newDirectories"].push_back(text);
        for (auto parent = relative; !parent.empty(); parent = parent.parent_path()) {
            const bool parentExists = std::filesystem::exists(impl_->root / parent, ec);
            if (ec)
                return Result<ProjectAssetCommitOutcome>::Err(WriteError(ec.message()));
            if (parentExists)
                break;
            directories.insert(parent);
        }
    }
    for (std::size_t index = 0; index < updates.size(); ++index) {
        if (cancelled.load())
            return Result<ProjectAssetCommitOutcome>::Err(
                ErrorCode::OperationCancelled, "Asset operation cancelled before publication",
                ErrorSubsystem::Tooling);
        const auto& update = updates[index];
        DUCT_TRY_ASSIGN(auto target, ValidateTarget(impl_->root, update.relativePath));
        if (!unique.insert(target).second)
            return Result<ProjectAssetCommitOutcome>::Err(
                WriteError("Duplicate asset write target"));
        if (update.bytes && update.bytes->size() > kMaxFileBytes)
            return Result<ProjectAssetCommitOutcome>::Err(
                WriteError("Asset update exceeds file byte limit"));
        DUCT_TRY_ASSIGN(auto before, ReadOptional(target));
        if (update.previousPathSpelling) {
            DUCT_TRY_ASSIGN(auto previous,
                            ValidateTarget(impl_->root, *update.previousPathSpelling));
            if (!before || !update.bytes || previous.parent_path() != target.parent_path() ||
                ProjectPathLess{}(previous, target) || ProjectPathLess{}(target, previous))
                return Result<ProjectAssetCommitOutcome>::Err(
                    WriteError("Invalid case-only file update"));
        }
        totalBytes += (before ? before->size() : 0) + (update.bytes ? update.bytes->size() : 0);
        if (totalBytes > 4ULL * kMaxFileBytes)
            return Result<ProjectAssetCommitOutcome>::Err(
                WriteError("Asset update set exceeds byte limit"));
        if (before)
            DUCT_TRY(io::WriteBinaryFileAtomic(impl_->staging / "before" / std::to_string(index),
                                               *before));
        if (update.bytes)
            DUCT_TRY(io::WriteBinaryFileAtomic(impl_->staging / "after" / std::to_string(index),
                                               *update.bytes));
        DUCT_TRY_ASSIGN(auto relative, io::PathToGenericUtf8(update.relativePath));
        journal["files"].push_back({{"path", relative},
                                    {"beforeHash", Digest(before)},
                                    {"afterHash", Digest(update.bytes)}});
        if (update.previousPathSpelling) {
            DUCT_TRY_ASSIGN(auto previous, io::PathToGenericUtf8(*update.previousPathSpelling));
            journal["files"].back()["previousPathSpelling"] = previous;
        }
        if (update.bytes) {
            auto parent = update.relativePath.parent_path();
            while (!parent.empty()) {
                std::error_code ec;
                const bool exists = std::filesystem::exists(impl_->root / parent, ec);
                if (ec)
                    return Result<ProjectAssetCommitOutcome>::Err(
                        WriteError("Cannot inspect asset destination directory: " + ec.message()));
                if (exists)
                    break;
                directories.insert(parent);
                parent = parent.parent_path();
            }
        }
        targets.push_back(std::move(target));
    }
    for (const auto& directory : directories) {
        DUCT_TRY_ASSIGN(auto text, io::PathToGenericUtf8(directory));
        journal["directories"].push_back(text);
    }
    if (cancelled.load())
        return Result<ProjectAssetCommitOutcome>::Err(
            ErrorCode::OperationCancelled, "Asset operation cancelled before publication",
            ErrorSubsystem::Tooling);
    for (std::size_t index = 0; index < targets.size(); ++index) {
        DUCT_TRY_ASSIGN(auto current, ReadOptional(targets[index]));
        if (Digest(current) != journal["files"][index]["beforeHash"].get<std::string>())
            return Result<ProjectAssetCommitOutcome>::Err(WriteError(
                "Asset destination changed during preparation: " + targets[index].string()));
    }
    const auto journalPath = impl_->root / std::filesystem::path(kJournalName);
    const auto journalText = journal.dump();
    if (journalText.size() > kMaxJournalBytes || directories.size() > kMaxUpdateCount) {
        return Result<ProjectAssetCommitOutcome>::Err(
            WriteError("Asset transaction journal exceeds its size limit"));
    }
    DUCT_TRY(io::WriteTextFileAtomic(journalPath, journalText, "Prepare asset journal"));
    for (const auto& directory : directories) {
        std::error_code ec;
        std::filesystem::create_directory(impl_->root / directory, ec);
        if (ec) {
            auto failure = WriteError("Cannot create asset directory: " + ec.message());
            auto restored = impl_->Recover();
            if (restored.IsErr())
                failure = std::move(failure).WithRelated(std::move(restored).TakeError());
            return Result<ProjectAssetCommitOutcome>::Err(std::move(failure));
        }
    }
    for (std::size_t index = 0; index < updates.size(); ++index) {
        auto applied = ApplyFile(targets[index], updates[index].bytes);
        if (applied.IsErr()) {
            auto failure = std::move(applied).TakeError();
            auto restored = impl_->Recover();
            if (restored.IsErr())
                failure = std::move(failure).WithRelated(std::move(restored).TakeError());
            return Result<ProjectAssetCommitOutcome>::Err(std::move(failure));
        }
    }
    journal["committed"] = true;
    auto marked = io::WriteTextFileAtomic(journalPath, journal.dump(), "Commit asset journal");
    if (marked.IsErr()) {
        auto failure = std::move(marked).TakeError();
        auto restored = impl_->Recover();
        if (restored.IsErr())
            failure = std::move(failure).WithRelated(std::move(restored).TakeError());
        return Result<ProjectAssetCommitOutcome>::Err(std::move(failure));
    }
    impl_->committed = true;
    ProjectAssetCommitOutcome outcome;
    auto cleaned = impl_->Recover();
    if (cleaned.IsErr())
        outcome.cleanupDiagnostic = std::string(cleaned.GetError().Message());
    return Result<ProjectAssetCommitOutcome>::Ok(std::move(outcome));
}
} // namespace duct::asset_database
