#include "engine/core/config/project_config.h"

#include "engine/core/config/config_parse.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/path_codec.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <istream>
#include <optional>
#include <span>
#include <sstream>
#include <system_error>
#include <utility>

namespace duct::config {

namespace {

constexpr int kProjectFormatVersion = 1;
constexpr std::string_view kProjectSection = "project";
constexpr std::string_view kDefaultEngineConfig = "engine.toml";

struct ProjectFields {
    std::optional<int> version;
    std::optional<core::ProjectId> id;
    std::optional<std::string> name;
    std::optional<std::filesystem::path> contentRoot;
    std::optional<std::filesystem::path> defaultScene;
    std::filesystem::path engineConfig{kDefaultEngineConfig};
    bool sawEngineConfig = false;
};

[[nodiscard]] auto PathEscapesRoot(const std::filesystem::path& path,
                                   const std::filesystem::path& root) -> bool {
    const auto normalizedPath = path.lexically_normal();
    const auto normalizedRoot = root.lexically_normal();
    if (normalizedPath == normalizedRoot) {
        return false;
    }
    if (normalizedPath.root_name() != normalizedRoot.root_name() ||
        normalizedPath.root_directory() != normalizedRoot.root_directory()) {
        return true;
    }

    const auto relative = normalizedPath.lexically_relative(normalizedRoot);
    if (relative.empty()) {
        return true;
    }
    if (relative == ".") {
        return false;
    }
    for (const auto& part : relative) {
        if (part == "..") {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto ContainsTraversalSegment(const std::filesystem::path& path) -> bool {
    for (const auto& part : path) {
        if (part == "..") {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto ValidateRelativePathText(std::string_view text, std::string_view key)
    -> Result<std::filesystem::path> {
    if (parse::Trim(text).empty()) {
        return Result<std::filesystem::path>::Err(ErrorCode::FileCorrupted,
                                                  std::string(key) + " must not be empty",
                                                  duct::ErrorSubsystem::Core);
    }

    auto decodedPath = io::PathFromUtf8(text);
    if (decodedPath.IsErr()) {
        return Result<std::filesystem::path>::Err(std::move(decodedPath).TakeError());
    }
    auto path = std::move(decodedPath).Unwrap();
    if (path.has_root_name() || path.has_root_directory()) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath, std::string(key) + " must be relative to the project",
            duct::ErrorSubsystem::Core);
    }
    if (ContainsTraversalSegment(path)) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath, std::string(key) + " must not contain '..' segments",
            duct::ErrorSubsystem::Core);
    }

    return Result<std::filesystem::path>::Ok(path.lexically_normal());
}

[[nodiscard]] auto ParseRelativePath(std::string_view value, std::string_view key)
    -> Result<std::filesystem::path> {
    auto text = parse::ParseQuotedString(value);
    if (text.IsErr()) {
        return Result<std::filesystem::path>::Err(std::move(text).TakeError());
    }
    return ValidateRelativePathText(std::move(text).Unwrap(), key);
}

[[nodiscard]] auto ResolveExistingDirectoryUnderRoot(const std::filesystem::path& root,
                                                     const std::filesystem::path& relativePath,
                                                     std::string_view label)
    -> Result<std::filesystem::path> {
    const auto candidate = (root / relativePath).lexically_normal();
    std::error_code ec;
    auto resolved = std::filesystem::weakly_canonical(candidate, ec);
    if (ec) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath,
            std::string(label) + " does not exist or cannot be resolved: " + candidate.string(),
            duct::ErrorSubsystem::Core);
    }
    if (PathEscapesRoot(resolved, root)) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  std::string(label) +
                                                      " escapes project root: " + resolved.string(),
                                                  duct::ErrorSubsystem::Core);
    }
    auto status = std::filesystem::status(resolved, ec);
    if (ec || !std::filesystem::exists(status) || !std::filesystem::is_directory(status)) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath,
            std::string(label) + " must exist and be a directory: " + resolved.string(),
            duct::ErrorSubsystem::Core);
    }
    return Result<std::filesystem::path>::Ok(std::move(resolved));
}

[[nodiscard]] auto ResolveExistingFileUnderRoot(const std::filesystem::path& root,
                                                const std::filesystem::path& relativePath,
                                                std::string_view label)
    -> Result<std::filesystem::path> {
    const auto candidate = (root / relativePath).lexically_normal();
    std::error_code ec;
    auto resolved = std::filesystem::weakly_canonical(candidate, ec);
    if (ec) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::FileNotFound,
            std::string(label) + " does not exist or cannot be resolved: " + candidate.string(),
            duct::ErrorSubsystem::Core);
    }
    if (PathEscapesRoot(resolved, root)) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  std::string(label) +
                                                      " escapes project root: " + resolved.string(),
                                                  duct::ErrorSubsystem::Core);
    }
    auto status = std::filesystem::status(resolved, ec);
    if (ec || !std::filesystem::exists(status) || !std::filesystem::is_regular_file(status)) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::FileNotFound,
            std::string(label) + " must exist and be a file: " + resolved.string(),
            duct::ErrorSubsystem::Core);
    }
    return Result<std::filesystem::path>::Ok(std::move(resolved));
}

[[nodiscard]] auto ResolveWritablePathUnderRoot(const std::filesystem::path& root,
                                                const std::filesystem::path& relativePath)
    -> Result<std::filesystem::path> {
    const auto candidate = (root / relativePath).lexically_normal();
    std::error_code ec;
    if (std::filesystem::exists(candidate, ec)) {
        auto resolved = std::filesystem::weakly_canonical(candidate, ec);
        if (ec) {
            return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                      "Project content path cannot be resolved: " +
                                                          candidate.string(),
                                                      duct::ErrorSubsystem::Core);
        }
        if (PathEscapesRoot(resolved, root)) {
            return Result<std::filesystem::path>::Err(
                ErrorCode::InvalidPath,
                "Project content path escapes content root: " + resolved.string(),
                duct::ErrorSubsystem::Core);
        }
        return Result<std::filesystem::path>::Ok(std::move(resolved));
    }

    auto parent = candidate.parent_path();
    if (parent.empty()) {
        parent = root;
    }
    while (!parent.empty() && !std::filesystem::exists(parent, ec)) {
        const auto next = parent.parent_path();
        if (next == parent) {
            break;
        }
        parent = next;
    }
    if (!parent.empty() && std::filesystem::exists(parent, ec)) {
        auto resolvedParent = std::filesystem::weakly_canonical(parent, ec);
        if (ec) {
            return Result<std::filesystem::path>::Err(
                ErrorCode::InvalidPath,
                "Project content parent cannot be resolved: " + parent.string(),
                duct::ErrorSubsystem::Core);
        }
        if (PathEscapesRoot(resolvedParent, root)) {
            return Result<std::filesystem::path>::Err(
                ErrorCode::InvalidPath,
                "Project content parent escapes content root: " + resolvedParent.string(),
                duct::ErrorSubsystem::Core);
        }
    }
    if (PathEscapesRoot(candidate, root)) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  "Project content path escapes content root: " +
                                                      candidate.string(),
                                                  duct::ErrorSubsystem::Core);
    }
    return Result<std::filesystem::path>::Ok(candidate);
}

[[nodiscard]] auto DuplicateKey(std::size_t lineNumber, std::string_view key) -> Result<void> {
    return Result<void>::Err(ErrorCode::FileCorrupted,
                             "Duplicate project key '" + std::string(key) + "' at line " +
                                 std::to_string(lineNumber),
                             duct::ErrorSubsystem::Core);
}

[[nodiscard]] auto AssignField(ProjectFields& fields, std::string_view key, std::string_view value,
                               std::size_t lineNumber) -> Result<void> {
    if (key == "version") {
        if (fields.version.has_value()) {
            return DuplicateKey(lineNumber, key);
        }
        auto parsed = parse::ParsePositiveInt(value);
        if (parsed.IsErr()) {
            return Result<void>::Err(std::move(parsed).TakeError().Code(),
                                     parse::MakeParseError(lineNumber, key, value),
                                     duct::ErrorSubsystem::Core);
        }
        fields.version = parsed.Unwrap();
        return Result<void>::Ok();
    }

    if (key == "id") {
        if (fields.id.has_value()) {
            return DuplicateKey(lineNumber, key);
        }
        auto text = parse::ParseQuotedString(value);
        if (text.IsErr()) {
            return Result<void>::Err(std::move(text).TakeError().Code(),
                                     parse::MakeParseError(lineNumber, key, value),
                                     duct::ErrorSubsystem::Core);
        }
        auto id = core::ParseProjectId(text.Unwrap());
        if (id.IsErr()) {
            return Result<void>::Err(std::move(id).TakeError().Code(),
                                     parse::MakeParseError(lineNumber, key, value),
                                     duct::ErrorSubsystem::Core);
        }
        if (id.Unwrap().IsNull()) {
            return Result<void>::Err(ErrorCode::InvalidData, "Project id must not be the null GUID",
                                     duct::ErrorSubsystem::Core);
        }
        fields.id = id.Unwrap();
        return Result<void>::Ok();
    }

    if (key == "name") {
        if (fields.name.has_value()) {
            return DuplicateKey(lineNumber, key);
        }
        auto parsed = parse::ParseQuotedString(value);
        if (parsed.IsErr()) {
            return Result<void>::Err(std::move(parsed).TakeError().Code(),
                                     parse::MakeParseError(lineNumber, key, value),
                                     duct::ErrorSubsystem::Core);
        }
        auto name = std::move(parsed).Unwrap();
        if (parse::Trim(name).empty()) {
            return Result<void>::Err(ErrorCode::FileCorrupted, "Project name must not be empty",
                                     duct::ErrorSubsystem::Core);
        }
        fields.name = std::move(name);
        return Result<void>::Ok();
    }

    if (key == "content_root") {
        if (fields.contentRoot.has_value()) {
            return DuplicateKey(lineNumber, key);
        }
        auto parsed = ParseRelativePath(value, key);
        if (parsed.IsErr()) {
            return Result<void>::Err(std::move(parsed).TakeError().Code(),
                                     parse::MakeParseError(lineNumber, key, value),
                                     duct::ErrorSubsystem::Core);
        }
        fields.contentRoot = std::move(parsed).Unwrap();
        return Result<void>::Ok();
    }

    if (key == "default_scene") {
        if (fields.defaultScene.has_value()) {
            return DuplicateKey(lineNumber, key);
        }
        auto parsed = ParseRelativePath(value, key);
        if (parsed.IsErr()) {
            return Result<void>::Err(std::move(parsed).TakeError().Code(),
                                     parse::MakeParseError(lineNumber, key, value),
                                     duct::ErrorSubsystem::Core);
        }
        fields.defaultScene = std::move(parsed).Unwrap();
        return Result<void>::Ok();
    }

    if (key == "engine_config") {
        if (fields.sawEngineConfig) {
            return DuplicateKey(lineNumber, key);
        }
        auto parsed = ParseRelativePath(value, key);
        if (parsed.IsErr()) {
            return Result<void>::Err(std::move(parsed).TakeError().Code(),
                                     parse::MakeParseError(lineNumber, key, value),
                                     duct::ErrorSubsystem::Core);
        }
        fields.engineConfig = std::move(parsed).Unwrap();
        fields.sawEngineConfig = true;
        return Result<void>::Ok();
    }

    return Result<void>::Err(ErrorCode::FileCorrupted,
                             "Unknown project key '" + std::string(key) + "' at line " +
                                 std::to_string(lineNumber),
                             duct::ErrorSubsystem::Core);
}

[[nodiscard]] auto RequireProjectFields(const ProjectFields& fields) -> Result<void> {
    if (!fields.version.has_value()) {
        return Result<void>::Err(ErrorCode::FileCorrupted, "Project version is required",
                                 duct::ErrorSubsystem::Core);
    }
    if (*fields.version != kProjectFormatVersion) {
        return Result<void>::Err(ErrorCode::FileCorrupted,
                                 "Unsupported project version " + std::to_string(*fields.version) +
                                     " (expected " + std::to_string(kProjectFormatVersion) + ")",
                                 duct::ErrorSubsystem::Core);
    }
    if (!fields.id.has_value()) {
        return Result<void>::Err(ErrorCode::FileCorrupted, "Project id is required",
                                 duct::ErrorSubsystem::Core);
    }
    if (!fields.name.has_value()) {
        return Result<void>::Err(ErrorCode::FileCorrupted, "Project name is required",
                                 duct::ErrorSubsystem::Core);
    }
    if (!fields.contentRoot.has_value()) {
        return Result<void>::Err(ErrorCode::FileCorrupted, "Project content_root is required",
                                 duct::ErrorSubsystem::Core);
    }
    if (!fields.defaultScene.has_value()) {
        return Result<void>::Err(ErrorCode::FileCorrupted, "Project default_scene is required",
                                 duct::ErrorSubsystem::Core);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ParseProjectFields(std::istream& input) -> Result<ProjectFields> {
    ProjectFields fields;
    std::string currentSection;
    bool sawProjectSection = false;
    std::string line;
    std::size_t lineNumber = 0;

    while (std::getline(input, line)) {
        ++lineNumber;
        line = std::string(parse::Trim(parse::StripComment(line)));
        if (line.empty()) {
            continue;
        }

        if (line.front() == '[') {
            if (line.back() != ']' || line.size() <= 2) {
                return Result<ProjectFields>::Err(ErrorCode::FileCorrupted,
                                                  "Invalid section header at line " +
                                                      std::to_string(lineNumber) + ": " + line,
                                                  duct::ErrorSubsystem::Core);
            }
            currentSection = std::string(parse::Trim(line.substr(1, line.size() - 2)));
            if (currentSection != kProjectSection) {
                return Result<ProjectFields>::Err(ErrorCode::FileCorrupted,
                                                  "Unknown project section [" + currentSection +
                                                      "] at line " + std::to_string(lineNumber),
                                                  duct::ErrorSubsystem::Core);
            }
            sawProjectSection = true;
            continue;
        }

        if (currentSection != kProjectSection) {
            return Result<ProjectFields>::Err(ErrorCode::FileCorrupted,
                                              "Project keys must appear inside [project] section",
                                              duct::ErrorSubsystem::Core);
        }

        const auto eqPos = line.find('=');
        if (eqPos == std::string::npos) {
            return Result<ProjectFields>::Err(
                ErrorCode::FileCorrupted,
                "Expected key=value at line " + std::to_string(lineNumber) + ": " + line,
                duct::ErrorSubsystem::Core);
        }

        const auto key = parse::Trim(std::string_view(line).substr(0, eqPos));
        const auto value = parse::Trim(std::string_view(line).substr(eqPos + 1));
        if (key.empty() || value.empty()) {
            return Result<ProjectFields>::Err(ErrorCode::FileCorrupted,
                                              "Project key/value must not be empty at line " +
                                                  std::to_string(lineNumber),
                                              duct::ErrorSubsystem::Core);
        }

        auto assign = AssignField(fields, key, value, lineNumber);
        if (assign.IsErr()) {
            return Result<ProjectFields>::Err(std::move(assign).TakeError());
        }
    }

    if (!sawProjectSection) {
        return Result<ProjectFields>::Err(ErrorCode::FileCorrupted,
                                          "Project file must contain a [project] section",
                                          duct::ErrorSubsystem::Core);
    }
    auto required = RequireProjectFields(fields);
    if (required.IsErr()) {
        return Result<ProjectFields>::Err(std::move(required).TakeError());
    }
    return Result<ProjectFields>::Ok(std::move(fields));
}

[[nodiscard]] auto FinishLoadedProject(ProjectFields fields, std::filesystem::path projectPath)
    -> Result<Project> {
    std::error_code ec;
    auto projectRoot = std::filesystem::weakly_canonical(projectPath.parent_path(), ec);
    if (ec) {
        return Result<Project>::Err(ErrorCode::InvalidPath,
                                    "Project root cannot be resolved: " +
                                        projectPath.parent_path().string(),
                                    duct::ErrorSubsystem::Core);
    }

    auto contentRoot =
        ResolveExistingDirectoryUnderRoot(projectRoot, *fields.contentRoot, "content_root");
    if (contentRoot.IsErr()) {
        return Result<Project>::Err(std::move(contentRoot).TakeError());
    }
    auto engineConfig =
        ResolveExistingFileUnderRoot(projectRoot, fields.engineConfig, "engine_config");
    if (engineConfig.IsErr()) {
        return Result<Project>::Err(std::move(engineConfig).TakeError());
    }

    Project project;
    project.id = *fields.id;
    project.name = std::move(*fields.name);
    project.projectPath = std::move(projectPath);
    project.projectRoot = std::move(projectRoot);
    project.contentRoot = std::move(contentRoot).Unwrap();
    project.defaultScene = std::move(*fields.defaultScene);
    project.engineConfigPath = std::move(engineConfig).Unwrap();
    return Result<Project>::Ok(std::move(project));
}

} // namespace

auto LoadProject(const std::filesystem::path& projectPathInput) -> Result<Project> {
    if (projectPathInput.empty()) {
        return Result<Project>::Err(ErrorCode::InvalidPath, "Project path must not be empty",
                                    duct::ErrorSubsystem::Core);
    }

    auto projectPath = projectPathInput;
    std::error_code ec;
    projectPath = std::filesystem::weakly_canonical(projectPath, ec);
    if (ec) {
        return Result<Project>::Err(ErrorCode::FileNotFound,
                                    "Project file does not exist: " + projectPathInput.string(),
                                    duct::ErrorSubsystem::Core);
    }
    auto projectStatus = std::filesystem::status(projectPath, ec);
    if (ec || !std::filesystem::exists(projectStatus) ||
        !std::filesystem::is_regular_file(projectStatus)) {
        return Result<Project>::Err(ErrorCode::FileNotFound,
                                    "Project path must be an existing file: " +
                                        projectPath.string(),
                                    duct::ErrorSubsystem::Core);
    }

    std::ifstream file(projectPath);
    if (!file.is_open()) {
        return Result<Project>::Err(ErrorCode::PermissionDenied,
                                    "Failed to open project file: " + projectPath.string(),
                                    duct::ErrorSubsystem::Core);
    }
    auto fields = ParseProjectFields(file);
    if (fields.IsErr()) {
        return Result<Project>::Err(std::move(fields).TakeError());
    }
    return FinishLoadedProject(std::move(fields).Unwrap(), std::move(projectPath));
}

auto ParseProjectManifest(std::span<const std::byte> bytes,
                          const std::filesystem::path& projectPathInput) -> Result<Project> {
    if (projectPathInput.empty()) {
        return Result<Project>::Err(ErrorCode::InvalidPath, "Project path must not be empty",
                                    duct::ErrorSubsystem::Core);
    }
    std::error_code ec;
    auto projectPath = std::filesystem::weakly_canonical(projectPathInput, ec);
    if (ec) {
        return Result<Project>::Err(ErrorCode::FileNotFound,
                                    "Project file does not exist: " + projectPathInput.string(),
                                    duct::ErrorSubsystem::Core);
    }
    const std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    std::istringstream stream(text);
    auto fields = ParseProjectFields(stream);
    if (fields.IsErr()) {
        return Result<Project>::Err(std::move(fields).TakeError());
    }
    return FinishLoadedProject(std::move(fields).Unwrap(), std::move(projectPath));
}

auto LoadProject(const char* projectPathText) -> Result<Project> {
    if (projectPathText == nullptr || std::string_view(projectPathText).empty()) {
        return Result<Project>::Err(ErrorCode::InvalidPath, "Project path must not be empty",
                                    duct::ErrorSubsystem::Core);
    }
    auto nativePath = io::PathFromUtf8(projectPathText);
    if (nativePath.IsErr()) {
        return Result<Project>::Err(std::move(nativePath).TakeError());
    }
    return LoadProject(nativePath.Unwrap());
}

auto ResolveProjectContentPath(const Project& project, std::string_view relativePath)
    -> Result<std::filesystem::path> {
    auto parsed = ValidateRelativePathText(relativePath, "project content path");
    if (parsed.IsErr()) {
        return Result<std::filesystem::path>::Err(std::move(parsed).TakeError());
    }
    return ResolveWritablePathUnderRoot(project.contentRoot, std::move(parsed).Unwrap());
}

auto ResolveProjectDefaultScenePath(const Project& project) -> Result<std::filesystem::path> {
    return ResolveWritablePathUnderRoot(project.contentRoot, project.defaultScene);
}

// ---- Manifest writer ----

namespace {

[[nodiscard]] auto ValidateWriteRelativePath(const std::filesystem::path& path,
                                             std::string_view key) -> Result<void> {
    if (path.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath, std::string(key) + " must not be empty",
                                 duct::ErrorSubsystem::Core);
    }
    if (path.has_root_name() || path.has_root_directory()) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 std::string(key) +
                                     " must be relative to the project (got absolute path)",
                                 duct::ErrorSubsystem::Core);
    }
    if (ContainsTraversalSegment(path)) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 std::string(key) + " must not contain '..' segments",
                                 duct::ErrorSubsystem::Core);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto HexDigit(unsigned value) -> char {
    static constexpr std::array<char, 16> kDigits{
        '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'A', 'B', 'C', 'D', 'E', 'F',
    };
    return kDigits[value & 0x0FU];
}

/// Quote a string value for .ductproj v1 format.
[[nodiscard]] auto Quote(std::string_view text) -> std::string {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    for (const char ch : text) {
        switch (ch) {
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
            const auto byte = static_cast<unsigned char>(ch);
            if (byte < 0x20U) {
                out += "\\u00";
                out.push_back(HexDigit(byte >> 4U));
                out.push_back(HexDigit(byte));
            } else {
                out.push_back(ch);
            }
            break;
        }
        }
    }
    out.push_back('"');
    return out;
}

/// Quote a path value: convert path to its generic string (forward slashes)
/// then wrap in quotes.
[[nodiscard]] auto QuotePath(const std::filesystem::path& path) -> Result<std::string> {
    auto text = io::PathToGenericUtf8(path);
    if (text.IsErr()) {
        return Result<std::string>::Err(std::move(text).TakeError());
    }
    return Result<std::string>::Ok(Quote(text.Unwrap()));
}

/// Serialize a Project to .ductproj v1 text. Assumes the project has already
/// been validated (id non-Null, paths relative + safe).
[[nodiscard]] auto SerializeProjectManifest(const Project& project) -> Result<std::string> {
    std::ostringstream out;
    out << "[project]\n";
    out << "version = " << kProjectFormatVersion << "\n";
    out << "id = " << Quote(FormatGuid(project.id)) << "\n";
    out << "name = " << Quote(project.name) << "\n";

    // Path fields are stored relative to project root. LoadProject stores
    // contentRoot/engineConfigPath as absolute resolved paths, but the
    // manifest stores them relative. We write the original relative form:
    // contentRoot/defaultScene/engineConfig are the project-relative paths.
    // The writer receives the Project as loaded (absolute paths), so we
    // convert back to relative-to-projectRoot for the manifest.
    const auto toRelative = [&](const std::filesystem::path& absPath) -> std::filesystem::path {
        if (absPath.empty()) {
            return {};
        }
        auto rel = absPath.lexically_relative(project.projectRoot);
        if (rel.empty() || rel == ".") {
            return absPath;
        }
        return rel;
    };

    auto contentRoot = QuotePath(toRelative(project.contentRoot));
    if (contentRoot.IsErr()) {
        return Result<std::string>::Err(std::move(contentRoot).TakeError());
    }
    auto defaultScene = QuotePath(project.defaultScene);
    if (defaultScene.IsErr()) {
        return Result<std::string>::Err(std::move(defaultScene).TakeError());
    }
    auto engineConfig = QuotePath(toRelative(project.engineConfigPath));
    if (engineConfig.IsErr()) {
        return Result<std::string>::Err(std::move(engineConfig).TakeError());
    }
    out << "content_root = " << contentRoot.Unwrap() << "\n";
    out << "default_scene = " << defaultScene.Unwrap() << "\n";
    out << "engine_config = " << engineConfig.Unwrap() << "\n";
    return Result<std::string>::Ok(out.str());
}

[[nodiscard]] auto ValidateProjectForSave(const Project& project) -> Result<void> {
    if (project.id.IsNull()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SaveProjectManifest: Project.id must not be Null",
                                 duct::ErrorSubsystem::Core);
    }
    if (project.name.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SaveProjectManifest: Project.name must not be empty",
                                 duct::ErrorSubsystem::Core);
    }
    // Validate the relative path fields that will be written. defaultScene is
    // stored as-is (project-relative). contentRoot/engineConfigPath are
    // absolute when loaded, so we convert to relative before validating.
    const auto toRelative = [&](const std::filesystem::path& absPath) -> std::filesystem::path {
        if (absPath.empty()) {
            return {};
        }
        auto rel = absPath.lexically_relative(project.projectRoot);
        if (rel.empty()) {
            return absPath;
        }
        return rel;
    };

    if (auto v = ValidateWriteRelativePath(toRelative(project.contentRoot), "content_root");
        v.IsErr()) {
        return v;
    }
    if (auto v = ValidateWriteRelativePath(project.defaultScene, "default_scene"); v.IsErr()) {
        return v;
    }
    if (auto v = ValidateWriteRelativePath(toRelative(project.engineConfigPath), "engine_config");
        v.IsErr()) {
        return v;
    }
    return Result<void>::Ok();
}

} // namespace

auto SaveProjectManifest(const Project& project, const std::filesystem::path& manifestPath)
    -> Result<void> {
    if (manifestPath.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "SaveProjectManifest: manifestPath must not be empty",
                                 duct::ErrorSubsystem::Core);
    }

    auto valid = ValidateProjectForSave(project);
    if (valid.IsErr()) {
        return valid;
    }

    auto content = SerializeProjectManifest(project);
    if (content.IsErr()) {
        return Result<void>::Err(std::move(content).TakeError());
    }

    return io::WriteTextFileAtomic(manifestPath, content.Unwrap(), "SaveProjectManifest");
}

auto WriteProjectManifestAtomic(const Project& project, const std::filesystem::path& manifestPath)
    -> Result<void> {
    if (manifestPath.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "WriteProjectManifestAtomic: manifestPath must not be empty",
                                 duct::ErrorSubsystem::Core);
    }

    auto valid = ValidateProjectForSave(project);
    if (valid.IsErr()) {
        return valid;
    }

    auto content = SerializeProjectManifest(project);
    if (content.IsErr()) {
        return Result<void>::Err(std::move(content).TakeError());
    }

    return io::WriteTextFileAtomic(manifestPath, content.Unwrap(), "WriteProjectManifestAtomic");
}

auto BuildProjectManifestBytes(const Project& project) -> Result<std::vector<std::byte>> {
    auto valid = ValidateProjectForSave(project);
    if (valid.IsErr()) {
        return Result<std::vector<std::byte>>::Err(std::move(valid).TakeError());
    }
    auto content = SerializeProjectManifest(project);
    if (content.IsErr()) {
        return Result<std::vector<std::byte>>::Err(std::move(content).TakeError());
    }
    const auto& text = content.Unwrap();
    std::vector<std::byte> bytes(text.size());
    std::memcpy(bytes.data(), text.data(), text.size());
    return Result<std::vector<std::byte>>::Ok(std::move(bytes));
}

} // namespace duct::config
