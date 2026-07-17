#include "engine/tools/editor_project/project_template.h"

#include "engine/core/config/project_config.h"
#include "engine/core/error/error_code.h"
#include "engine/core/identity/project_id.h"
#include "engine/core/io/atomic_directory.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/log.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/tools/editor_project/project_template_transaction_internal.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace duct::editor_project {

namespace {

constexpr log::Category kLogCategory{"EditorProject"};

constexpr std::string_view kDefaultEngineConfig = R"(# Duct Engine — Project Configuration
[window]
title = "Duct Engine"
width = 1280
height = 720
resizable = true
high_dpi = true

[rendering]
mode = "scene"
shader_dir = "shaders"
)";

struct ProjectTemplatePreflight {
    std::filesystem::path canonicalParent;
    config::Project project;
    std::vector<std::byte> sceneBlob;
    bool targetExists = false;
};

[[nodiscard]] auto ToUpperAscii(std::string_view value) -> std::string {
    std::string out(value);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
    return out;
}

[[nodiscard]] auto IsReservedWindowsName(std::string_view value) -> bool {
    const auto dot = value.find('.');
    const auto stem = ToUpperAscii(value.substr(0, dot));
    constexpr std::array<std::string_view, 4> kReservedNames{"CON", "PRN", "AUX", "NUL"};
    if (std::find(kReservedNames.begin(), kReservedNames.end(), stem) != kReservedNames.end()) {
        return true;
    }
    return stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) &&
           stem[3] >= '1' && stem[3] <= '9';
}

} // namespace

auto ValidateProjectName(std::string_view projectName) -> Result<void> {
    if (projectName.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "projectName must not be empty",
                                 ErrorSubsystem::Editor);
    }
    if (projectName == "." || projectName == "..") {
        return Result<void>::Err(ErrorCode::InvalidPath, "projectName must not be '.' or '..'",
                                 ErrorSubsystem::Editor);
    }
    if (projectName.front() == ' ' || projectName.back() == ' ' || projectName.back() == '.') {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "projectName must not start or end with whitespace or dot",
                                 ErrorSubsystem::Editor);
    }
    constexpr std::string_view kInvalidChars{"<>:\"/\\|?*"};
    for (const unsigned char ch : projectName) {
        if (ch < 0x20U || kInvalidChars.find(static_cast<char>(ch)) != std::string_view::npos) {
            return Result<void>::Err(ErrorCode::InvalidPath,
                                     "projectName contains characters that are invalid in paths",
                                     ErrorSubsystem::Editor);
        }
    }
    if (IsReservedWindowsName(projectName)) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "projectName is reserved by Windows device names",
                                 ErrorSubsystem::Editor);
    }
    if (auto nativeName = io::PathFromUtf8(projectName); nativeName.IsErr()) {
        return Result<void>::Err(ErrorCode::InvalidPath, "projectName must be valid UTF-8",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

namespace {

[[nodiscard]] auto BuildDefaultSceneBlob() -> Result<std::vector<std::byte>> {
    core::TypeRegistry typeRegistry;
    ecs::World ecsWorld;
    scene::SceneWorld world{ecsWorld};
    scene::SceneSerializer serializer{typeRegistry};
    auto bytes = serializer.Save(world);
    if (bytes.IsErr()) {
        return duct::PropagateError(std::move(bytes).TakeError(), "BuildDefaultSceneBlob");
    }
    return Result<std::vector<std::byte>>::Ok(std::move(bytes).Unwrap());
}

[[nodiscard]] auto ValidateOutputPath(const std::filesystem::path& projectRoot,
                                      const std::filesystem::path& output, std::string_view label)
    -> Result<void> {
    const auto relative = output.lexically_relative(projectRoot);
    if (relative.empty() || relative.is_absolute()) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "CreateProjectFromTemplate: invalid " + std::string(label),
                                 ErrorSubsystem::Editor);
    }
    for (const auto& component : relative) {
        if (component == "..") {
            return Result<void>::Err(ErrorCode::InvalidPath,
                                     "CreateProjectFromTemplate: " + std::string(label) +
                                         " escapes project root",
                                     ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto BuildProject(std::string_view name, core::ProjectId id,
                                const std::filesystem::path& projectRoot)
    -> Result<config::Project> {
    auto projectFileName = io::PathFromUtf8(std::string{name} + ".ductproj");
    if (projectFileName.IsErr()) {
        return duct::PropagateError(std::move(projectFileName).TakeError(), "BuildProject");
    }
    config::Project project;
    project.id = id;
    project.name = name;
    project.projectRoot = projectRoot;
    project.projectPath = projectRoot / std::move(projectFileName).Unwrap();
    project.contentRoot = projectRoot / "Content";
    project.defaultScene = "Scenes/Main.ductscene";
    project.engineConfigPath = projectRoot / "Config" / "engine.toml";
    return Result<config::Project>::Ok(std::move(project));
}

[[nodiscard]] auto PreflightProjectTemplate(const CreateProjectTemplateDesc& desc)
    -> Result<ProjectTemplatePreflight> {
    if (auto validName = ValidateProjectName(desc.projectName); validName.IsErr()) {
        return duct::PropagateError(std::move(validName).TakeError(), "CreateProjectFromTemplate");
    }
    if (desc.targetParentDir.empty()) {
        return Result<ProjectTemplatePreflight>::Err(
            ErrorCode::InvalidPath, "CreateProjectFromTemplate: targetParentDir must not be empty",
            ErrorSubsystem::Editor);
    }

    std::error_code ec;
    const auto parentStatus = std::filesystem::status(desc.targetParentDir, ec);
    if (ec || !std::filesystem::exists(parentStatus)) {
        return Result<ProjectTemplatePreflight>::Err(
            ErrorCode::FileNotFound,
            "CreateProjectFromTemplate: target parent directory does not exist: " +
                desc.targetParentDir.string(),
            ErrorSubsystem::Editor);
    }
    if (!std::filesystem::is_directory(parentStatus)) {
        return Result<ProjectTemplatePreflight>::Err(
            ErrorCode::InvalidPath,
            "CreateProjectFromTemplate: target parent path is not a directory: " +
                desc.targetParentDir.string(),
            ErrorSubsystem::Editor);
    }

    auto canonicalParent = std::filesystem::canonical(desc.targetParentDir, ec);
    if (ec) {
        return Result<ProjectTemplatePreflight>::Err(
            ErrorCode::InvalidPath,
            "CreateProjectFromTemplate: cannot resolve target parent directory: " + ec.message(),
            ErrorSubsystem::Editor);
    }
    auto nativeProjectName = io::PathFromUtf8(desc.projectName);
    if (nativeProjectName.IsErr()) {
        return duct::PropagateError(std::move(nativeProjectName).TakeError(),
                                    "CreateProjectFromTemplate");
    }
    const auto projectRoot = canonicalParent / std::move(nativeProjectName).Unwrap();
    const bool targetExists = std::filesystem::exists(projectRoot, ec);
    if (ec) {
        return Result<ProjectTemplatePreflight>::Err(
            ErrorCode::InvalidPath,
            "CreateProjectFromTemplate: cannot inspect target directory: " + ec.message(),
            ErrorSubsystem::Editor);
    }
    if (targetExists && desc.targetPolicy == CreateProjectTargetPolicy::RequireMissingTarget) {
        return Result<ProjectTemplatePreflight>::Err(
            ErrorCode::AlreadyExists,
            "CreateProjectFromTemplate: target directory already exists: " + projectRoot.string(),
            ErrorSubsystem::Editor);
    }
    if (targetExists) {
        const auto targetStatus = std::filesystem::symlink_status(projectRoot, ec);
        if (ec || !std::filesystem::is_directory(targetStatus)) {
            return Result<ProjectTemplatePreflight>::Err(
                ErrorCode::AlreadyExists,
                "CreateProjectFromTemplate: target path already exists and is not a directory: " +
                    projectRoot.string(),
                ErrorSubsystem::Editor);
        }
        auto it = std::filesystem::directory_iterator(projectRoot, ec);
        if (ec) {
            return Result<ProjectTemplatePreflight>::Err(
                ErrorCode::PermissionDenied,
                "CreateProjectFromTemplate: cannot inspect target directory contents: " +
                    ec.message(),
                ErrorSubsystem::Editor);
        }
        if (it != std::filesystem::directory_iterator{}) {
            return Result<ProjectTemplatePreflight>::Err(
                ErrorCode::AlreadyExists,
                "CreateProjectFromTemplate: target directory exists and is non-empty: " +
                    projectRoot.string(),
                ErrorSubsystem::Editor);
        }
    }

    const auto projectId = core::GenerateProjectIdV4();
    if (projectId.IsNull()) {
        return Result<ProjectTemplatePreflight>::Err(
            ErrorCode::BackendFailure,
            "CreateProjectFromTemplate: GenerateProjectIdV4 returned Null", ErrorSubsystem::Editor);
    }
    auto project = BuildProject(desc.projectName, projectId, projectRoot);
    if (project.IsErr()) {
        return Result<ProjectTemplatePreflight>::Err(std::move(project).TakeError());
    }
    auto projectValue = std::move(project).Unwrap();
    constexpr std::array<std::string_view, 5> kOutputLabels{
        "manifest", "content root", "default scene", "engine config", "editor state directory"};
    const std::array outputPaths{projectValue.projectPath, projectValue.contentRoot,
                                 projectValue.contentRoot / projectValue.defaultScene,
                                 projectValue.engineConfigPath,
                                 projectValue.projectRoot / ".duct" / "editor"};
    for (std::size_t index = 0; index < outputPaths.size(); ++index) {
        auto valid = ValidateOutputPath(projectRoot, outputPaths[index], kOutputLabels[index]);
        if (valid.IsErr()) {
            return Result<ProjectTemplatePreflight>::Err(std::move(valid).TakeError());
        }
    }

    auto sceneBlob = BuildDefaultSceneBlob();
    if (sceneBlob.IsErr()) {
        return duct::PropagateError(std::move(sceneBlob).TakeError(), "CreateProjectFromTemplate");
    }
    return Result<ProjectTemplatePreflight>::Ok(ProjectTemplatePreflight{
        .canonicalParent = std::move(canonicalParent),
        .project = std::move(projectValue),
        .sceneBlob = std::move(sceneBlob).Unwrap(),
        .targetExists = targetExists,
    });
}

[[nodiscard]] auto RunPhase(const detail::CreateProjectTemplateFaultInjector& injector,
                            detail::CreateProjectTemplatePhase phase) -> Result<void> {
    if (!injector) {
        return Result<void>::Ok();
    }
    return injector(phase);
}

[[nodiscard]] auto VerifyStagedProject(const config::Project& expected,
                                       const std::filesystem::path& workingRoot,
                                       const std::filesystem::path& manifestPath) -> Result<void> {
    auto loaded = config::LoadProject(manifestPath);
    if (loaded.IsErr()) {
        return duct::PropagateError(std::move(loaded).TakeError(),
                                    "CreateProjectFromTemplate: staged LoadProject verification");
    }
    const auto& value = loaded.Unwrap();
    if (value.id != expected.id || value.name != expected.name ||
        value.defaultScene != expected.defaultScene || value.projectRoot != workingRoot ||
        value.contentRoot != workingRoot / "Content" ||
        value.engineConfigPath != workingRoot / "Config" / "engine.toml") {
        return Result<void>::Err(
            ErrorCode::FileCorrupted,
            "CreateProjectFromTemplate: staged project verification did not match expected state",
            ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto GenerateProjectFiles(const config::Project& project,
                                        const std::filesystem::path& workingRoot,
                                        const std::vector<std::byte>& sceneBlob,
                                        const detail::CreateProjectTemplateFaultInjector& injector)
    -> Result<void> {
    auto phase = RunPhase(injector, detail::CreateProjectTemplatePhase::DirectoryTree);
    if (phase.IsErr()) {
        return phase;
    }

    std::error_code ec;
    std::filesystem::create_directories(workingRoot / "Content" / "Scenes", ec);
    if (ec) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "CreateProjectFromTemplate: cannot create Content/Scenes: " +
                                     ec.message(),
                                 ErrorSubsystem::Editor);
    }
    std::filesystem::create_directories(workingRoot / "Config", ec);
    if (ec) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "CreateProjectFromTemplate: cannot create Config: " + ec.message(),
                                 ErrorSubsystem::Editor);
    }
    std::filesystem::create_directories(workingRoot / ".duct" / "editor", ec);
    if (ec) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "CreateProjectFromTemplate: cannot create .duct/editor: " +
                                     ec.message(),
                                 ErrorSubsystem::Editor);
    }

    phase = RunPhase(injector, detail::CreateProjectTemplatePhase::SceneWrite);
    if (phase.IsErr()) {
        return phase;
    }
    auto sceneWrite =
        io::WriteBinaryFileAtomic(workingRoot / "Content" / "Scenes" / "Main.ductscene", sceneBlob,
                                  "CreateProjectFromTemplate scene");
    if (sceneWrite.IsErr()) {
        return duct::PropagateError(std::move(sceneWrite).TakeError(),
                                    "CreateProjectFromTemplate: scene write");
    }

    phase = RunPhase(injector, detail::CreateProjectTemplatePhase::EngineConfigWrite);
    if (phase.IsErr()) {
        return phase;
    }
    auto configWrite =
        io::WriteTextFileAtomic(workingRoot / "Config" / "engine.toml", kDefaultEngineConfig,
                                "CreateProjectFromTemplate engine.toml");
    if (configWrite.IsErr()) {
        return duct::PropagateError(std::move(configWrite).TakeError(),
                                    "CreateProjectFromTemplate: engine.toml write");
    }

    phase = RunPhase(injector, detail::CreateProjectTemplatePhase::ManifestWrite);
    if (phase.IsErr()) {
        return phase;
    }
    const auto manifestPath = workingRoot / project.projectPath.filename();
    auto manifestWrite = config::WriteProjectManifestAtomic(project, manifestPath);
    if (manifestWrite.IsErr()) {
        return duct::PropagateError(std::move(manifestWrite).TakeError(),
                                    "CreateProjectFromTemplate: manifest write");
    }

    phase = RunPhase(injector, detail::CreateProjectTemplatePhase::Verify);
    if (phase.IsErr()) {
        return phase;
    }
    return VerifyStagedProject(project, workingRoot, manifestPath);
}

[[nodiscard]] auto CleanupOwnedStaging(const std::filesystem::path& staging,
                                       const detail::CreateProjectTemplateFaultInjector& injector)
    -> Result<void> {
    auto phase = RunPhase(injector, detail::CreateProjectTemplatePhase::Cleanup);
    if (phase.IsErr()) {
        return phase;
    }
    std::error_code ec;
    std::filesystem::remove_all(staging, ec);
    if (ec) {
        return Result<void>::Err(ErrorCode::PermissionDenied,
                                 "CreateProjectFromTemplate: cannot remove owned staging " +
                                     staging.string() + ": " + ec.message(),
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto CleanupLegacyEntries(const config::Project& project,
                                        const detail::CreateProjectTemplateFaultInjector& injector)
    -> Result<void> {
    auto phase = RunPhase(injector, detail::CreateProjectTemplatePhase::Cleanup);
    if (phase.IsErr()) {
        return phase;
    }
    const std::array paths{
        project.projectPath,
        project.engineConfigPath,
        project.contentRoot / project.defaultScene,
        project.projectRoot / ".duct" / "editor",
        project.projectRoot / ".duct",
        project.projectRoot / "Config",
        project.projectRoot / "Content" / "Scenes",
        project.projectRoot / "Content",
    };
    for (const auto& path : paths) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
        if (ec) {
            return Result<void>::Err(
                ErrorCode::PermissionDenied,
                "CreateProjectFromTemplate: cannot remove legacy-owned entry " + path.string() +
                    ": " + ec.message(),
                ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto AttachCleanupError(Error primary, Result<void> cleanup, std::string context)
    -> Error {
    if (cleanup.IsErr()) {
        primary = std::move(primary).WithRelated(
            std::move(cleanup).TakeError().WithContext(std::move(context)));
    }
    return primary;
}

[[nodiscard]] auto
CreateUsingOwnedStaging(ProjectTemplatePreflight preflight,
                        const detail::CreateProjectTemplateFaultInjector& injector)
    -> Result<config::Project> {
    const auto staging =
        preflight.canonicalParent / (std::string(detail::kProjectTemplateStagingPrefix) +
                                     core::FormatGuid(preflight.project.id));
    std::error_code ec;
    const bool created = std::filesystem::create_directory(staging, ec);
    if (ec || !created) {
        return Result<config::Project>::Err(
            ec ? ErrorCode::InvalidPath : ErrorCode::AlreadyExists,
            "CreateProjectFromTemplate: cannot create unique staging directory: " +
                (ec ? ec.message() : staging.string()),
            ErrorSubsystem::Editor);
    }

    auto generated =
        GenerateProjectFiles(preflight.project, staging, preflight.sceneBlob, injector);
    if (generated.IsErr()) {
        auto primary = std::move(generated).TakeError();
        return Result<config::Project>::Err(
            AttachCleanupError(std::move(primary), CleanupOwnedStaging(staging, injector),
                               "CreateProjectFromTemplate: staging cleanup"));
    }

    auto commitPhase = RunPhase(injector, detail::CreateProjectTemplatePhase::CommitRename);
    if (commitPhase.IsErr()) {
        auto primary = std::move(commitPhase).TakeError();
        return Result<config::Project>::Err(
            AttachCleanupError(std::move(primary), CleanupOwnedStaging(staging, injector),
                               "CreateProjectFromTemplate: staging cleanup"));
    }
    auto committed = io::RenameDirectoryNoReplace(staging, preflight.project.projectRoot);
    if (committed.IsErr()) {
        auto primary = std::move(committed).TakeError().WithContext(
            "CreateProjectFromTemplate: atomic directory commit");
        return Result<config::Project>::Err(
            AttachCleanupError(std::move(primary), CleanupOwnedStaging(staging, injector),
                               "CreateProjectFromTemplate: staging cleanup"));
    }

    // The rename above is the only commit point. No fallible filesystem operation may follow it.
    return Result<config::Project>::Ok(std::move(preflight.project));
}

[[nodiscard]] auto
CreateInExistingEmptyLegacyDirectory(ProjectTemplatePreflight preflight,
                                     const detail::CreateProjectTemplateFaultInjector& injector)
    -> Result<config::Project> {
    const auto rootText = preflight.project.projectRoot.string();
    DUCT_LOG_WARN(kLogCategory,
                  "Creating inside a pre-existing empty directory uses the legacy non-atomic "
                  "policy: %s",
                  rootText.c_str());
    auto generated = GenerateProjectFiles(preflight.project, preflight.project.projectRoot,
                                          preflight.sceneBlob, injector);
    if (generated.IsErr()) {
        auto primary = std::move(generated).TakeError();
        return Result<config::Project>::Err(AttachCleanupError(
            std::move(primary), CleanupLegacyEntries(preflight.project, injector),
            "CreateProjectFromTemplate: legacy cleanup"));
    }
    return Result<config::Project>::Ok(std::move(preflight.project));
}

} // namespace

namespace detail {

auto CreateProjectFromTemplateWithFaultInjection(
    const CreateProjectTemplateDesc& desc, const CreateProjectTemplateFaultInjector& faultInjector)
    -> Result<config::Project> {
    auto preflight = PreflightProjectTemplate(desc);
    if (preflight.IsErr()) {
        return Result<config::Project>::Err(std::move(preflight).TakeError());
    }
    auto value = std::move(preflight).Unwrap();
    if (value.targetExists) {
        return CreateInExistingEmptyLegacyDirectory(std::move(value), faultInjector);
    }
    return CreateUsingOwnedStaging(std::move(value), faultInjector);
}

} // namespace detail

auto CreateProjectFromTemplate(const CreateProjectTemplateDesc& desc) -> Result<config::Project> {
    return detail::CreateProjectFromTemplateWithFaultInjection(desc, {});
}

} // namespace duct::editor_project
