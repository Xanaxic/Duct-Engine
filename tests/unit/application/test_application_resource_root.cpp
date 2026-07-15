#include "engine/application/application.h"
#include "engine/application/create_render_path.h"
#include "engine/application/engine_resources.h"
#include "engine/core/config/engine_config.h"
#include "engine/core/error/error_code.h"
#include "tests/shared/temp_dir.h"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <optional>
#include <string>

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

} // namespace

TEST(ApplicationResourceRootPolicy, BuiltInModesDeclareEngineResourceRequirements) {
    auto scene = duct::app::BuiltInRenderPathRequiresEngineResources("scene");
    ASSERT_TRUE(scene.IsOk()) << scene.GetError().Message();
    EXPECT_TRUE(scene.Unwrap());
}

TEST(ApplicationResourceRootPolicy, NonSceneBuiltInModeCannotChooseAResourceRequirement) {
    for (const std::string mode : {"clear", "triangle", "textured_quad", "missing_mode"}) {
        auto result = duct::app::BuiltInRenderPathRequiresEngineResources(mode);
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

    const std::string overrideRootString = overrideRoot.string();
    duct::app::ApplicationDesc desc;
    desc.engineResourceRoot = overrideRootString.c_str();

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

TEST(ApplicationCreateResourceRoot, RenderingDisabledDoesNotRequireEngineResources) {
    auto temp = MakeTempDir("app_create_rendering_disabled_no_resources");

    duct::app::ApplicationDesc desc;
    const std::string missingConfig = temp.Subpath("missing.toml").string();
    desc.configPath = missingConfig.c_str();
    desc.enableRendering = false;

    auto app = duct::app::Application::Create(desc);
    if (app.IsErr() && std::string(app.GetError().Message()).find("Failed to create platform") !=
                           std::string::npos) {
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
    if (appResult.IsErr() &&
        std::string(appResult.GetError().Message()).find("Failed to create platform") !=
            std::string::npos) {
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
            (std::string(appResult.GetError().Message()).find("Failed to create platform") !=
                 std::string::npos ||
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
