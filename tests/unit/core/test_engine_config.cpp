#include "engine/core/config/engine_config.h"
#include "engine/core/error/result.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

using namespace duct::config;

namespace {
auto MakeTempPath(const char* name) -> std::filesystem::path {
    return std::filesystem::temp_directory_path() / name;
}

void WriteFile(const std::filesystem::path& path, const std::string& content) {
    std::ofstream stream(path, std::ios::out | std::ios::trunc);
    stream << content;
}
} // namespace

// Test 1: Default config is safe (all defaults populated)
static void TestDefaultConfig() {
    EngineConfig config;
    assert(config.window.title == "Duct Engine");
    assert(config.window.width == 1280);
    assert(config.window.height == 720);
    assert(config.window.resizable == true);
    assert(config.window.highDpi == true);
    assert(config.rendering.validation == true);
    assert(config.rendering.vsync == "mailbox");
    assert(config.rendering.mode == "clear");
    assert(config.rendering.shaderDir == "shaders");
}

// Test 2: Load from a valid TOML file
static void TestLoadValidConfig() {
    const auto path = MakeTempPath("duct_engine_config_test.toml");
    const char* toml =
        "[window]\n"
        "title = \"Test Window\"\n"
        "width = 1920\n"
        "height = 1080\n"
        "resizable = false\n"
        "high_dpi = false\n"
        "\n"
        "[rendering]\n"
        "clear_color = [0.2, 0.3, 0.4, 1.0]\n"
        "validation = false\n"
        "vsync = \"off\"\n"
        "mode = \"triangle\"\n";
    WriteFile(path, toml);

    auto result = LoadEngineConfig(path.string().c_str());
    assert(result.IsOk());
    auto& config = result.Unwrap();

    assert(config.window.title == "Test Window");
    assert(config.window.width == 1920);
    assert(config.window.height == 1080);
    assert(config.window.resizable == false);
    assert(config.window.highDpi == false);

    assert(config.rendering.validation == false);
    assert(config.rendering.vsync == "off");
    assert(config.rendering.mode == "triangle");
    assert(config.rendering.clearColor.x == 0.2F);
    assert(config.rendering.clearColor.y == 0.3F);
    assert(config.rendering.clearColor.z == 0.4F);
    assert(config.rendering.clearColor.w == 1.0F);

    std::filesystem::remove(path);
}

// Test 3: Missing file returns Ok with defaults
static void TestMissingFile() {
    auto result = LoadEngineConfig("/nonexistent/path/duct_config_test.toml");
    assert(result.IsOk()); // Returns defaults, not an error
    auto& config = result.Unwrap();
    assert(config.window.title == "Duct Engine");
    assert(config.window.width == 1280);
}

// Test 4: Unknown keys are silently ignored
static void TestUnknownKeysIgnored() {
    const auto path = MakeTempPath("duct_engine_config_unknown.toml");
    WriteFile(path,
        "[window]\n"
        "unknown_key = 42\n"
        "width = 800\n"
        "[some_other_section]\n"
        "foo = \"bar\"\n");
    auto result = LoadEngineConfig(path.string().c_str());
    assert(result.IsOk());
    assert(result.Unwrap().window.width == 800); // known key still parsed
    std::filesystem::remove(path);
}

// Test 5: Clear color parsing
static void TestClearColorParsing() {
    const auto path = MakeTempPath("duct_engine_config_color.toml");
    WriteFile(path,
        "[rendering]\n"
        "clear_color = [1.0, 0.0, 0.0, 1.0]\n");
    auto result = LoadEngineConfig(path.string().c_str());
    assert(result.IsOk());
    auto& config = result.Unwrap();
    assert(config.rendering.clearColor.x == 1.0F);
    assert(config.rendering.clearColor.y == 0.0F);
    assert(config.rendering.clearColor.z == 0.0F);
    assert(config.rendering.clearColor.w == 1.0F);
    std::filesystem::remove(path);
}

static void TestMalformedValuesReturnError() {
    const auto path = MakeTempPath("duct_engine_config_malformed.toml");
    WriteFile(path,
        "[window]\n"
        "width = nope\n");
    auto result = LoadEngineConfig(path.string().c_str());
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::FileCorrupted);
    std::filesystem::remove(path);
}

static void TestShaderDirParsing() {
    const auto path = MakeTempPath("duct_engine_config_shader_dir.toml");
    WriteFile(path,
        "[rendering]\n"
        "shader_dir = \"custom_shaders\"\n");
    auto result = LoadEngineConfig(path.string().c_str());
    assert(result.IsOk());
    assert(result.Unwrap().rendering.shaderDir == "custom_shaders");
    std::filesystem::remove(path);
}

static void TestSceneRenderModeParsing() {
    const auto path = MakeTempPath("duct_engine_config_scene_mode.toml");
    WriteFile(path,
        "[rendering]\n"
        "mode = \"scene\"\n");
    auto result = LoadEngineConfig(path.string().c_str());
    assert(result.IsOk());
    assert(result.Unwrap().rendering.mode == "scene");
    std::filesystem::remove(path);
}

static void TestEmptyShaderDirReturnsError() {
    const auto path = MakeTempPath("duct_engine_config_empty_shader_dir.toml");
    WriteFile(path,
        "[rendering]\n"
        "shader_dir = \"\"\n");
    auto result = LoadEngineConfig(path.string().c_str());
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::FileCorrupted);
    std::filesystem::remove(path);
}

static void TestInvalidVsyncReturnsError() {
    const auto path = MakeTempPath("duct_engine_config_bad_vsync.toml");
    WriteFile(path,
        "[rendering]\n"
        "vsync = \"banana\"\n");
    auto result = LoadEngineConfig(path.string().c_str());
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::FileCorrupted);
    std::filesystem::remove(path);
}

int main() {
    TestDefaultConfig();
    TestLoadValidConfig();
    TestMissingFile();
    TestUnknownKeysIgnored();
    TestClearColorParsing();
    TestMalformedValuesReturnError();
    TestInvalidVsyncReturnsError();
    TestShaderDirParsing();
    TestSceneRenderModeParsing();
    TestEmptyShaderDirReturnsError();

    std::printf("All EngineConfig tests passed.\n");
    return 0;
}
