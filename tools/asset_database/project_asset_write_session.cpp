// Containment and content checks use path names that can be replaced before use by a
// process with local write access to the project directory. Eliminating this window
// requires retaining directory/file handles across validation, ApplyFile and recovery;
// moving path checks closer to an operation does not make those operations atomic.

#include "project_asset_write_session.h"
#include "asset_database.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/identity/guid.h"
#include "engine/core/io/atomic_directory.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/log.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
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
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace duct::asset_database {
namespace {
using Json = nlohmann::ordered_json;
constexpr std::size_t kMaxUpdateCount = kMaxFileCount;
constexpr std::size_t kMaxJournalBytes = 8U * 1024U * 1024U;
constexpr std::string_view kJournalName = ".duct/asset-transaction.json";

struct ProjectPathLess {
    bool operator()(const std::filesystem::path& left, const std::filesystem::path& right) const {
        return ComparePathTextHostCase(left, right) < 0;
    }
};

[[nodiscard]] auto EquivalentPaths(const std::filesystem::path& left,
                                   const std::filesystem::path& right) noexcept -> bool {
    return !ProjectPathLess{}(left, right) && !ProjectPathLess{}(right, left);
}

[[nodiscard]] auto SameFilename(const std::filesystem::path& left,
                                const std::filesystem::path& right) noexcept -> bool {
    return left.filename().native() == right.filename().native();
}

// Same error mapping as the importer: path/symlink -> InvalidPath; filesystem
// inspect/read/remove -> PlatformFailure; limits and persistent payload -> InvalidData;
// destination/identity collision -> AlreadyExists; missing -> FileNotFound;
// identity/metadata race or mixed precondition -> InvalidState.

auto ContainedPath(const std::filesystem::path& root, const std::filesystem::path& relative)
    -> Result<std::filesystem::path> {
    if (relative.empty() || relative.is_absolute() || relative.has_root_name() ||
        std::ranges::any_of(relative,
                            [](const auto& part) { return part == ".." || part == "."; })) {
        return Result<std::filesystem::path>::Err(Error(ErrorCode::InvalidPath,
                                                        "Asset write path must be project-relative",
                                                        ErrorSubsystem::Tooling));
    }
    auto path = root;
    for (const auto& part : relative) {
#if defined(_WIN32)
        const auto& component = part.native();
        const auto componentText = io::PathToUtf8(part);
        const bool reserved =
            componentText.IsErr() || IsReservedWindowsDeviceName(componentText.Unwrap());
        if (component.empty() || component.back() == L'.' || component.back() == L' ' ||
            component.find_first_of(L":<>\"|?*") != std::wstring::npos ||
            std::ranges::any_of(component, [](wchar_t c) { return c < 32; }) ||
            component.size() > 255 || reserved) {
            return Result<std::filesystem::path>::Err(Error(
                ErrorCode::InvalidPath, "Asset path contains an unsupported Windows component",
                ErrorSubsystem::Tooling));
        }
#endif
        path /= part;
        std::error_code ec;
        const auto status = std::filesystem::symlink_status(path, ec);
        if (ec && ec != std::errc::no_such_file_or_directory) {
            return Result<std::filesystem::path>::Err(
                Error(ErrorCode::PlatformFailure,
                      "Cannot inspect asset write path: " + ec.message(), ErrorSubsystem::Tooling));
        }
        if (std::filesystem::is_symlink(status)) {
            return Result<std::filesystem::path>::Err(
                Error(ErrorCode::InvalidPath, "Asset write paths cannot traverse symbolic links",
                      ErrorSubsystem::Tooling));
        }
    }
    return Result<std::filesystem::path>::Ok(std::move(path));
}

auto ReadOptional(const std::filesystem::path& path, std::size_t limit)
    -> Result<std::optional<std::vector<std::byte>>> {
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(path, ec);
    if (status.type() == std::filesystem::file_type::not_found &&
        (!ec || ec == std::errc::no_such_file_or_directory)) {
        return Result<std::optional<std::vector<std::byte>>>::Ok(std::nullopt);
    }
    if (ec || !std::filesystem::is_regular_file(status)) {
        return Result<std::optional<std::vector<std::byte>>>::Err(Error(
            ErrorCode::InvalidData, "Asset transaction requires a regular file: " + path.string(),
            ErrorSubsystem::Tooling));
    }
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (!file || size < 0 || static_cast<std::uintmax_t>(size) > limit) {
        return Result<std::optional<std::vector<std::byte>>>::Err(
            Error(ErrorCode::InvalidData,
                  "Asset transaction file cannot be read within its byte limit: " + path.string(),
                  ErrorSubsystem::Tooling));
    }
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!file || file.peek() != std::char_traits<char>::eof()) {
        return Result<std::optional<std::vector<std::byte>>>::Err(
            Error(ErrorCode::InvalidState,
                  "Asset transaction file changed or could not be read: " + path.string(),
                  ErrorSubsystem::Tooling));
    }
    return Result<std::optional<std::vector<std::byte>>>::Ok(std::move(bytes));
}

struct FileState {
    std::uint64_t size = 0;
    // Empty is absent; an empty file has the ordinary SHA-256 digest.
    std::string hash;
};

auto ReadFileState(const std::filesystem::path& path, std::uint64_t limit) -> Result<FileState> {
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(path, ec);
    if (status.type() == std::filesystem::file_type::not_found &&
        (!ec || ec == std::errc::no_such_file_or_directory))
        return Result<FileState>::Ok({});
    if (ec || !std::filesystem::is_regular_file(status))
        return Result<FileState>::Err(ErrorCode::InvalidData,
                                      "Asset transaction requires a regular file: " + path.string(),
                                      ErrorSubsystem::Tooling);
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (!file || size < 0 || static_cast<std::uint64_t>(size) > limit)
        return Result<FileState>::Err(
            ErrorCode::InvalidData,
            "Asset transaction file cannot be read within its byte limit: " + path.string(),
            ErrorSubsystem::Tooling);
    FileState state{.size = static_cast<std::uint64_t>(size), .hash = {}};
    file.seekg(0);
    core::Sha256Hasher hasher;
    std::array<std::byte, 64 * 1024> buffer;
    auto remaining = state.size;
    while (remaining != 0) {
        const auto count =
            static_cast<std::size_t>(std::min<std::uint64_t>(remaining, buffer.size()));
        file.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(count));
        if (!file)
            return Result<FileState>::Err(ErrorCode::InvalidState,
                                          "Asset transaction file changed or could not be read: " +
                                              path.string(),
                                          ErrorSubsystem::Tooling);
        hasher.Update(std::span{buffer}.first(count));
        remaining -= count;
    }
    if (file.peek() != std::char_traits<char>::eof() || file.bad())
        return Result<FileState>::Err(ErrorCode::InvalidState,
                                      "Asset transaction file changed or could not be read: " +
                                          path.string(),
                                      ErrorSubsystem::Tooling);
    state.hash = core::FormatSha256Hex(hasher.Digest());
    return Result<FileState>::Ok(std::move(state));
}

// Verify the source during the copy, before the atomic writer replaces the target.
// Recovery must not publish a backup changed after the whole-set validation.
auto CopyVerifiedFile(const std::filesystem::path& source, const std::filesystem::path& destination,
                      const FileState& expected) -> Result<void> {
    std::ifstream file(source, std::ios::binary);
    if (!file)
        return Result<void>::Err(ErrorCode::PlatformFailure,
                                 "Cannot open asset transaction copy source: " + source.string(),
                                 ErrorSubsystem::Tooling);
    core::Sha256Hasher hasher;
    auto remaining = expected.size;
    return io::WriteBinaryStreamAtomic(
        destination,
        [&](std::span<std::byte> buffer) -> Result<std::size_t> {
            if (remaining == 0) {
                if (file.peek() != std::char_traits<char>::eof() || file.bad() ||
                    core::FormatSha256Hex(hasher.Digest()) != expected.hash)
                    return Result<std::size_t>::Err(ErrorCode::InvalidState,
                                                    "Asset transaction copy source changed: " +
                                                        source.string(),
                                                    ErrorSubsystem::Tooling);
                return Result<std::size_t>::Ok(0);
            }
            const auto count =
                static_cast<std::size_t>(std::min<std::uint64_t>(remaining, buffer.size()));
            file.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(count));
            if (!file)
                return Result<std::size_t>::Err(ErrorCode::PlatformFailure,
                                                "Cannot read asset transaction copy source: " +
                                                    source.string(),
                                                ErrorSubsystem::Tooling);
            hasher.Update(buffer.first(count));
            remaining -= count;
            return Result<std::size_t>::Ok(count);
        },
        "Asset transaction copy");
}

// Filesystem identity lets recovery distinguish the moved directory from an
// unrelated directory created later at either locator.
auto DirectoryIdentity(const std::filesystem::path& path) -> Result<std::string> {
#if defined(_WIN32)
    const auto handle = CreateFileW(
        path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return Result<std::string>::Err(Error(ErrorCode::PlatformFailure,
                                              "Cannot inspect relocation directory identity",
                                              ErrorSubsystem::Tooling));
    BY_HANDLE_FILE_INFORMATION information{};
    const bool read = GetFileInformationByHandle(handle, &information) != 0;
    CloseHandle(handle);
    if (!read || !(information.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (information.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        return Result<std::string>::Err(Error(ErrorCode::InvalidData,
                                              "Relocation requires an ordinary directory",
                                              ErrorSubsystem::Tooling));
    return Result<std::string>::Ok(std::to_string(information.dwVolumeSerialNumber) + ":" +
                                   std::to_string(information.nFileIndexHigh) + ":" +
                                   std::to_string(information.nFileIndexLow));
#else
    struct stat information{};
    if (lstat(path.c_str(), &information) != 0 || !S_ISDIR(information.st_mode))
        return Result<std::string>::Err(Error(ErrorCode::PlatformFailure,
                                              "Cannot inspect relocation directory identity",
                                              ErrorSubsystem::Tooling));
    return Result<std::string>::Ok(std::to_string(information.st_dev) + ":" +
                                   std::to_string(information.st_ino));
#endif
}

auto FindDirectoryWithIdentity(const std::filesystem::path& parent, const std::string& identity)
    -> Result<std::filesystem::path> {
    std::error_code ec;
    for (auto it = std::filesystem::directory_iterator(parent, ec);
         it != std::filesystem::directory_iterator(); it.increment(ec)) {
        if (ec)
            return Result<std::filesystem::path>::Err(Error(
                ErrorCode::PlatformFailure, "Cannot inspect relocation parent: " + ec.message(),
                ErrorSubsystem::Tooling));
        const bool isDirectory = it->is_directory(ec);
        if (ec)
            return Result<std::filesystem::path>::Err(
                Error(ErrorCode::PlatformFailure,
                      "Cannot inspect relocation entry: " + ec.message(), ErrorSubsystem::Tooling));
        if (!isDirectory)
            continue;
        auto found = DirectoryIdentity(it->path());
        if (found.IsOk() && found.Unwrap() == identity)
            return Result<std::filesystem::path>::Ok(it->path());
    }
    if (ec)
        return Result<std::filesystem::path>::Err(
            Error(ErrorCode::PlatformFailure, "Cannot inspect relocation parent: " + ec.message(),
                  ErrorSubsystem::Tooling));
    return Result<std::filesystem::path>::Err(
        Error(ErrorCode::FileNotFound, "Relocation directory is missing", ErrorSubsystem::Tooling));
}

auto ApplyFile(const std::filesystem::path& path, const std::vector<std::byte>* bytes)
    -> Result<void> {
    if (bytes) {
        return io::WriteBinaryFileAtomic(path, *bytes, "Asset transaction");
    }
    std::error_code ec;
    std::filesystem::remove(path, ec);
    if (ec) {
        return Result<void>::Err(Error(ErrorCode::PlatformFailure,
                                       "Cannot remove transaction file: " + ec.message(),
                                       ErrorSubsystem::Tooling));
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
        return Result<std::filesystem::path>::Err(Error(
            ErrorCode::InvalidPath, "Asset update targets transaction or repository control data",
            ErrorSubsystem::Tooling));
    }
    return ContainedPath(root, relative);
}

auto CollectJournalPathStrings(const Json& journal) -> Result<std::vector<std::string>> {
    if (!journal.is_object())
        return Result<std::vector<std::string>>::Err(
            Error(ErrorCode::InvalidData, "Asset transaction journal schema is invalid",
                  ErrorSubsystem::Tooling));
    std::vector<std::string> locators;
    const auto takeString = [&](const Json& value) -> Result<void> {
        if (!value.is_string())
            return Result<void>::Err(Error(ErrorCode::InvalidData,
                                           "Asset transaction journal path is invalid",
                                           ErrorSubsystem::Tooling));
        locators.push_back(value.get<std::string>());
        return Result<void>::Ok();
    };
    if (journal.contains("files")) {
        if (!journal.at("files").is_array())
            return Result<std::vector<std::string>>::Err(
                Error(ErrorCode::InvalidData, "Asset transaction journal schema is invalid",
                      ErrorSubsystem::Tooling));
        for (const auto& file : journal.at("files")) {
            if (!file.is_object() || !file.contains("path"))
                return Result<std::vector<std::string>>::Err(
                    Error(ErrorCode::InvalidData, "Asset transaction journal schema is invalid",
                          ErrorSubsystem::Tooling));
            DUCT_TRY(takeString(file.at("path")));
            if (file.contains("previousPathSpelling"))
                DUCT_TRY(takeString(file.at("previousPathSpelling")));
        }
    }
    for (const char* key : {"directories", "newDirectories"}) {
        if (!journal.contains(key))
            continue;
        if (!journal.at(key).is_array())
            return Result<std::vector<std::string>>::Err(
                Error(ErrorCode::InvalidData, "Asset transaction journal schema is invalid",
                      ErrorSubsystem::Tooling));
        for (const auto& item : journal.at(key))
            DUCT_TRY(takeString(item));
    }
    if (journal.contains("relocation")) {
        const auto& move = journal.at("relocation");
        if (!move.is_object())
            return Result<std::vector<std::string>>::Err(
                Error(ErrorCode::InvalidData, "Asset transaction journal schema is invalid",
                      ErrorSubsystem::Tooling));
        for (const char* key : {"source", "destination", "intermediate"}) {
            if (!move.contains(key))
                continue;
            DUCT_TRY(takeString(move.at(key)));
        }
    }
    return Result<std::vector<std::string>>::Ok(std::move(locators));
}
} // namespace

struct ReadSession::Impl {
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

ReadSession::ReadSession(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ReadSession::~ReadSession() = default;

auto ReadSession::Begin(const std::filesystem::path& root) -> Result<std::unique_ptr<ReadSession>> {
    auto impl = std::make_unique<Impl>();
    DUCT_TRY_ASSIGN(impl->lockPath, ContainedPath(root, ".duct/assets.lock"));
    std::error_code ec;
    impl->lockAbsent = !std::filesystem::exists(impl->lockPath, ec);
    if (ec)
        return Result<std::unique_ptr<ReadSession>>::Err(
            Error(ErrorCode::PlatformFailure, "Cannot inspect asset query lock: " + ec.message(),
                  ErrorSubsystem::Tooling));
    if (!impl->lockAbsent) {
#if defined(_WIN32)
        impl->lock = CreateFileW(impl->lockPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (impl->lock == INVALID_HANDLE_VALUE) {
            return Result<std::unique_ptr<ReadSession>>::Err(
                Error(ErrorCode::PlatformFailure,
                      "Asset writer is active or query lock is inaccessible; refresh when idle",
                      ErrorSubsystem::Tooling));
        }
#else
        impl->lock = open(impl->lockPath.c_str(), O_RDONLY | O_CLOEXEC);
        if (impl->lock < 0 || flock(impl->lock, LOCK_SH | LOCK_NB) != 0) {
            return Result<std::unique_ptr<ReadSession>>::Err(
                Error(ErrorCode::PlatformFailure,
                      "Asset writer is active or query lock is inaccessible; refresh when idle",
                      ErrorSubsystem::Tooling));
        }
#endif
    }
    DUCT_TRY_ASSIGN(auto journal, ContainedPath(root, std::filesystem::path(kJournalName)));
    const bool recoveryRequired = std::filesystem::exists(journal, ec);
    if (ec || recoveryRequired) {
        return Result<std::unique_ptr<ReadSession>>::Err(Error(
            ErrorCode::InvalidState, "Project asset transaction requires recovery before querying",
            ErrorSubsystem::Tooling));
    }
    return Result<std::unique_ptr<ReadSession>>::Ok(
        std::unique_ptr<ReadSession>(new ReadSession(std::move(impl))));
}

auto ReadSession::ValidatePublication() const -> Result<void> {
    if (!impl_->lockAbsent)
        return Result<void>::Ok();
    std::error_code ec;
    const bool writerAppeared = std::filesystem::exists(impl_->lockPath, ec);
    if (ec || writerAppeared)
        return Result<void>::Err(
            Error(ErrorCode::InvalidState,
                  "Asset writer appeared during query; refresh to read a consistent catalog",
                  ErrorSubsystem::Tooling));
    return Result<void>::Ok();
}

struct WriteSession::Impl {
    std::filesystem::path root;
    std::filesystem::path staging;
#if defined(_WIN32)
    HANDLE lock = INVALID_HANDLE_VALUE;
#else
    int lock = -1;
#endif
    bool committed = false;
    std::uint64_t maxFileBytes = kMaxFileBytes;
    std::uint64_t maxTransactionBytes = 0;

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
                (journal.at("schemaVersion") != 1 && journal.at("schemaVersion") != 2 &&
                 journal.at("schemaVersion") != 3 && journal.at("schemaVersion") != 4) ||
                !journal.at("operation").is_string() || !journal.at("committed").is_boolean() ||
                !journal.at("files").is_array() || journal.at("files").size() > kMaxUpdateCount ||
                !journal.at("directories").is_array() ||
                journal.at("directories").size() > kMaxUpdateCount) {
                return Result<void>::Err(Error(ErrorCode::InvalidData,
                                               "Asset transaction journal schema is invalid",
                                               ErrorSubsystem::Tooling));
            }
            const auto operation = journal.at("operation").get<std::string>();
            auto id = core::ParseGuid(operation);
            if (id.IsErr() || core::FormatGuid(id.Unwrap()) != operation) {
                return Result<void>::Err(Error(ErrorCode::InvalidData,
                                               "Asset transaction journal operation id is invalid",
                                               ErrorSubsystem::Tooling));
            }
            DUCT_TRY_ASSIGN(
                auto archive,
                ContainedPath(root, std::filesystem::path(".duct/transactions") / operation));
            struct RecoveryFile {
                std::filesystem::path target;
                std::filesystem::path backup;
                FileState before;
                bool restore = false;
            };
            std::vector<RecoveryFile> recovery;
            std::vector<std::filesystem::path> directories;
            std::set<std::filesystem::path, ProjectPathLess> unique;
            std::set<std::filesystem::path, ProjectPathLess> requestedDirectories;
            if (journal.at("schemaVersion").get<int>() >= 2) {
                const auto& requested = journal.at("newDirectories");
                if (!requested.is_array() || requested.size() > kMaxUpdateCount)
                    return Result<void>::Err(Error(ErrorCode::InvalidData,
                                                   "Invalid directory creation journal",
                                                   ErrorSubsystem::Tooling));
                for (const auto& value : requested) {
                    DUCT_TRY_ASSIGN(auto relative, io::PathFromUtf8(value.get<std::string>()));
                    DUCT_TRY_ASSIGN(auto path, ValidateTarget(root, relative));
                    if (!requestedDirectories.insert(path).second)
                        return Result<void>::Err(Error(ErrorCode::InvalidData,
                                                       "Duplicate directory creation target",
                                                       ErrorSubsystem::Tooling));
                }
            }
            std::optional<DirectoryRelocation> relocation;
            std::optional<std::filesystem::path> relocationIntermediate;
            bool directoryMoved = false;
            bool directoryAtIntermediate = false;
            bool caseOnlyRelocation = false;
            if (journal.contains("relocation")) {
                const auto& move = journal.at("relocation");
                DUCT_TRY_ASSIGN(auto source,
                                io::PathFromUtf8(move.at("source").get<std::string>()));
                DUCT_TRY_ASSIGN(auto destination,
                                io::PathFromUtf8(move.at("destination").get<std::string>()));
                DUCT_TRY_ASSIGN(auto from, ValidateTarget(root, source));
                DUCT_TRY_ASSIGN(auto to, ValidateTarget(root, destination));
                if (from.parent_path() != to.parent_path())
                    return Result<void>::Err(Error(ErrorCode::InvalidData,
                                                   "Invalid directory relocation journal",
                                                   ErrorSubsystem::Tooling));
                caseOnlyRelocation = EquivalentPaths(from, to) && !SameFilename(from, to);
                if (EquivalentPaths(from, to) && SameFilename(from, to))
                    return Result<void>::Err(Error(ErrorCode::InvalidData,
                                                   "Invalid directory relocation journal",
                                                   ErrorSubsystem::Tooling));
                if (move.contains("intermediate")) {
                    DUCT_TRY_ASSIGN(auto intermediateRelative,
                                    io::PathFromUtf8(move.at("intermediate").get<std::string>()));
                    DUCT_TRY_ASSIGN(auto intermediate, ValidateTarget(root, intermediateRelative));
                    if (!caseOnlyRelocation || intermediate.parent_path() != from.parent_path() ||
                        SameFilename(intermediate, from) || SameFilename(intermediate, to) ||
                        EquivalentPaths(intermediate, from) || EquivalentPaths(intermediate, to))
                        return Result<void>::Err(Error(ErrorCode::InvalidData,
                                                       "Invalid case-only recovery target",
                                                       ErrorSubsystem::Tooling));
                    relocationIntermediate = std::move(intermediate);
                } else if (caseOnlyRelocation) {
                    return Result<void>::Err(Error(ErrorCode::InvalidData,
                                                   "Invalid case-only recovery target",
                                                   ErrorSubsystem::Tooling));
                }
                const auto identity = move.at("identity").get<std::string>();
                DUCT_TRY_ASSIGN(auto live, FindDirectoryWithIdentity(from.parent_path(), identity));
                if (SameFilename(live, to))
                    directoryMoved = true;
                else if (relocationIntermediate && SameFilename(live, *relocationIntermediate))
                    directoryAtIntermediate = true;
                else if (!SameFilename(live, from))
                    return Result<void>::Err(Error(ErrorCode::InvalidState,
                                                   "Directory recovery identity conflicts",
                                                   ErrorSubsystem::Tooling));
                relocation = DirectoryRelocation{source, destination};
                if (directoryMoved && !journal.at("committed").get<bool>() && !caseOnlyRelocation) {
                    std::error_code ec;
                    const bool sourceExists = std::filesystem::exists(from, ec);
                    if (sourceExists || ec)
                        return Result<void>::Err(Error(ErrorCode::InvalidState,
                                                       "Directory recovery source conflicts",
                                                       ErrorSubsystem::Tooling));
                }
            }
            // Validate the entire recovery set before restoring any file.
            for (std::size_t index = 0; index < journal.at("files").size(); ++index) {
                const auto& entry = journal.at("files")[index];
                DUCT_TRY_ASSIGN(auto relative,
                                io::PathFromUtf8(entry.at("path").get<std::string>()));
                DUCT_TRY_ASSIGN(auto target, ValidateTarget(root, relative));
                if (relocation && !directoryMoved) {
                    const auto child = target.lexically_relative(root / relocation->destination);
                    if (!child.empty() && !child.is_absolute() && *child.begin() != "..") {
                        const auto origin = directoryAtIntermediate && relocationIntermediate
                                                ? *relocationIntermediate
                                                : root / relocation->source;
                        target = origin / child;
                    }
                }
                auto recoveryTarget = target;
                if (entry.contains("previousPathSpelling")) {
                    DUCT_TRY_ASSIGN(
                        auto previous,
                        io::PathFromUtf8(entry.at("previousPathSpelling").get<std::string>()));
                    DUCT_TRY_ASSIGN(recoveryTarget, ValidateTarget(root, previous));
                    if (recoveryTarget.parent_path() != target.parent_path() ||
                        ProjectPathLess{}(recoveryTarget, target) ||
                        ProjectPathLess{}(target, recoveryTarget))
                        return Result<void>::Err(Error(ErrorCode::InvalidData,
                                                       "Invalid case-only recovery target",
                                                       ErrorSubsystem::Tooling));
                }
                if (!unique.insert(target).second)
                    return Result<void>::Err(Error(ErrorCode::InvalidData,
                                                   "Duplicate journal target",
                                                   ErrorSubsystem::Tooling));
                if (journal.at("committed").get<bool>())
                    continue;
                DUCT_TRY_ASSIGN(auto beforePath,
                                ContainedPath(archive, std::filesystem::path("before") /
                                                           std::to_string(index)));
                const bool sized = journal.at("schemaVersion") == 4;
                if (sized && (!entry.at("beforeSize").is_number_unsigned() ||
                              !entry.at("afterSize").is_number_unsigned()))
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Asset transaction journal file sizes are invalid",
                                             ErrorSubsystem::Tooling);
                const auto beforeSize =
                    sized ? entry.at("beforeSize").get<std::uint64_t>() : kMaxFileBytes;
                const auto afterSize =
                    sized ? entry.at("afterSize").get<std::uint64_t>() : kMaxFileBytes;
                DUCT_TRY_ASSIGN(auto before, ReadFileState(beforePath, beforeSize));
                if (before.hash != entry.at("beforeHash").get<std::string>() ||
                    (sized && before.size != beforeSize)) {
                    return Result<void>::Err(Error(ErrorCode::InvalidState,
                                                   "Asset recovery backup is missing or corrupted",
                                                   ErrorSubsystem::Tooling));
                }
                DUCT_TRY_ASSIGN(auto live, ReadFileState(target, std::max(beforeSize, afterSize)));
                const auto& liveHash = live.hash;
                if (liveHash != entry.at("beforeHash").get<std::string>() &&
                    liveHash != entry.at("afterHash").get<std::string>()) {
                    return Result<void>::Err(Error(
                        ErrorCode::InvalidState,
                        "Asset recovery conflicts with an external file change: " + target.string(),
                        ErrorSubsystem::Tooling));
                }
                const bool restore =
                    liveHash != before.hash || entry.contains("previousPathSpelling");
                recovery.push_back(
                    {std::move(recoveryTarget), std::move(beforePath), std::move(before), restore});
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
                    return Result<void>::Err(Error(ErrorCode::InvalidData,
                                                   "Invalid asset recovery directory",
                                                   ErrorSubsystem::Tooling));
                }
                directories.push_back(std::move(path));
            }
            for (const auto& requested : requestedDirectories)
                if (std::ranges::find(directories, requested) == directories.end())
                    return Result<void>::Err(Error(ErrorCode::InvalidData,
                                                   "Missing directory creation recovery record",
                                                   ErrorSubsystem::Tooling));
            std::ranges::sort(directories, ProjectPathLess{});
            if (std::adjacent_find(directories.begin(), directories.end(),
                                   [](const auto& a, const auto& b) {
                                       return !ProjectPathLess{}(a, b) && !ProjectPathLess{}(b, a);
                                   }) != directories.end())
                return Result<void>::Err(Error(ErrorCode::InvalidData,
                                               "Duplicate asset recovery directory",
                                               ErrorSubsystem::Tooling));
            if (journal.at("committed").get<bool>()) {
                if (directoryAtIntermediate && relocation && relocationIntermediate)
                    DUCT_TRY(io::RenameDirectoryNoReplace(*relocationIntermediate,
                                                          root / relocation->destination));
            } else {
                for (auto it = recovery.rbegin(); it != recovery.rend(); ++it) {
                    if (!it->restore)
                        continue;
                    if (it->before.hash.empty())
                        DUCT_TRY(ApplyFile(it->target, nullptr));
                    else
                        DUCT_TRY(CopyVerifiedFile(it->backup, it->target, it->before));
                }
                if (relocation && directoryMoved && caseOnlyRelocation && relocationIntermediate) {
                    DUCT_TRY(io::RenameDirectoryNoReplace(root / relocation->destination,
                                                          *relocationIntermediate));
                    DUCT_TRY(io::RenameDirectoryNoReplace(*relocationIntermediate,
                                                          root / relocation->source));
                } else if (relocation && directoryAtIntermediate && relocationIntermediate) {
                    DUCT_TRY(io::RenameDirectoryNoReplace(*relocationIntermediate,
                                                          root / relocation->source));
                } else if (relocation && directoryMoved) {
                    DUCT_TRY(io::RenameDirectoryNoReplace(root / relocation->destination,
                                                          root / relocation->source));
                }
                for (auto it = directories.rbegin(); it != directories.rend(); ++it) {
                    std::error_code ec;
                    std::filesystem::remove(*it, ec);
                    if (ec)
                        return Result<void>::Err(
                            Error(ErrorCode::PlatformFailure,
                                  "Asset recovery directory conflict: " + ec.message(),
                                  ErrorSubsystem::Tooling));
                }
            }
            std::error_code ec;
            // The journal is retired before its validated, operation-owned archive.
            std::filesystem::remove(journalPath, ec);
            if (ec)
                return Result<void>::Err(
                    Error(ErrorCode::PlatformFailure,
                          "Cannot retire asset transaction journal: " + ec.message(),
                          ErrorSubsystem::Tooling));
            std::filesystem::remove_all(archive, ec);
            if (ec)
                return Result<void>::Err(
                    Error(ErrorCode::PlatformFailure,
                          "Cannot clean asset transaction archive: " + ec.message(),
                          ErrorSubsystem::Tooling));
            return Result<void>::Ok();
        } catch (const Json::exception& error) {
            return Result<void>::Err(
                Error(ErrorCode::InvalidData,
                      "Invalid asset transaction journal: " + std::string(error.what()),
                      ErrorSubsystem::Tooling));
        }
    }
};

WriteSession::WriteSession(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
WriteSession::~WriteSession() = default;
auto WriteSession::StagingRoot() const noexcept -> const std::filesystem::path& {
    return impl_->staging;
}

auto WriteSession::CaptureBeforeHash(const std::filesystem::path& relativePath) const
    -> Result<std::string> {
    DUCT_TRY_ASSIGN(auto target, ValidateTarget(impl_->root, relativePath));
    DUCT_TRY_ASSIGN(auto state, ReadFileState(target, impl_->maxFileBytes));
    return Result<std::string>::Ok(std::move(state.hash));
}

auto WriteSession::Begin(const std::filesystem::path& projectRoot, std::uint64_t maxFileBytes,
                         std::uint64_t maxTransactionBytes)
    -> Result<std::unique_ptr<WriteSession>> {
    auto impl = std::make_unique<Impl>();
    impl->maxFileBytes = maxFileBytes;
    impl->maxTransactionBytes = maxTransactionBytes;
    std::error_code ec;
    impl->root = std::filesystem::canonical(projectRoot, ec);
    if (ec)
        return Result<std::unique_ptr<WriteSession>>::Err(
            Error(ErrorCode::PlatformFailure, "Project root is unavailable: " + ec.message(),
                  ErrorSubsystem::Tooling));
    DUCT_TRY_ASSIGN(auto control, ContainedPath(impl->root, ".duct"));
    std::filesystem::create_directories(control, ec);
    if (ec)
        return Result<std::unique_ptr<WriteSession>>::Err(
            Error(ErrorCode::PlatformFailure,
                  "Cannot create project asset control directory: " + ec.message(),
                  ErrorSubsystem::Tooling));
    DUCT_TRY_ASSIGN(auto lockPath, ContainedPath(impl->root, ".duct/assets.lock"));
#if defined(_WIN32)
    impl->lock = CreateFileW(lockPath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                             OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (impl->lock == INVALID_HANDLE_VALUE) {
        return Result<std::unique_ptr<WriteSession>>::Err(Error(
            ErrorCode::PlatformFailure, "Project asset writer is busy or its lock cannot be opened",
            ErrorSubsystem::Tooling));
    }
#else
    impl->lock = open(lockPath.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (impl->lock < 0 || flock(impl->lock, LOCK_EX | LOCK_NB) != 0) {
        return Result<std::unique_ptr<WriteSession>>::Err(Error(
            ErrorCode::PlatformFailure, "Project asset writer is busy or its lock cannot be opened",
            ErrorSubsystem::Tooling));
    }
#endif
    DUCT_TRY(impl->Recover());
    const auto operation = core::FormatGuid(core::GenerateGuidV4());
    DUCT_TRY_ASSIGN(
        impl->staging,
        ContainedPath(impl->root, std::filesystem::path(".duct/transactions") / operation));
    if (!std::filesystem::create_directories(impl->staging, ec) || ec) {
        return Result<std::unique_ptr<WriteSession>>::Err(
            Error(ErrorCode::PlatformFailure, "Cannot create unique asset staging directory",
                  ErrorSubsystem::Tooling));
    }
    return Result<std::unique_ptr<WriteSession>>::Ok(
        std::unique_ptr<WriteSession>(new WriteSession(std::move(impl))));
}

auto WriteSession::BeginExclusiveLock(const std::filesystem::path& projectRoot)
    -> Result<std::unique_ptr<WriteSession>> {
    auto impl = std::make_unique<Impl>();
    std::error_code ec;
    impl->root = std::filesystem::canonical(projectRoot, ec);
    if (ec)
        return Result<std::unique_ptr<WriteSession>>::Err(
            Error(ErrorCode::PlatformFailure, "Project root is unavailable: " + ec.message(),
                  ErrorSubsystem::Tooling));
    DUCT_TRY_ASSIGN(auto control, ContainedPath(impl->root, ".duct"));
    std::filesystem::create_directories(control, ec);
    if (ec)
        return Result<std::unique_ptr<WriteSession>>::Err(
            Error(ErrorCode::PlatformFailure,
                  "Cannot create project asset control directory: " + ec.message(),
                  ErrorSubsystem::Tooling));
    DUCT_TRY_ASSIGN(auto lockPath, ContainedPath(impl->root, ".duct/assets.lock"));
#if defined(_WIN32)
    impl->lock = CreateFileW(lockPath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                             OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (impl->lock == INVALID_HANDLE_VALUE) {
        return Result<std::unique_ptr<WriteSession>>::Err(Error(
            ErrorCode::PlatformFailure, "Project asset writer is busy or its lock cannot be opened",
            ErrorSubsystem::Tooling));
    }
#else
    impl->lock = open(lockPath.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (impl->lock < 0 || flock(impl->lock, LOCK_EX | LOCK_NB) != 0) {
        return Result<std::unique_ptr<WriteSession>>::Err(Error(
            ErrorCode::PlatformFailure, "Project asset writer is busy or its lock cannot be opened",
            ErrorSubsystem::Tooling));
    }
#endif
    return Result<std::unique_ptr<WriteSession>>::Ok(
        std::unique_ptr<WriteSession>(new WriteSession(std::move(impl))));
}

auto WriteSession::Commit(std::span<const FileUpdate> updates, const std::atomic_bool& cancelled,
                          std::span<const std::filesystem::path> newDirectories,
                          std::optional<DirectoryRelocation> relocation,
                          const std::function<void(CommitStage, std::size_t)>& observe)
    -> Result<CommitOutcome> {
    if (impl_->committed || (updates.empty() && newDirectories.empty() && !relocation) ||
        updates.size() + newDirectories.size() > kMaxUpdateCount) {
        return Result<CommitOutcome>::Err(
            Error(ErrorCode::InvalidState,
                  "Asset commit requires a nonempty, bounded, unpublished write set",
                  ErrorSubsystem::Tooling));
    }
    Json journal{{"schemaVersion", 4},           {"operation", impl_->staging.filename().string()},
                 {"committed", false},           {"files", Json::array()},
                 {"directories", Json::array()}, {"newDirectories", Json::array()}};
    std::optional<std::filesystem::path> relocationIntermediate;
    if (relocation) {
        DUCT_TRY_ASSIGN(auto name, io::PathToUtf8(relocation->destination.filename()));
        DUCT_TRY(ValidateContentName(name));
        DUCT_TRY_ASSIGN(auto source, ValidateTarget(impl_->root, relocation->source));
        DUCT_TRY_ASSIGN(auto destination, ValidateTarget(impl_->root, relocation->destination));
        const bool caseOnly =
            EquivalentPaths(source, destination) && !SameFilename(source, destination);
        if (source.parent_path() != destination.parent_path() || !newDirectories.empty() ||
            (EquivalentPaths(source, destination) && SameFilename(source, destination)))
            return Result<CommitOutcome>::Err(Error(
                ErrorCode::InvalidData, "Invalid directory relocation", ErrorSubsystem::Tooling));
        std::error_code ec;
        if (caseOnly) {
            const auto intermediateRelative = relocation->destination.parent_path() /
                                              ("rename-" + impl_->staging.filename().string());
            DUCT_TRY_ASSIGN(auto intermediateName, io::PathToUtf8(intermediateRelative.filename()));
            DUCT_TRY(ValidateContentName(intermediateName));
            DUCT_TRY_ASSIGN(auto intermediate, ValidateTarget(impl_->root, intermediateRelative));
            const bool intermediateExists = std::filesystem::exists(intermediate, ec);
            if (ec || intermediateExists)
                return Result<CommitOutcome>::Err(Error(ErrorCode::AlreadyExists,
                                                        "Directory destination conflicts",
                                                        ErrorSubsystem::Tooling));
            DUCT_TRY_ASSIGN(auto from, io::PathToGenericUtf8(relocation->source));
            DUCT_TRY_ASSIGN(auto to, io::PathToGenericUtf8(relocation->destination));
            DUCT_TRY_ASSIGN(auto intermediateText, io::PathToGenericUtf8(intermediateRelative));
            DUCT_TRY_ASSIGN(auto identity, DirectoryIdentity(source));
            journal["relocation"] = {{"source", from},
                                     {"destination", to},
                                     {"identity", identity},
                                     {"intermediate", intermediateText}};
            relocationIntermediate = std::move(intermediate);
        } else {
            const bool exists = std::filesystem::exists(destination, ec);
            if (exists || ec)
                return Result<CommitOutcome>::Err(Error(ErrorCode::AlreadyExists,
                                                        "Directory destination conflicts",
                                                        ErrorSubsystem::Tooling));
            DUCT_TRY_ASSIGN(auto identity, DirectoryIdentity(source));
            DUCT_TRY_ASSIGN(auto from, io::PathToGenericUtf8(relocation->source));
            DUCT_TRY_ASSIGN(auto to, io::PathToGenericUtf8(relocation->destination));
            journal["relocation"] = {{"source", from}, {"destination", to}, {"identity", identity}};
        }
    }
    const auto preparationPath = [&](const std::filesystem::path& target) {
        if (relocation) {
            const auto child = target.lexically_relative(impl_->root / relocation->destination);
            if (!child.empty() && !child.is_absolute() && *child.begin() != "..")
                return impl_->root / relocation->source / child;
        }
        return target;
    };
    std::set<std::filesystem::path, ProjectPathLess> unique;
    std::set<std::filesystem::path, ProjectPathLess> directories;
    std::vector<std::filesystem::path> targets;
    std::uint64_t totalBytes = 0;
    const auto maximum = std::numeric_limits<std::uint64_t>::max();
    const auto totalLimit =
        impl_->maxTransactionBytes != 0
            ? impl_->maxTransactionBytes
            : (impl_->maxFileBytes > maximum / 4 ? maximum : 4 * impl_->maxFileBytes);
    std::map<const std::vector<std::byte>*, std::string> payloadHashes;
    for (const auto& relative : newDirectories) {
        for (const auto& component : relative) {
            DUCT_TRY_ASSIGN(auto name, io::PathToUtf8(component));
            DUCT_TRY(ValidateContentName(name));
        }
        DUCT_TRY_ASSIGN(auto target, ValidateTarget(impl_->root, relative));
        std::error_code ec;
        const bool exists = std::filesystem::exists(target, ec);
        if (ec)
            return Result<CommitOutcome>::Err(
                Error(ErrorCode::PlatformFailure,
                      "Directory creation target exists, is duplicated, or cannot be inspected",
                      ErrorSubsystem::Tooling));
        if (exists)
            return Result<CommitOutcome>::Err(
                Error(ErrorCode::AlreadyExists,
                      "Directory creation target exists, is duplicated, or cannot be inspected",
                      ErrorSubsystem::Tooling));
        if (!unique.insert(target).second)
            return Result<CommitOutcome>::Err(
                Error(ErrorCode::InvalidData,
                      "Directory creation target exists, is duplicated, or cannot be inspected",
                      ErrorSubsystem::Tooling));
        DUCT_TRY_ASSIGN(auto text, io::PathToGenericUtf8(relative));
        journal["newDirectories"].push_back(text);
        for (auto parent = relative; !parent.empty(); parent = parent.parent_path()) {
            const bool parentExists =
                std::filesystem::exists(preparationPath(impl_->root / parent), ec);
            if (ec)
                return Result<CommitOutcome>::Err(
                    Error(ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::Tooling));
            if (parentExists)
                break;
            directories.insert(parent);
        }
    }
    for (std::size_t index = 0; index < updates.size(); ++index) {
        if (cancelled.load())
            return Result<CommitOutcome>::Err(ErrorCode::OperationCancelled,
                                              "Asset operation cancelled before publication",
                                              ErrorSubsystem::Tooling);
        const auto& update = updates[index];
        DUCT_TRY_ASSIGN(auto target, ValidateTarget(impl_->root, update.relativePath));
        if (!unique.insert(target).second)
            return Result<CommitOutcome>::Err(Error(
                ErrorCode::InvalidData, "Duplicate asset write target", ErrorSubsystem::Tooling));
        const auto afterSize = update.staged  ? update.staged->size
                               : update.bytes ? update.bytes->size()
                                              : 0;
        if (afterSize > impl_->maxFileBytes)
            return Result<CommitOutcome>::Err(Error(ErrorCode::InvalidData,
                                                    "Asset update exceeds file byte limit",
                                                    ErrorSubsystem::Tooling));
        const auto remaining = totalLimit - totalBytes;
        if (afterSize > remaining)
            return Result<CommitOutcome>::Err(Error(ErrorCode::InvalidData,
                                                    "Asset preparation byte budget exceeded",
                                                    ErrorSubsystem::Tooling));
        DUCT_TRY_ASSIGN(auto before, ReadFileState(preparationPath(target),
                                                   std::min<std::uint64_t>(impl_->maxFileBytes,
                                                                           remaining - afterSize)));
        if (before.hash != update.expectedBeforeHash)
            return Result<CommitOutcome>::Err(Error(ErrorCode::InvalidState,
                                                    "Asset write precondition conflicts",
                                                    ErrorSubsystem::Tooling));
        std::string afterHash;
        if (update.staged) {
            DUCT_TRY_ASSIGN(auto stage,
                            ContainedPath(impl_->staging,
                                          update.staged->path.lexically_relative(impl_->staging)));
            std::error_code ec;
            const bool valid =
                std::filesystem::is_regular_file(std::filesystem::symlink_status(stage, ec));
            if (update.bytes || !valid || ec || stage != update.staged->path ||
                std::filesystem::file_size(stage, ec) != afterSize || ec)
                return Result<CommitOutcome>::Err(ErrorCode::InvalidData,
                                                  "Asset write references invalid staged content",
                                                  ErrorSubsystem::Tooling);
            afterHash = core::FormatSha256Hex(update.staged->digest);
        } else if (update.bytes) {
            auto [found, inserted] = payloadHashes.try_emplace(update.bytes.get());
            if (inserted)
                found->second = core::FormatSha256Hex(core::Sha256(*update.bytes));
            afterHash = found->second;
        }
        if (update.previousPathSpelling) {
            DUCT_TRY_ASSIGN(auto previous,
                            ValidateTarget(impl_->root, *update.previousPathSpelling));
            if (before.hash.empty() || !update.WritesFile() ||
                previous.parent_path() != target.parent_path() ||
                ProjectPathLess{}(previous, target) || ProjectPathLess{}(target, previous))
                return Result<CommitOutcome>::Err(Error(ErrorCode::InvalidData,
                                                        "Invalid case-only file update",
                                                        ErrorSubsystem::Tooling));
        }
        totalBytes += before.size + afterSize;
        if (!before.hash.empty())
            DUCT_TRY(CopyVerifiedFile(preparationPath(target),
                                      impl_->staging / "before" / std::to_string(index), before));
        DUCT_TRY_ASSIGN(auto relative, io::PathToGenericUtf8(update.relativePath));
        journal["files"].push_back({{"path", relative},
                                    {"beforeHash", before.hash},
                                    {"afterHash", afterHash},
                                    {"beforeSize", before.size},
                                    {"afterSize", afterSize}});
        if (update.previousPathSpelling) {
            DUCT_TRY_ASSIGN(auto previous, io::PathToGenericUtf8(*update.previousPathSpelling));
            journal["files"].back()["previousPathSpelling"] = previous;
        }
        if (update.WritesFile()) {
            auto parent = update.relativePath.parent_path();
            while (!parent.empty()) {
                std::error_code ec;
                const bool exists =
                    std::filesystem::exists(preparationPath(impl_->root / parent), ec);
                if (ec)
                    return Result<CommitOutcome>::Err(
                        Error(ErrorCode::PlatformFailure,
                              "Cannot inspect asset destination directory: " + ec.message(),
                              ErrorSubsystem::Tooling));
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
        return Result<CommitOutcome>::Err(ErrorCode::OperationCancelled,
                                          "Asset operation cancelled before publication",
                                          ErrorSubsystem::Tooling);
    for (std::size_t index = 0; index < targets.size(); ++index) {
        DUCT_TRY_ASSIGN(auto current,
                        ReadFileState(preparationPath(targets[index]), impl_->maxFileBytes));
        if (current.hash != journal["files"][index]["beforeHash"].get<std::string>())
            return Result<CommitOutcome>::Err(
                Error(ErrorCode::InvalidState,
                      "Asset destination changed during preparation: " + targets[index].string(),
                      ErrorSubsystem::Tooling));
    }
    const auto journalPath = impl_->root / std::filesystem::path(kJournalName);
    const auto journalText = journal.dump();
    if (journalText.size() > kMaxJournalBytes || directories.size() > kMaxUpdateCount) {
        return Result<CommitOutcome>::Err(Error(ErrorCode::InvalidData,
                                                "Asset transaction journal exceeds its size limit",
                                                ErrorSubsystem::Tooling));
    }
    DUCT_TRY(io::WriteTextFileAtomic(journalPath, journalText, "Prepare asset journal"));
    if (observe)
        observe(CommitStage::JournalPrepared, 0);
    for (const auto& directory : directories) {
        std::error_code ec;
        std::filesystem::create_directory(impl_->root / directory, ec);
        if (ec) {
            auto failure =
                Error(ErrorCode::PlatformFailure, "Cannot create asset directory: " + ec.message(),
                      ErrorSubsystem::Tooling);
            auto restored = impl_->Recover();
            if (restored.IsErr())
                failure = std::move(failure).WithRelated(std::move(restored).TakeError());
            return Result<CommitOutcome>::Err(std::move(failure));
        }
    }
    if (relocation) {
        DUCT_TRY_ASSIGN(auto identity, DirectoryIdentity(impl_->root / relocation->source));
        if (identity != journal["relocation"]["identity"].get<std::string>())
            return Result<CommitOutcome>::Err(Error(ErrorCode::InvalidState,
                                                    "Directory changed before relocation",
                                                    ErrorSubsystem::Tooling));
        auto relocated = Result<void>::Ok();
        if (relocationIntermediate) {
            relocated = io::RenameDirectoryNoReplace(impl_->root / relocation->source,
                                                     *relocationIntermediate);
            if (relocated.IsOk())
                relocated = io::RenameDirectoryNoReplace(*relocationIntermediate,
                                                         impl_->root / relocation->destination);
        } else {
            relocated = io::RenameDirectoryNoReplace(impl_->root / relocation->source,
                                                     impl_->root / relocation->destination);
        }
        if (relocated.IsErr()) {
            auto failure = std::move(relocated).TakeError();
            auto restored = impl_->Recover();
            if (restored.IsErr())
                failure = std::move(failure).WithRelated(std::move(restored).TakeError());
            return Result<CommitOutcome>::Err(std::move(failure));
        }
        if (observe)
            observe(CommitStage::DirectoryRelocated, 0);
    }
    for (std::size_t index = 0; index < updates.size(); ++index) {
        DUCT_TRY_ASSIGN(auto current, ReadFileState(targets[index], impl_->maxFileBytes));
        if (current.hash != updates[index].expectedBeforeHash)
            return Result<CommitOutcome>::Err(Error(
                ErrorCode::InvalidState, "Asset changed during publication; recovery required",
                ErrorSubsystem::Tooling));
        const auto& update = updates[index];
        auto applied = [&]() -> Result<void> {
            if (!update.staged)
                return ApplyFile(targets[index], update.bytes.get());
            if (!current.hash.empty())
                return CopyVerifiedFile(
                    update.staged->path, targets[index],
                    {update.staged->size, core::FormatSha256Hex(update.staged->digest)});
            // The flushed snapshot stays in this operation's staging tree until cleanup.
            // Publish its inode without re-reading the payload or replacing a new arrival.
            std::error_code ec;
            std::filesystem::create_hard_link(update.staged->path, targets[index], ec);
            if (ec)
                return Result<void>::Err(ErrorCode::PlatformFailure,
                                         "Cannot publish staged asset: " + targets[index].string() +
                                             ": " + ec.message(),
                                         ErrorSubsystem::Tooling);
            return Result<void>::Ok();
        }();
        if (applied.IsErr()) {
            auto failure = std::move(applied).TakeError();
            auto restored = impl_->Recover();
            if (restored.IsErr())
                failure = std::move(failure).WithRelated(std::move(restored).TakeError());
            return Result<CommitOutcome>::Err(std::move(failure));
        }
        if (observe)
            observe(CommitStage::FilePublished, index);
    }
    journal["committed"] = true;
    auto marked = io::WriteTextFileAtomic(journalPath, journal.dump(), "Commit asset journal");
    if (marked.IsErr()) {
        auto failure = std::move(marked).TakeError();
        auto restored = impl_->Recover();
        if (restored.IsErr())
            failure = std::move(failure).WithRelated(std::move(restored).TakeError());
        return Result<CommitOutcome>::Err(std::move(failure));
    }
    impl_->committed = true;
    if (observe)
        observe(CommitStage::CommitMarked, 0);
    CommitOutcome outcome;
    auto cleaned = impl_->Recover();
    if (cleaned.IsErr())
        outcome.cleanupDiagnostic = std::string(cleaned.GetError().Message());
    return Result<CommitOutcome>::Ok(std::move(outcome));
}

auto CollectUncommittedTransactionLocators(const std::filesystem::path& projectRoot)
    -> Result<std::optional<std::vector<std::string>>> {
    std::error_code ec;
    const auto root = std::filesystem::canonical(projectRoot, ec);
    if (ec)
        return Result<std::optional<std::vector<std::string>>>::Err(Error(
            ErrorCode::PlatformFailure, "Cannot inspect project for an uncommitted transaction",
            ErrorSubsystem::Tooling));
    DUCT_TRY_ASSIGN(auto journalPath, ContainedPath(root, std::filesystem::path(kJournalName)));
    DUCT_TRY_ASSIGN(auto bytes, ReadOptional(journalPath, kMaxJournalBytes));
    if (!bytes)
        return Result<std::optional<std::vector<std::string>>>::Ok(std::nullopt);
    Json journal;
    try {
        journal = Json::parse(reinterpret_cast<const char*>(bytes->data()),
                              reinterpret_cast<const char*>(bytes->data() + bytes->size()));
    } catch (const Json::exception&) {
        return Result<std::optional<std::vector<std::string>>>::Err(Error(
            ErrorCode::InvalidData, "Uncommitted asset transaction journal cannot be inspected",
            ErrorSubsystem::Tooling));
    }
    DUCT_TRY_ASSIGN(auto locators, CollectJournalPathStrings(journal));
    return Result<std::optional<std::vector<std::string>>>::Ok(std::move(locators));
}
} // namespace duct::asset_database
