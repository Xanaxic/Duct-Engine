#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/editor_framework/editor_layout_manager.h"
#include "engine/tools/editor_project/project_template.h"

#include "engine/core/config/project_config.h"
#include "engine/core/error/error_code.h"
#include "engine/core/identity/project_id.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"

#include <imgui.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>

namespace duct::editor_project {

namespace {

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

/// Default scene content — an empty serialized scene. We create a temporary
/// SceneWorld + TypeRegistry + SceneSerializer and save it to get a valid
/// .ductscene blob. An empty scene is a valid default.
[[nodiscard]] auto BuildDefaultSceneBlob() -> Result<std::vector<std::byte>> {
    core::TypeRegistry typeRegistry;
    ecs::World ecsWorld;
    scene::SceneWorld world{ecsWorld};
    scene::SceneSerializer serializer{typeRegistry};
    auto bytes = serializer.Save(world);
    if (bytes.IsErr()) {
        return Result<std::vector<std::byte>>::Err(
            bytes.GetError(), "BuildDefaultSceneBlob: " + std::string(bytes.GetMessage()));
    }
    return Result<std::vector<std::byte>>::Ok(std::move(bytes).Unwrap());
}

[[nodiscard]] auto WriteBinaryFile(const std::filesystem::path& path,
                                   const std::vector<std::byte>& bytes) -> Result<void> {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f.is_open()) {
        return Result<void>::Err(ErrorCode::PermissionDenied,
                                 "WriteBinaryFile: cannot open " + path.string());
    }
    f.write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    f.flush();
    f.close();
    if (!f) {
        return Result<void>::Err(ErrorCode::Unknown,
                                 "WriteBinaryFile: write failed for " + path.string());
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto WriteTextFile(const std::filesystem::path& path, std::string_view content)
    -> Result<void> {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f.is_open()) {
        return Result<void>::Err(ErrorCode::PermissionDenied,
                                 "WriteTextFile: cannot open " + path.string());
    }
    f.write(content.data(), static_cast<std::streamsize>(content.size()));
    f.flush();
    f.close();
    if (!f) {
        return Result<void>::Err(ErrorCode::Unknown,
                                 "WriteTextFile: write failed for " + path.string());
    }
    return Result<void>::Ok();
}

/// Best-effort recursive removal of a directory, ignoring errors (used for
/// cleanup; failures are reported separately).
void RemoveDirBestEffort(const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
}

} // namespace

auto CreateProjectFromTemplate(const CreateProjectTemplateDesc& desc) -> Result<config::Project> {
    if (desc.projectName.empty()) {
        return Result<config::Project>::Err(ErrorCode::InvalidData,
                                            "CreateProjectFromTemplate: projectName must not be empty");
    }
    if (desc.targetParentDir.empty()) {
        return Result<config::Project>::Err(ErrorCode::InvalidPath,
                                            "CreateProjectFromTemplate: targetParentDir must not be empty");
    }

    const auto projectDir = desc.targetParentDir / desc.projectName;
    std::error_code ec;

    // Pre-exists and non-empty -> Err (no overwrite in E6).
    if (std::filesystem::exists(projectDir, ec)) {
        auto it = std::filesystem::directory_iterator(projectDir, ec);
        if (!ec && it != std::filesystem::directory_iterator{}) {
            return Result<config::Project>::Err(
                ErrorCode::AlreadyExists,
                "CreateProjectFromTemplate: target directory exists and is non-empty: " +
                    projectDir.string());
        }
    }

    // Track whether we created the project dir (for cleanup on failure).
    bool createdProjectDir = !std::filesystem::exists(projectDir, ec);

    // 1. Cast ProjectId.
    const auto projectId = core::GenerateProjectIdV4();
    if (projectId.IsNull()) {
        if (createdProjectDir) {
            RemoveDirBestEffort(projectDir);
        }
        return Result<config::Project>::Err(ErrorCode::Unknown,
                                            "CreateProjectFromTemplate: GenerateProjectIdV4 returned Null");
    }

    // 2. Construct config::Project with relative paths (manifest format).
    config::Project project;
    project.id = projectId;
    project.name = desc.projectName;
    project.projectPath = projectDir / (desc.projectName + ".ductproj");
    project.projectRoot = projectDir;
    // Manifest stores relative paths; the writer converts absolute->relative.
    project.contentRoot = projectDir / "Content";
    project.defaultScene = "Scenes/Main.ductscene";
    project.engineConfigPath = projectDir / "Config" / "engine.toml";

    // 3. Create directory tree.
    const auto contentScenesDir = projectDir / "Content" / "Scenes";
    const auto configDir = projectDir / "Config";
    const auto ductEditorDir = projectDir / ".duct" / "editor";

    auto cleanupOnFailure = [&]() {
        if (createdProjectDir) {
            RemoveDirBestEffort(projectDir);
        }
    };

    std::filesystem::create_directories(contentScenesDir, ec);
    if (ec) {
        cleanupOnFailure();
        return Result<config::Project>::Err(
            ErrorCode::InvalidPath,
            "CreateProjectFromTemplate: cannot create directory tree: " + ec.message());
    }
    std::filesystem::create_directories(configDir, ec);
    if (ec) {
        cleanupOnFailure();
        return Result<config::Project>::Err(
            ErrorCode::InvalidPath,
            "CreateProjectFromTemplate: cannot create Config dir: " + ec.message());
    }
    std::filesystem::create_directories(ductEditorDir, ec);
    if (ec) {
        cleanupOnFailure();
        return Result<config::Project>::Err(
            ErrorCode::InvalidPath,
            "CreateProjectFromTemplate: cannot create .duct/editor dir: " + ec.message());
    }

    // 4. Write default scene.
    {
        auto sceneBlob = BuildDefaultSceneBlob();
        if (sceneBlob.IsErr()) {
            if (createdProjectDir) {
                RemoveDirBestEffort(projectDir);
            }
            return Result<config::Project>::Err(
                sceneBlob.GetError(), "CreateProjectFromTemplate: " + std::string(sceneBlob.GetMessage()));
        }
        auto sceneWrite = WriteBinaryFile(contentScenesDir / "Main.ductscene", sceneBlob.Unwrap());
        if (sceneWrite.IsErr()) {
            if (createdProjectDir) {
                RemoveDirBestEffort(projectDir);
            }
            return Result<config::Project>::Err(
                sceneWrite.GetError(),
                "CreateProjectFromTemplate: scene write: " + std::string(sceneWrite.GetMessage()));
        }
    }

    // 5. Write engine.toml.
    {
        auto cfgWrite = WriteTextFile(projectDir / "Config" / "engine.toml", kDefaultEngineConfig);
        if (cfgWrite.IsErr()) {
            if (createdProjectDir) {
                RemoveDirBestEffort(projectDir);
            }
            return Result<config::Project>::Err(
                cfgWrite.GetError(),
                "CreateProjectFromTemplate: engine.toml write: " + std::string(cfgWrite.GetMessage()));
        }
    }

    // 6. Write default_layout.ini via PR 5b LayoutManager.
    {
        // LayoutManager needs a live ImGui context to build the default layout.
        // We create a transient context, apply the default theme source, run
        // DockBuilder, serialize, and tear down — all without a GPU backend.
        IMGUI_CHECKVERSION();
        ImGuiContext* ctx = ImGui::CreateContext();
        if (ctx == nullptr) {
            if (createdProjectDir) {
                RemoveDirBestEffort(projectDir);
            }
            return Result<config::Project>::Err(ErrorCode::Unknown,
                                                "CreateProjectFromTemplate: ImGui::CreateContext failed");
        }
        ImGui::SetCurrentContext(ctx);
        ImGui::GetIO().Fonts->AddFontDefault();
        unsigned char* px = nullptr;
        int w = 0;
        int h = 0;
        ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&px, &w, &h);
        ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(1));
        ImGui::GetIO().DisplaySize = ImVec2(1280.0f, 720.0f);
        ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        // Create the dockspace so DockBuilder has a node to work with.
        ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport());

        editor_framework::EditorLayoutManager layoutMgr;
        // Disable ImGui auto .ini.
        ImGui::GetIO().IniFilename = nullptr;
        // Write the default layout via the LayoutManager (uses the current
        // ImGui ini state, which is the empty default after NewFrame).
        auto layoutWrite = layoutMgr.WriteProjectRecommendedDefaultLayout(projectDir);
        ImGui::EndFrame();
        ImGui::DestroyContext(ctx);
        ImGui::SetCurrentContext(nullptr);

        if (layoutWrite.IsErr()) {
            if (createdProjectDir) {
                RemoveDirBestEffort(projectDir);
            }
            return Result<config::Project>::Err(
                layoutWrite.GetError(),
                "CreateProjectFromTemplate: default_layout.ini write: " +
                    std::string(layoutWrite.GetMessage()));
        }
    }

    // 7. Write .ductproj manifest (last step — manifest success = project valid).
    {
        auto manifestWrite = config::WriteProjectManifestAtomic(project, project.projectPath);
        if (manifestWrite.IsErr()) {
            if (createdProjectDir) {
                RemoveDirBestEffort(projectDir);
            }
            return Result<config::Project>::Err(
                manifestWrite.GetError(),
                "CreateProjectFromTemplate: manifest write: " + std::string(manifestWrite.GetMessage()));
        }
    }

    // 8. Return the constructed project (with absolute resolved paths like LoadProject).
    project.contentRoot = std::filesystem::weakly_canonical(project.contentRoot, ec);
    project.engineConfigPath = std::filesystem::weakly_canonical(project.engineConfigPath, ec);
    project.projectRoot = std::filesystem::weakly_canonical(project.projectRoot, ec);
    project.projectPath = std::filesystem::weakly_canonical(project.projectPath, ec);

    return Result<config::Project>::Ok(std::move(project));
}

} // namespace duct::editor_project
