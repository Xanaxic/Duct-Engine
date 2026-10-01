#include "engine/application/application.h"
#include "engine/application/create_render_path.h"
#include "engine/application/engine_resources.h"
#include "engine/core/config/engine_config.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/core/identity/project_id.h"
#include "engine/core/io/path_codec.h"
#include "engine/platform/platform.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "tests/shared/temp_dir.h"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <optional>
#include <string>
#include <string_view>

namespace {

[[nodiscard]] auto MakeTempDir(std::string_view label) -> duct::tests::TempDir {
    auto result = duct::tests::TempDir::Create(label);
    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
    return std::move(result).Unwrap();
}

void WriteTextFile(const std::filesystem::path& path, std::string_view text) {
    std::ofstream out(path);
    ASSERT_TRUE(out.good()) << "Failed to open " << path;
    out << text;
}

[[nodiscard]] auto Canonical(const std::filesystem::path& path) -> std::filesystem::path {
    std::error_code ec;
    auto canonical = std::filesystem::weakly_canonical(path, ec);
    EXPECT_FALSE(ec) << ec.message();
    return canonical;
}

[[nodiscard]] auto HasErrorContext(const duct::Error& error, std::string_view message) -> bool {
    for (const auto& context : error.Contexts()) {
        if (context.message == message) {
            return true;
        }
    }
    return false;
}

struct TestApplicationProject {
    std::filesystem::path manifestPath;
    duct::core::ProjectId projectId;
};

[[nodiscard]] auto CreateApplicationProject(duct::tests::TempDir& temp) -> TestApplicationProject {
    const auto projectRoot = temp.Path();
    const auto contentRoot = temp.Subpath("Content");
    const auto configPath = temp.Subpath("Config/engine.toml");
    const auto manifestPath = temp.Subpath("Identity.ductproj");
    EXPECT_TRUE(std::filesystem::create_directories(contentRoot));
    EXPECT_TRUE(std::filesystem::create_directories(configPath.parent_path()));
    WriteTextFile(configPath, R"(
[window]
title = "Application Project Identity Test"
width = 64
height = 64

[rendering]
mode = "scene"
)");

    const auto projectId = duct::core::GenerateProjectIdV4();
    duct::config::Project project{
        .id = projectId,
        .name = "IdentityProject",
        .projectPath = manifestPath,
        .projectRoot = projectRoot,
        .contentRoot = contentRoot,
        .defaultScene = "Scenes/start.ductscene",
        .engineConfigPath = configPath,
    };
    auto saved = duct::config::WriteProjectManifestAtomic(project, manifestPath);
    EXPECT_TRUE(saved.IsOk()) << saved.GetError().Message();
    return TestApplicationProject{.manifestPath = manifestPath, .projectId = projectId};
}

} // namespace

TEST(ApplicationResourceRootPolicy, BuiltInModesDeclareEngineResourceRequirements) {
    auto scene = duct::app::RenderPathRequiresEngineResources("scene");
    ASSERT_TRUE(scene.IsOk()) << scene.GetError().Message();
    EXPECT_TRUE(scene.Unwrap());
}

TEST(ApplicationResourceRootPolicy, NonSceneBuiltInModeCannotChooseAResourceRequirement) {
    for (const std::string mode : {"clear", "triangle", "textured_quad", "missing_mode"}) {
        auto result = duct::app::RenderPathRequiresEngineResources(mode);
        ASSERT_TRUE(result.IsErr()) << mode;
        EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    }
}

TEST(ApplicationResourceRootPolicy, ExplicitEngineResourceRootTakesPrecedence) {
    auto temp = MakeTempDir("app_resource_root_override");
    const auto configRoot = temp.Subpath("from_config");
    const auto overrideRoot = temp.Subpath("from_desc");
    ASSERT_TRUE(std::filesystem::create_directories(configRoot));
    ASSERT_TRUE(std::filesystem::create_directories(overrideRoot));

    duct::config::EngineConfig config;
    config.resources.engineResourceDir = "from_config";

    duct::app::ApplicationDesc desc;
    desc.engineResourceRoot = overrideRoot;

    auto result = duct::app::ResolveEngineResourceRoot(desc, config, temp.Subpath("engine.toml"));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap(), Canonical(overrideRoot));
}

TEST(ApplicationResourceRootPolicy, ConfigEngineResourceRootIsRelativeToConfigFile) {
    auto temp = MakeTempDir("app_resource_root_config_relative");
    const auto configDir = temp.Subpath("config");
    const auto resourceRoot = temp.Subpath("resources/engine");
    ASSERT_TRUE(std::filesystem::create_directories(configDir));
    ASSERT_TRUE(std::filesystem::create_directories(resourceRoot));

    duct::config::EngineConfig config;
    config.resources.engineResourceDir = "../resources/engine";

    duct::app::ApplicationDesc desc;
    auto result = duct::app::ResolveEngineResourceRoot(desc, config, configDir / "engine.toml");
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap(), Canonical(resourceRoot));
}

TEST(ApplicationResourceRootPolicy, MissingEngineResourceRootReturnsInvalidPath) {
    auto temp = MakeTempDir("app_resource_root_missing");

    duct::config::EngineConfig config;
    config.resources.engineResourceDir = "missing";

    duct::app::ApplicationDesc desc;
    auto result = duct::app::ResolveEngineResourceRoot(desc, config, temp.Subpath("engine.toml"));
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(ApplicationShaderDirectoryPolicy, EmptyShaderDirUsesCompileTimeRoot) {
    duct::config::EngineConfig config;

    auto result = duct::app::ResolveShaderDirectory(config, "engine.toml");
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap(), DUCT_SHADER_DIR);
}

TEST(ApplicationShaderDirectoryPolicy, ExplicitShaderDirIsRelativeToConfigFile) {
    auto temp = MakeTempDir("app_shader_dir_config_relative");
    const auto configDir = temp.Subpath("config");
    const auto shaderRoot = temp.Subpath("shaders");
    ASSERT_TRUE(std::filesystem::create_directories(configDir));
    ASSERT_TRUE(std::filesystem::create_directories(shaderRoot));
    WriteTextFile(shaderRoot / duct::shader::kPackageManifestName, "");

    duct::config::EngineConfig config;
    config.rendering.shaderDir = "../shaders";

    auto result = duct::app::ResolveShaderDirectory(config, configDir / "engine.toml");
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto resolved = duct::io::PathFromUtf8(result.Unwrap());
    ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    EXPECT_EQ(Canonical(resolved.Unwrap()), Canonical(shaderRoot));
}

TEST(ApplicationShaderDirectoryPolicy, ExplicitShadersLiteralIsConfigRelativeNotCompileTimeRoot) {
    auto temp = MakeTempDir("app_shader_dir_literal_config_relative");
    const auto configDir = temp.Subpath("config");
    const auto shaderRoot = configDir / "shaders";
    ASSERT_TRUE(std::filesystem::create_directories(shaderRoot));
    WriteTextFile(shaderRoot / duct::shader::kPackageManifestName, "");

    duct::config::EngineConfig config;
    config.rendering.shaderDir = "shaders";

    auto result = duct::app::ResolveShaderDirectory(config, configDir / "engine.toml");
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto resolved = duct::io::PathFromUtf8(result.Unwrap());
    ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    const auto resolvedPath = Canonical(resolved.Unwrap());
    EXPECT_EQ(resolvedPath, Canonical(shaderRoot));
    EXPECT_NE(resolvedPath, Canonical(std::filesystem::path(DUCT_SHADER_DIR)));
}

TEST(ApplicationShaderDirectoryPolicy,
     ExplicitShaderDirMissingPackageManifestFailsWithMigrationHint) {
    auto temp = MakeTempDir("app_shader_dir_missing_manifest");
    const auto configDir = temp.Subpath("config");
    const auto shaderRoot = temp.Subpath("shaders");
    ASSERT_TRUE(std::filesystem::create_directories(configDir));
    ASSERT_TRUE(std::filesystem::create_directories(shaderRoot));

    duct::config::EngineConfig config;
    config.rendering.shaderDir = "../shaders";

    auto result = duct::app::ResolveShaderDirectory(config, configDir / "engine.toml");
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
    const std::string_view message = result.GetError().Message();
    EXPECT_NE(message.find(duct::shader::kPackageManifestName), std::string_view::npos);
    EXPECT_NE(message.find("default shader root"), std::string_view::npos);
}

TEST(ApplicationCreateResourceRoot, RenderingDisabledDoesNotRequireEngineResources) {
    auto temp = MakeTempDir("app_create_rendering_disabled_no_resources");

    duct::app::ApplicationDesc desc;
    const std::string missingConfig = temp.Subpath("missing.toml").string();
    desc.configPath = missingConfig.c_str();
    desc.enableRendering = false;

    auto app = duct::app::Application::Create(desc);
    if (app.IsErr() && HasErrorContext(app.GetError(), "Failed to create platform")) {
        GTEST_SKIP() << "No display server; cannot create the Application window.";
    }
    if (app.IsErr() && std::string(app.GetError().Message()).find("Failed to create window") !=
                           std::string::npos) {
        GTEST_SKIP() << "No display server; cannot create the Application window.";
    }
    ASSERT_TRUE(app.IsOk()) << app.GetError().Message();
}

TEST(ApplicationControl, RequestQuitBeforeRunExitsCleanly) {
    auto temp = MakeTempDir("app_control_request_quit");

    duct::app::ApplicationDesc desc;
    const std::string missingConfig = temp.Subpath("missing.toml").string();
    desc.configPath = missingConfig.c_str();
    desc.enableRendering = false;

    auto appResult = duct::app::Application::Create(desc);
    if (appResult.IsErr() && HasErrorContext(appResult.GetError(), "Failed to create platform")) {
        GTEST_SKIP() << "No display server; cannot create the Application window.";
    }
    if (appResult.IsErr() &&
        std::string(appResult.GetError().Message()).find("Failed to create window") !=
            std::string::npos) {
        GTEST_SKIP() << "No display server; cannot create the Application window.";
    }
    ASSERT_TRUE(appResult.IsOk()) << appResult.GetError().Message();

    auto app = std::move(appResult).Unwrap();
    app.RequestQuit();

    auto run = app.Run();
    EXPECT_TRUE(run.IsOk()) << run.GetError().Message();
}

TEST(ApplicationLifecycle, SequentialApplicationsCanCreateRunAndDestroyInOneProcess) {
    auto temp = MakeTempDir("app_lifecycle_sequential_instances");
    const std::string missingConfig = temp.Subpath("missing.toml").string();

    for (int instance = 0; instance < 2; ++instance) {
        duct::app::ApplicationDesc desc;
        desc.configPath = missingConfig.c_str();
        desc.enableRendering = false;

        auto appResult = duct::app::Application::Create(desc);
        if (appResult.IsErr() &&
            (HasErrorContext(appResult.GetError(), "Failed to create platform") ||
             std::string(appResult.GetError().Message()).find("Failed to create window") !=
                 std::string::npos)) {
            GTEST_SKIP() << "No display server; cannot create the Application window.";
        }
        ASSERT_TRUE(appResult.IsOk())
            << "instance " << instance << ": " << appResult.GetError().Message();

        auto application = std::move(appResult).Unwrap();
        application.RequestQuit();
        auto runResult = application.Run();
        ASSERT_TRUE(runResult.IsOk())
            << "instance " << instance << ": " << runResult.GetError().Message();
    }
}

TEST(ApplicationCreateResourceRoot,
     MissingConfigDefaultSceneModeWithRenderingRequiresEngineResources) {
    auto temp = MakeTempDir("app_create_scene_rendering_requires_resources");

    duct::app::ApplicationDesc desc;
    const std::string missingConfig = temp.Subpath("missing.toml").string();
    desc.configPath = missingConfig.c_str();

    auto app = duct::app::Application::Create(desc);
    ASSERT_TRUE(app.IsErr());
    EXPECT_EQ(app.GetError().Code(), duct::ErrorCode::InvalidPath);
    EXPECT_NE(std::string(app.GetError().Message()).find("Engine resource root is not configured"),
              std::string::npos);
}

TEST(ApplicationCreateResourceRoot, SceneModeWithoutEngineResourcesFailsBeforeRhiCreation) {
    auto temp = MakeTempDir("app_create_scene_missing_resources");
    const auto configPath = temp.Subpath("engine.toml");
    WriteTextFile(configPath, R"(
[window]
title = "ApplicationResourceRootTest"
width = 64
height = 64

[rendering]
mode = "scene"
)");

    duct::app::ApplicationDesc desc;
    const std::string configPathString = configPath.string();
    desc.configPath = configPathString.c_str();

    auto app = duct::app::Application::Create(desc);
    ASSERT_TRUE(app.IsErr());
    EXPECT_EQ(app.GetError().Code(), duct::ErrorCode::InvalidPath);
    EXPECT_NE(std::string(app.GetError().Message()).find("Engine resource root is not configured"),
              std::string::npos);
}

TEST(ApplicationProjectIdentity, ExpectedIdentityRequiresProjectPath) {
    duct::app::ApplicationDesc desc;
    desc.expectedProjectId = duct::core::GenerateProjectIdV4();
    desc.enableRendering = false;

    auto app = duct::app::Application::Create(desc);

    ASSERT_TRUE(app.IsErr());
    EXPECT_EQ(app.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(app.GetError().Message().find("expected ProjectId"), std::string_view::npos);
}

TEST(ApplicationProjectIdentity, RejectsNullExpectedIdentity) {
    auto temp = MakeTempDir("app_project_identity_null_expected");
    const auto project = CreateApplicationProject(temp);
    duct::app::ApplicationDesc desc;
    desc.projectPath = project.manifestPath;
    desc.expectedProjectId = duct::core::ProjectId::Null();
    desc.enableRendering = false;

    auto app = duct::app::Application::Create(desc);

    ASSERT_TRUE(app.IsErr());
    EXPECT_EQ(app.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(app.GetError().Message().find("Null"), std::string_view::npos);
}

TEST(ApplicationProjectIdentity, RejectsManifestReplacementBeforePlatformStartup) {
    auto temp = MakeTempDir("app_project_identity_mismatch");
    const auto project = CreateApplicationProject(temp);
    const auto differentId = duct::core::GenerateProjectIdV4();
    ASSERT_NE(project.projectId, differentId);
    duct::app::ApplicationDesc desc;
    desc.projectPath = project.manifestPath;
    desc.expectedProjectId = differentId;
    desc.enableRendering = false;

    auto app = duct::app::Application::Create(desc);

    ASSERT_TRUE(app.IsErr());
    EXPECT_EQ(app.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(app.GetError().Message().find(duct::core::FormatGuid(differentId)),
              std::string_view::npos);
    EXPECT_NE(app.GetError().Message().find(duct::core::FormatGuid(project.projectId)),
              std::string_view::npos);
}

TEST(ApplicationProjectIdentity, MatchingExpectedIdentityContinuesApplicationCreation) {
    auto temp = MakeTempDir("app_project_identity_match");
    const auto project = CreateApplicationProject(temp);
    duct::app::ApplicationDesc desc;
    desc.projectPath = project.manifestPath;
    desc.expectedProjectId = project.projectId;
    desc.enableRendering = false;

    auto app = duct::app::Application::Create(desc);
    if (app.IsErr() &&
        (HasErrorContext(app.GetError(), "Failed to create platform") ||
         app.GetError().Message().find("Failed to create window") != std::string_view::npos)) {
        GTEST_SKIP() << "No display server; identity comparison already passed.";
    }
    ASSERT_TRUE(app.IsOk()) << app.GetError().Message();
}

TEST(ApplicationCreateError, PreservesPlatformFailureOrigin) {
    constexpr auto invalidPreference = static_cast<duct::platform::WindowSystemPreference>(255);

    auto baseline = duct::platform::Platform::Create(duct::platform::InitDesc{
        .windowSystemPreference = invalidPreference,
    });
    ASSERT_TRUE(baseline.IsErr());
    const auto& baselineError = baseline.GetError();

    auto temp = MakeTempDir("app_create_platform_error_origin");
    const std::string missingConfig = temp.Subpath("missing.toml").string();

    duct::app::ApplicationDesc desc;
    desc.configPath = missingConfig.c_str();
    desc.enableRendering = false;
    desc.windowSystemPreference = invalidPreference;

    auto app = duct::app::Application::Create(desc);
    ASSERT_TRUE(app.IsErr());
    const auto& error = app.GetError();

    EXPECT_EQ(error.Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(error.Subsystem(), duct::ErrorSubsystem::Platform);
    EXPECT_EQ(error.Message(), baselineError.Message());
    EXPECT_EQ(std::string_view(error.Origin().file_name()),
              std::string_view(baselineError.Origin().file_name()));
    EXPECT_EQ(error.Origin().line(), baselineError.Origin().line());
    EXPECT_EQ(std::string_view(error.Origin().function_name()),
              std::string_view(baselineError.Origin().function_name()));
    ASSERT_EQ(error.Contexts().size(), baselineError.Contexts().size() + 1U);
    EXPECT_EQ(error.Contexts().back().message, "Failed to create platform");
    EXPECT_NE(
        std::string_view(error.Contexts().back().location.file_name()).find("application.cpp"),
        std::string_view::npos);
}
