#include "project_index.h"

#include "engine/core/config/config_parse.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/path_codec.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <optional>
#include <sstream>
#include <system_error>

namespace duct::editor_project {
namespace {

using config::parse::ParseBool;
using config::parse::ParseQuotedString;
using config::parse::StripComment;
using config::parse::ToLowerAscii;
using config::parse::Trim;

constexpr std::string_view kHeaderSection = "[project_index]";
constexpr std::string_view kEntrySection = "[[project]]";

[[nodiscard]] auto HexDigit(unsigned int value) -> char {
    constexpr char kDigits[] = "0123456789abcdef";
    return kDigits[value & 0x0FU];
}

struct ParsedEntry {
    ProjectIndexEntry entry;
    bool hasProjectId = false;
    bool hasDisplayName = false;
    bool hasProjectFilePath = false;
    bool hasProjectRootPath = false;
    bool hasLastOpened = false;
    bool hasLastSeen = false;
    bool hasFavorite = false;
    bool hasState = false;
};

[[nodiscard]] auto ParseError(std::size_t lineNumber, std::string_view message)
    -> Result<ProjectIndex> {
    return Result<ProjectIndex>::Err(ErrorCode::FileCorrupted,
                                     "ProjectIndex: line " + std::to_string(lineNumber) + ": " +
                                         std::string(message),
                                     duct::ErrorSubsystem::Editor);
}

[[nodiscard]] auto ValidateEntryState(ProjectIndexEntryState state) -> Result<void> {
    switch (state) {
    case ProjectIndexEntryState::Valid:
    case ProjectIndexEntryState::Missing:
    case ProjectIndexEntryState::Corrupt:
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             std::string("ProjectIndex: ") + ("entry state is invalid"),
                             duct::ErrorSubsystem::Editor);
}

[[nodiscard]] auto Quote(std::string_view value) -> std::string {
    std::string out = "\"";
    for (char c : value) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default: {
            const auto byte = static_cast<unsigned char>(c);
            if (byte < 0x20U) {
                out += "\\u00";
                out.push_back(HexDigit(byte >> 4U));
                out.push_back(HexDigit(byte));
            } else {
                out.push_back(c);
            }
            break;
        }
        }
    }
    out.push_back('"');
    return out;
}

[[nodiscard]] auto ParseUint64(std::string_view value) -> Result<std::uint64_t> {
    value = Trim(value);
    if (value.empty()) {
        return Result<std::uint64_t>::Err(ErrorCode::FileCorrupted, "empty integer",
                                          duct::ErrorSubsystem::Editor);
    }

    std::uint64_t parsed = 0;
    const auto* begin = value.data();
    const auto* end = value.data() + value.size();
    const auto result = std::from_chars(begin, end, parsed);
    if (result.ec != std::errc{} || result.ptr != end) {
        return Result<std::uint64_t>::Err(ErrorCode::FileCorrupted, "invalid integer",
                                          duct::ErrorSubsystem::Editor);
    }

    return Result<std::uint64_t>::Ok(parsed);
}

[[nodiscard]] auto ParseState(std::string_view value) -> Result<ProjectIndexEntryState> {
    auto text = ParseQuotedString(value);
    if (text.IsErr()) {
        return Result<ProjectIndexEntryState>::Err(std::move(text).TakeError());
    }

    const auto lower = ToLowerAscii(std::move(text).Unwrap());
    if (lower == "valid") {
        return Result<ProjectIndexEntryState>::Ok(ProjectIndexEntryState::Valid);
    }
    if (lower == "missing") {
        return Result<ProjectIndexEntryState>::Ok(ProjectIndexEntryState::Missing);
    }
    if (lower == "corrupt") {
        return Result<ProjectIndexEntryState>::Ok(ProjectIndexEntryState::Corrupt);
    }

    return Result<ProjectIndexEntryState>::Err(ErrorCode::FileCorrupted,
                                               "invalid project index entry state",
                                               duct::ErrorSubsystem::Editor);
}

[[nodiscard]] auto StateName(ProjectIndexEntryState state) -> std::string_view {
    switch (state) {
    case ProjectIndexEntryState::Valid:
        return "valid";
    case ProjectIndexEntryState::Missing:
        return "missing";
    case ProjectIndexEntryState::Corrupt:
        return "corrupt";
    }
    return "corrupt";
}

[[nodiscard]] auto CanonicalizeExistingPath(const std::filesystem::path& path,
                                            std::string_view fieldName)
    -> Result<std::filesystem::path> {
    if (path.empty()) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  "ProjectIndex: " + std::string(fieldName) +
                                                      " must not be empty",
                                                  duct::ErrorSubsystem::Editor);
    }

    std::error_code ec;
    const auto exists = std::filesystem::exists(path, ec);
    if (ec || !exists) {
        return Result<std::filesystem::path>::Err(ErrorCode::FileNotFound,
                                                  "ProjectIndex: " + std::string(fieldName) +
                                                      " does not exist: " + path.generic_string(),
                                                  duct::ErrorSubsystem::Editor);
    }

    auto canonical = std::filesystem::weakly_canonical(path, ec);
    if (ec) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  "ProjectIndex: could not canonicalize " +
                                                      std::string(fieldName) + ": " +
                                                      path.generic_string(),
                                                  duct::ErrorSubsystem::Editor);
    }

    return Result<std::filesystem::path>::Ok(std::move(canonical));
}

[[nodiscard]] auto ValidateEntryForSave(const ProjectIndexEntry& entry, std::size_t index)
    -> Result<void> {
    const auto prefix = "entry " + std::to_string(index) + " ";
    if (entry.projectId.IsNull()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string("ProjectIndex: ") + (prefix + "has null ProjectId"),
                                 duct::ErrorSubsystem::Editor);
    }
    if (entry.displayName.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string("ProjectIndex: ") +
                                     (prefix + "has empty display name"),
                                 duct::ErrorSubsystem::Editor);
    }
    if (entry.projectFilePath.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string("ProjectIndex: ") +
                                     (prefix + "has empty project file path"),
                                 duct::ErrorSubsystem::Editor);
    }
    if (entry.projectRootPath.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string("ProjectIndex: ") +
                                     (prefix + "has empty project root path"),
                                 duct::ErrorSubsystem::Editor);
    }
    auto state = ValidateEntryState(entry.state);
    if (state.IsErr()) {
        return duct::PropagateError(std::move(state).TakeError(), prefix);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto FinishParsedEntry(const ParsedEntry& parsed, std::size_t lineNumber)
    -> Result<ProjectIndexEntry> {
    if (!parsed.hasProjectId || !parsed.hasDisplayName || !parsed.hasProjectFilePath ||
        !parsed.hasProjectRootPath || !parsed.hasLastOpened || !parsed.hasLastSeen ||
        !parsed.hasFavorite || !parsed.hasState) {
        return Result<ProjectIndexEntry>::Err(ErrorCode::FileCorrupted,
                                              "ProjectIndex: line " + std::to_string(lineNumber) +
                                                  ": incomplete project index entry",
                                              duct::ErrorSubsystem::Editor);
    }
    if (parsed.entry.projectId.IsNull()) {
        return Result<ProjectIndexEntry>::Err(ErrorCode::FileCorrupted,
                                              "ProjectIndex: line " + std::to_string(lineNumber) +
                                                  ": null ProjectId",
                                              duct::ErrorSubsystem::Editor);
    }
    if (parsed.entry.displayName.empty()) {
        return Result<ProjectIndexEntry>::Err(ErrorCode::FileCorrupted,
                                              "ProjectIndex: line " + std::to_string(lineNumber) +
                                                  ": empty display name",
                                              duct::ErrorSubsystem::Editor);
    }
    if (parsed.entry.projectFilePath.empty() || parsed.entry.projectRootPath.empty()) {
        return Result<ProjectIndexEntry>::Err(ErrorCode::FileCorrupted,
                                              "ProjectIndex: line " + std::to_string(lineNumber) +
                                                  ": empty project path",
                                              duct::ErrorSubsystem::Editor);
    }
    return Result<ProjectIndexEntry>::Ok(parsed.entry);
}

[[nodiscard]] auto AppendParsedEntry(ProjectIndex& index, const ParsedEntry& parsed,
                                     std::size_t lineNumber) -> Result<void> {
    DUCT_TRY_ASSIGN(auto entry, FinishParsedEntry(parsed, lineNumber));
    const auto duplicate =
        std::any_of(index.entries.begin(), index.entries.end(),
                    [projectId = entry.projectId](const ProjectIndexEntry& existing) {
                        return existing.projectId == projectId;
                    });
    if (duplicate) {
        return Result<void>::Err(ErrorCode::FileCorrupted,
                                 "ProjectIndex: line " + std::to_string(lineNumber) +
                                     ": duplicate ProjectId " + core::FormatGuid(entry.projectId),
                                 duct::ErrorSubsystem::Editor);
    }

    index.entries.push_back(std::move(entry));
    return Result<void>::Ok();
}

[[nodiscard]] auto FindEntry(ProjectIndex& index, core::ProjectId projectId)
    -> std::vector<ProjectIndexEntry>::iterator {
    return std::find_if(
        index.entries.begin(), index.entries.end(),
        [projectId](const ProjectIndexEntry& entry) { return entry.projectId == projectId; });
}

} // namespace

auto LoadProjectIndex(const std::filesystem::path& path) -> Result<ProjectIndex> {
    if (path.empty()) {
        return Result<ProjectIndex>::Err(ErrorCode::InvalidPath,
                                         "ProjectIndex: index path must not be empty",
                                         duct::ErrorSubsystem::Editor);
    }

    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        if (ec) {
            return Result<ProjectIndex>::Err(ErrorCode::InvalidPath,
                                             "ProjectIndex: could not inspect index path: " +
                                                 path.generic_string(),
                                             duct::ErrorSubsystem::Editor);
        }
        return Result<ProjectIndex>::Ok(ProjectIndex{});
    }
    if (!std::filesystem::is_regular_file(path, ec) || ec) {
        return Result<ProjectIndex>::Err(ErrorCode::InvalidPath,
                                         "ProjectIndex: index path is not a file: " +
                                             path.generic_string(),
                                         duct::ErrorSubsystem::Editor);
    }

    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return Result<ProjectIndex>::Err(
            ErrorCode::FileNotFound, "ProjectIndex: failed to open index: " + path.generic_string(),
            duct::ErrorSubsystem::Editor);
    }

    ProjectIndex index;
    bool inHeader = false;
    bool sawHeader = false;
    bool hasVersion = false;
    std::optional<ParsedEntry> currentEntry;

    std::string line;
    std::size_t lineNumber = 0;
    while (std::getline(in, line)) {
        ++lineNumber;
        auto text = Trim(StripComment(line));
        if (text.empty()) {
            continue;
        }

        if (text == kHeaderSection) {
            if (sawHeader || currentEntry.has_value()) {
                return ParseError(lineNumber, "duplicate or misplaced project_index section");
            }
            sawHeader = true;
            inHeader = true;
            continue;
        }

        if (text == kEntrySection) {
            if (!hasVersion) {
                return ParseError(lineNumber, "project entry before index version");
            }
            if (currentEntry.has_value()) {
                DUCT_TRY(AppendParsedEntry(index, *currentEntry, lineNumber));
            }
            currentEntry = ParsedEntry{};
            inHeader = false;
            continue;
        }

        const auto equals = text.find('=');
        if (equals == std::string_view::npos) {
            return ParseError(lineNumber, "expected key = value");
        }

        const auto key = Trim(text.substr(0, equals));
        const auto value = Trim(text.substr(equals + 1));
        if (key.empty()) {
            return ParseError(lineNumber, "empty key");
        }

        if (inHeader) {
            if (key != "version") {
                return ParseError(lineNumber, "unknown project_index key");
            }
            auto version = ParseUint64(value);
            if (version.IsErr()) {
                return ParseError(lineNumber, "invalid version");
            }
            if (version.Unwrap() != ProjectIndex::kCurrentVersion) {
                return ParseError(lineNumber, "unsupported project index version");
            }
            index.version = static_cast<std::uint32_t>(ProjectIndex::kCurrentVersion);
            hasVersion = true;
            continue;
        }

        if (!currentEntry.has_value()) {
            return ParseError(lineNumber, "project index key outside a section");
        }

        auto& parsed = *currentEntry;
        if (key == "id") {
            auto textValue = ParseQuotedString(value);
            if (textValue.IsErr()) {
                return ParseError(lineNumber, "invalid ProjectId");
            }
            auto id = core::ParseProjectId(textValue.Unwrap());
            if (id.IsErr()) {
                return ParseError(lineNumber, "invalid ProjectId");
            }
            parsed.entry.projectId = id.Unwrap();
            parsed.hasProjectId = true;
        } else if (key == "display_name") {
            auto parsedValue = ParseQuotedString(value);
            if (parsedValue.IsErr()) {
                return ParseError(lineNumber, "invalid display_name");
            }
            parsed.entry.displayName = parsedValue.Unwrap();
            parsed.hasDisplayName = true;
        } else if (key == "project_file_path") {
            auto parsedValue = ParseQuotedString(value);
            if (parsedValue.IsErr()) {
                return ParseError(lineNumber, "invalid project_file_path");
            }
            auto parsedPath = io::PathFromUtf8(parsedValue.Unwrap());
            if (parsedPath.IsErr()) {
                return ParseError(lineNumber, "project_file_path is not valid UTF-8");
            }
            parsed.entry.projectFilePath = std::move(parsedPath).Unwrap();
            parsed.hasProjectFilePath = true;
        } else if (key == "project_root_path") {
            auto parsedValue = ParseQuotedString(value);
            if (parsedValue.IsErr()) {
                return ParseError(lineNumber, "invalid project_root_path");
            }
            auto parsedPath = io::PathFromUtf8(parsedValue.Unwrap());
            if (parsedPath.IsErr()) {
                return ParseError(lineNumber, "project_root_path is not valid UTF-8");
            }
            parsed.entry.projectRootPath = std::move(parsedPath).Unwrap();
            parsed.hasProjectRootPath = true;
        } else if (key == "engine_version") {
            auto parsedValue = ParseQuotedString(value);
            if (parsedValue.IsErr()) {
                return ParseError(lineNumber, "invalid engine_version");
            }
            parsed.entry.engineVersion = parsedValue.Unwrap();
        } else if (key == "last_opened_unix_seconds") {
            auto parsedValue = ParseUint64(value);
            if (parsedValue.IsErr()) {
                return ParseError(lineNumber, "invalid last_opened_unix_seconds");
            }
            parsed.entry.lastOpenedUnixSeconds = parsedValue.Unwrap();
            parsed.hasLastOpened = true;
        } else if (key == "last_seen_unix_seconds") {
            auto parsedValue = ParseUint64(value);
            if (parsedValue.IsErr()) {
                return ParseError(lineNumber, "invalid last_seen_unix_seconds");
            }
            parsed.entry.lastSeenUnixSeconds = parsedValue.Unwrap();
            parsed.hasLastSeen = true;
        } else if (key == "favorite") {
            auto parsedValue = ParseBool(value);
            if (parsedValue.IsErr()) {
                return ParseError(lineNumber, "invalid favorite");
            }
            parsed.entry.favorite = parsedValue.Unwrap();
            parsed.hasFavorite = true;
        } else if (key == "state") {
            auto parsedValue = ParseState(value);
            if (parsedValue.IsErr()) {
                return ParseError(lineNumber, "invalid state");
            }
            parsed.entry.state = parsedValue.Unwrap();
            parsed.hasState = true;
        } else if (key == "diagnostic") {
            auto parsedValue = ParseQuotedString(value);
            if (parsedValue.IsErr()) {
                return ParseError(lineNumber, "invalid diagnostic");
            }
            parsed.entry.diagnostic = parsedValue.Unwrap();
        } else {
            return ParseError(lineNumber, "unknown project entry key");
        }
    }

    if (!hasVersion) {
        return ParseError(lineNumber == 0 ? 1 : lineNumber, "missing project index version");
    }

    if (currentEntry.has_value()) {
        auto append = AppendParsedEntry(index, *currentEntry, lineNumber == 0 ? 1 : lineNumber);
        if (append.IsErr()) {
            return Result<ProjectIndex>::Err(std::move(append).TakeError());
        }
    }

    return Result<ProjectIndex>::Ok(std::move(index));
}

auto SaveProjectIndexAtomic(const ProjectIndex& index, const std::filesystem::path& path)
    -> Result<void> {
    if (path.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "ProjectIndex: index path must not be empty",
                                 duct::ErrorSubsystem::Editor);
    }
    if (index.version != ProjectIndex::kCurrentVersion) {
        return Result<void>::Err(ErrorCode::InvalidData, "ProjectIndex: unsupported index version",
                                 duct::ErrorSubsystem::Editor);
    }

    std::ostringstream out;
    out << "[project_index]\n";
    out << "version = " << ProjectIndex::kCurrentVersion << "\n";

    for (std::size_t i = 0; i < index.entries.size(); ++i) {
        const auto& entry = index.entries[i];
        auto valid = ValidateEntryForSave(entry, i);
        if (valid.IsErr()) {
            return valid;
        }

        auto projectFilePath = io::PathToGenericUtf8(entry.projectFilePath);
        if (projectFilePath.IsErr()) {
            return duct::PropagateError(std::move(projectFilePath).TakeError(),
                                        "ProjectIndex project_file_path");
        }
        auto projectRootPath = io::PathToGenericUtf8(entry.projectRootPath);
        if (projectRootPath.IsErr()) {
            return duct::PropagateError(std::move(projectRootPath).TakeError(),
                                        "ProjectIndex project_root_path");
        }

        out << "\n[[project]]\n";
        out << "id = " << Quote(core::FormatGuid(entry.projectId)) << "\n";
        out << "display_name = " << Quote(entry.displayName) << "\n";
        out << "project_file_path = " << Quote(projectFilePath.Unwrap()) << "\n";
        out << "project_root_path = " << Quote(projectRootPath.Unwrap()) << "\n";
        out << "engine_version = " << Quote(entry.engineVersion) << "\n";
        out << "last_opened_unix_seconds = " << entry.lastOpenedUnixSeconds << "\n";
        out << "last_seen_unix_seconds = " << entry.lastSeenUnixSeconds << "\n";
        out << "favorite = " << (entry.favorite ? "true" : "false") << "\n";
        out << "state = " << Quote(StateName(entry.state)) << "\n";
        out << "diagnostic = " << Quote(entry.diagnostic) << "\n";
    }

    return io::WriteTextFileAtomic(path, out.str(), "SaveProjectIndexAtomic");
}

auto UpsertProjectIndexEntry(ProjectIndex& index, ProjectIndexEntry entry) -> Result<void> {
    if (entry.projectId.IsNull()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string("ProjectIndex: ") +
                                     ("upsert requires a non-null ProjectId"),
                                 duct::ErrorSubsystem::Editor);
    }
    if (entry.displayName.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string("ProjectIndex: ") + ("upsert requires a display name"),
                                 duct::ErrorSubsystem::Editor);
    }

    auto canonicalFile = CanonicalizeExistingPath(entry.projectFilePath, "projectFilePath");
    if (canonicalFile.IsErr()) {
        return Result<void>::Err(std::move(canonicalFile).TakeError());
    }
    auto canonicalRoot = CanonicalizeExistingPath(entry.projectRootPath, "projectRootPath");
    if (canonicalRoot.IsErr()) {
        return Result<void>::Err(std::move(canonicalRoot).TakeError());
    }
    entry.projectFilePath = std::move(canonicalFile).Unwrap();
    entry.projectRootPath = std::move(canonicalRoot).Unwrap();

    auto existing = FindEntry(index, entry.projectId);
    if (existing == index.entries.end()) {
        index.entries.push_back(std::move(entry));
    } else {
        *existing = std::move(entry);
    }

    return Result<void>::Ok();
}

auto RemoveProjectIndexEntry(ProjectIndex& index, core::ProjectId projectId) -> Result<void> {
    if (projectId.IsNull()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string("ProjectIndex: ") +
                                     ("remove requires a non-null ProjectId"),
                                 duct::ErrorSubsystem::Editor);
    }

    auto entry = FindEntry(index, projectId);
    if (entry == index.entries.end()) {
        return Result<void>::Err(ErrorCode::FileNotFound,
                                 "ProjectIndex: ProjectId not found in index",
                                 duct::ErrorSubsystem::Editor);
    }

    index.entries.erase(entry);
    return Result<void>::Ok();
}

auto SetProjectIndexEntryState(ProjectIndex& index, core::ProjectId projectId,
                               ProjectIndexEntryState state, std::string diagnostic)
    -> Result<void> {
    if (projectId.IsNull()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string("ProjectIndex: ") +
                                     ("set entry state requires a non-null ProjectId"),
                                 duct::ErrorSubsystem::Editor);
    }
    auto validState = ValidateEntryState(state);
    if (validState.IsErr()) {
        return validState;
    }

    auto entry = FindEntry(index, projectId);
    if (entry == index.entries.end()) {
        return Result<void>::Err(ErrorCode::FileNotFound,
                                 "ProjectIndex: ProjectId not found in index",
                                 duct::ErrorSubsystem::Editor);
    }

    entry->state = state;
    entry->diagnostic = std::move(diagnostic);
    return Result<void>::Ok();
}

auto MarkProjectIndexEntryMissing(ProjectIndex& index, core::ProjectId projectId,
                                  std::string diagnostic) -> Result<void> {
    return SetProjectIndexEntryState(index, projectId, ProjectIndexEntryState::Missing,
                                     std::move(diagnostic));
}

} // namespace duct::editor_project
