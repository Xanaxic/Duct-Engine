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
    EXPECT_TRUE(result.IsOk()) << result.GetMessage();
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
    auto clear = duct::app::BuiltInRenderPathRequiresEngineResources("clear");
    ASSERT_TRUE(clear.IsOk()) << clear.GetMessage();
    EXPECT_FALSE(clear.Unwrap());

    auto triangle = duct::app::BuiltInRenderPathRequiresEngineResources("triangle");
    ASSERT_TRUE(triangle.IsOk()) << triangle.GetMessage();
    EXPECT_FALSE(triangle.Unwrap());

    auto texturedQuad = duct::app::BuiltInRenderPathRequiresEngineResources("textured_quad");
    ASSERT_TRUE(texturedQuad.IsOk()) << texturedQuad.GetMessage();
    EXPECT_FALSE(texturedQuad.Unwrap());

    auto scene = duct::app::BuiltInRenderPathRequiresEngineResources("scene");
    ASSERT_TRUE(scene.IsOk()) << scene.GetMessage();
    EXPECT_TRUE(scene.Unwrap());
}

TEST(ApplicationResourceRootPolicy, UnknownBuiltInModeCannotChooseAResourceRequirement) {
    auto result = duct::app::BuiltInRenderPathRequiresEngineResources("missing_mode");
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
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
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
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
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(result.Unwrap(), Canonical(resourceRoot));
}

TEST(ApplicationResourceRootPolicy, MissingEngineResourceRootReturnsInvalidPath) {
    auto temp = MakeTempDir("app_resource_root_missing");

    duct::config::EngineConfig config;
    config.resources.engineResourceDir = "missing";

    duct::app::ApplicationDesc desc;
    auto result = duct::app::ResolveEngineResourceRoot(desc, config, temp.Subpath("engine.toml"));
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidPath);
}

TEST(ApplicationCreateResourceRoot, MissingConfigDefaultClearModeDoesNotRequireEngineResources) {
    auto temp = MakeTempDir("app_create_clear_no_resources");

    duct::app::ApplicationDesc desc;
    const std::string missingConfig = temp.Subpath("missing.toml").string();
    desc.configPath = missingConfig.c_str();
    desc.enableRendering = false;

    auto app = duct::app::Application::Create(desc);
    if (app.IsErr() &&
        std::string(app.GetMessage()).find("Failed to create platform") != std::string::npos) {
        GTEST_SKIP() << "No display server; cannot create the Application window.";
    }
    if (app.IsErr() &&
        std::string(app.GetMessage()).find("Failed to create window") != std::string::npos) {
        GTEST_SKIP() << "No display server; cannot create the Application window.";
    }
    ASSERT_TRUE(app.IsOk()) << app.GetMessage();
}

TEST(ApplicationControl, RequestQuitBeforeRunExitsCleanly) {
    auto temp = MakeTempDir("app_control_request_quit");

    duct::app::ApplicationDesc desc;
    const std::string missingConfig = temp.Subpath("missing.toml").string();
    desc.configPath = missingConfig.c_str();
    desc.enableRendering = false;

    auto appResult = duct::app::Application::Create(desc);
    if (appResult.IsErr() &&
        std::string(appResult.GetMessage()).find("Failed to create platform") !=
            std::string::npos) {
        GTEST_SKIP() << "No display server; cannot create the Application window.";
    }
    if (appResult.IsErr() &&
        std::string(appResult.GetMessage()).find("Failed to create window") != std::string::npos) {
        GTEST_SKIP() << "No display server; cannot create the Application window.";
    }
    ASSERT_TRUE(appResult.IsOk()) << appResult.GetMessage();

    auto app = std::move(appResult).Unwrap();
    app.RequestQuit();

    auto run = app.Run();
    EXPECT_TRUE(run.IsOk()) << run.GetMessage();
}

TEST(ApplicationCreateResourceRoot,
     MissingConfigDefaultClearModeWithRenderingDoesNotRequireEngineResources) {
    auto temp = MakeTempDir("app_create_clear_rendering_no_resources");

    duct::app::ApplicationDesc desc;
    const std::string missingConfig = temp.Subpath("missing.toml").string();
    desc.configPath = missingConfig.c_str();

    auto app = duct::app::Application::Create(desc);
    if (app.IsErr()) {
        const std::string message(app.GetMessage());
        if (message.find("Failed to create platform") != std::string::npos ||
            message.find("Failed to create window") != std::string::npos ||
            message.find("Failed to create RHI device") != std::string::npos) {
            GTEST_SKIP() << "No live window/RHI path available: " << message;
        }
    }
    ASSERT_TRUE(app.IsOk()) << app.GetMessage();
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
    EXPECT_EQ(app.GetError(), duct::ErrorCode::InvalidPath);
    EXPECT_NE(std::string(app.GetMessage()).find("Engine resource root is not configured"),
              std::string::npos);
}
