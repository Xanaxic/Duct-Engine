#include "engine/core/config/engine_config.h"
#include "engine/core/error/result.h"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <iterator>
#include <string>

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
TEST(EngineConfig, DefaultConfig) {
    EngineConfig config;
    EXPECT_TRUE(config.window.title == "Duct Engine");
    EXPECT_TRUE(config.window.width == 1280);
    EXPECT_TRUE(config.window.height == 720);
    EXPECT_TRUE(config.window.resizable == true);
    EXPECT_TRUE(config.window.highDpi == true);
    EXPECT_EQ(config.rendering.backend, RenderingBackend::Vulkan);
    EXPECT_EQ(config.rendering.validationPolicy, RenderingValidationPolicy::Optional);
    EXPECT_TRUE(config.rendering.gpuBasedValidation);
    EXPECT_TRUE(config.rendering.vsync == "mailbox");
    EXPECT_TRUE(config.rendering.mode == "scene");
    EXPECT_TRUE(config.rendering.shaderDir.empty());
    EXPECT_TRUE(config.resources.engineResourceDir.empty());
}

// Test 2: Load from a valid TOML file
TEST(EngineConfig, LoadValidConfig) {
    const auto path = MakeTempPath("duct_engine_config_test.toml");
    const char* toml = "[window]\n"
                       "title = \"Test Window\"\n"
                       "width = 1920\n"
                       "height = 1080\n"
                       "resizable = false\n"
                       "high_dpi = false\n"
                       "\n"
                       "[rendering]\n"
                       "backend = \"d3d12\"\n"
                       "clear_color = [0.2, 0.3, 0.4, 1.0]\n"
                       "validation = false\n"
                       "vsync = \"off\"\n"
                       "mode = \"scene\"\n";
    WriteFile(path, toml);

    auto result = LoadEngineConfig(path);
    ASSERT_TRUE(result.IsOk());
    auto& config = result.Unwrap();

    EXPECT_TRUE(config.window.title == "Test Window");
    EXPECT_TRUE(config.window.width == 1920);
    EXPECT_TRUE(config.window.height == 1080);
    EXPECT_TRUE(config.window.resizable == false);
    EXPECT_TRUE(config.window.highDpi == false);
    EXPECT_EQ(config.rendering.backend, RenderingBackend::D3D12);
    EXPECT_EQ(config.rendering.validationPolicy, RenderingValidationPolicy::Disabled);
    EXPECT_TRUE(config.rendering.vsync == "off");
    EXPECT_TRUE(config.rendering.mode == "scene");
    EXPECT_TRUE(config.rendering.clearColor.x == 0.2F);
    EXPECT_TRUE(config.rendering.clearColor.y == 0.3F);
    EXPECT_TRUE(config.rendering.clearColor.z == 0.4F);
    EXPECT_TRUE(config.rendering.clearColor.w == 1.0F);
    std::filesystem::remove(path);
}

// Test 3: Missing file returns Ok with defaults
TEST(EngineConfig, MissingFile) {
    auto result =
        LoadEngineConfig(std::filesystem::path{"/nonexistent/path/duct_config_test.toml"});
    ASSERT_TRUE(result.IsOk()); // Returns defaults, not an error
    auto& config = result.Unwrap();
    EXPECT_TRUE(config.window.title == "Duct Engine");
    EXPECT_TRUE(config.window.width == 1280);
}

// Test 4: Unknown keys do not affect supported settings
TEST(EngineConfig, UnknownKeysIgnored) {
    const auto path = MakeTempPath("duct_engine_config_unknown.toml");
    WriteFile(path, "[window]\n"
                    "unknown_key = 42\n"
                    "width = 800\n"
                    "[some_other_section]\n"
                    "foo = \"bar\"\n");
    auto result = LoadEngineConfig(path);
    ASSERT_TRUE(result.IsOk());
    EXPECT_TRUE(result.Unwrap().window.width == 800); // known key still parsed
    std::filesystem::remove(path);
}

TEST(EngineConfig, RejectsInvalidRuntimeStartupCameraIdentity) {
    const auto path = MakeTempPath("duct_engine_config_runtime_camera_id.toml");
    WriteFile(path, "[runtime]\nstartup_camera = \"Interior Camera\"\n");
    const auto result = LoadEngineConfig(path);
    std::filesystem::remove(path);
    EXPECT_TRUE(result.IsErr());
}

TEST(EngineConfig, RejectsNonFiniteRuntimeProjection) {
    const auto path = MakeTempPath("duct_engine_config_runtime_camera_projection.toml");
    WriteFile(path, "[runtime]\nfov_y_degrees = nan\n");
    const auto result = LoadEngineConfig(path);
    std::filesystem::remove(path);
    EXPECT_TRUE(result.IsErr());
}

// Test 5: Clear color parsing
TEST(EngineConfig, ClearColorParsing) {
    const auto path = MakeTempPath("duct_engine_config_color.toml");
    WriteFile(path, "[rendering]\n"
                    "clear_color = [1.0, 0.0, 0.0, 1.0]\n");
    auto result = LoadEngineConfig(path);
    ASSERT_TRUE(result.IsOk());
    auto& config = result.Unwrap();
    EXPECT_TRUE(config.rendering.clearColor.x == 1.0F);
    EXPECT_TRUE(config.rendering.clearColor.y == 0.0F);
    EXPECT_TRUE(config.rendering.clearColor.z == 0.0F);
    EXPECT_TRUE(config.rendering.clearColor.w == 1.0F);
    std::filesystem::remove(path);
}

TEST(EngineConfig, RenderingBackendParsingIsAdditiveAndCaseNormalized) {
    const auto path = MakeTempPath("duct_engine_config_backend.toml");

    WriteFile(path, "[rendering]\nmode = \"scene\"\n");
    auto legacyResult = LoadEngineConfig(path);
    ASSERT_TRUE(legacyResult.IsOk());
    EXPECT_EQ(legacyResult.Unwrap().rendering.backend, RenderingBackend::Vulkan);

    WriteFile(path, "[rendering]\nbackend = \"VULKAN\"\n");
    auto vulkanResult = LoadEngineConfig(path);
    ASSERT_TRUE(vulkanResult.IsOk());
    EXPECT_EQ(vulkanResult.Unwrap().rendering.backend, RenderingBackend::Vulkan);

    WriteFile(path, "[rendering]\nbackend = \"D3D12\"\n");
    auto d3d12Result = LoadEngineConfig(path);
    ASSERT_TRUE(d3d12Result.IsOk());
    EXPECT_EQ(d3d12Result.Unwrap().rendering.backend, RenderingBackend::D3D12);

    std::filesystem::remove(path);
}

TEST(EngineConfig, UnknownRenderingBackendFailsClosed) {
    const auto path = MakeTempPath("duct_engine_config_unknown_backend.toml");
    WriteFile(path, "[rendering]\nbackend = \"metal\"\n");

    auto result = LoadEngineConfig(path);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::FileCorrupted);
    std::filesystem::remove(path);
}

TEST(EngineConfig, RejectsInvalidProjectAntiAliasingSettings) {
    const auto path = MakeTempPath("duct_engine_config_invalid_anti_aliasing.toml");
    for (const auto* line :
         {"anti_aliasing = \"fxaa\"", "taa_sharpness = -0.01", "taa_sharpness = 1.01",
          "taa_sharpness = nan", "texture_mip_bias = -1.01", "texture_mip_bias = 0.01",
          "texture_mip_bias = inf"}) {
        WriteFile(path, std::string{"[rendering]\n"} + line + "\n");
        const auto result = LoadEngineConfig(path);
        EXPECT_TRUE(result.IsErr()) << line;
        if (result.IsErr())
            EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::FileCorrupted) << line;
    }
    std::filesystem::remove(path);
}

TEST(EngineConfig, ProjectAntiAliasingHasAdditiveDefaultsAndAcceptsEndpoints) {
    const auto path = MakeTempPath("duct_engine_config_anti_aliasing.toml");
    WriteFile(path, "[rendering]\nmode = \"scene\"\n");
    const auto defaults = LoadEngineConfig(path);
    ASSERT_TRUE(defaults.IsOk());
    EXPECT_EQ(defaults.Unwrap().rendering.antiAliasing, AntiAliasingMode::Off);
    EXPECT_FLOAT_EQ(defaults.Unwrap().rendering.taaSharpness, .30F);
    EXPECT_FLOAT_EQ(defaults.Unwrap().rendering.textureMipBias, -.50F);
    for (bool maximum : {false, true}) {
        WriteFile(path, maximum ? "[rendering]\nanti_aliasing = \"TaA\"\n"
                                  "taa_sharpness = 1\ntexture_mip_bias = 0\n"
                                : "[rendering]\nanti_aliasing = \"OfF\"\n"
                                  "taa_sharpness = 0\ntexture_mip_bias = -1\n");
        const auto config = LoadEngineConfig(path);
        ASSERT_TRUE(config.IsOk());
        EXPECT_EQ(config.Unwrap().rendering.antiAliasing,
                  maximum ? AntiAliasingMode::TAA : AntiAliasingMode::Off);
        EXPECT_FLOAT_EQ(config.Unwrap().rendering.taaSharpness, maximum ? 1.F : 0.F);
        EXPECT_FLOAT_EQ(config.Unwrap().rendering.textureMipBias, maximum ? 0.F : -1.F);
    }
    std::filesystem::remove(path);
}

TEST(EngineConfig, RenderingUpdatePreservesCommentsAndUnmanagedBytes) {
    const auto path = MakeTempPath("duct_engine_config_rendering_update.toml");
    const std::string prefix = "# Project configuration\r\n[window]\r\nwidth = 800\r\n"
                               "[extension]\r\nnote = \"\"\"\r\n[rendering]\r\n"
                               "backend = example\r\n\"\"\"\r\n"
                               "[rendering] # renderer\r\n";
    const std::string tail = "[simulation]\r\ntick_rate = 120\r\n"
                             "[resources]\r\nengine_resource_dir = \"assets\"\r\n"
                             "[runtime]\r\nasset_manifest = \"game.ductmanifest\"\r\n"
                             "[extension.ui]\r\nbackend = 'not # a comment'";
    const std::string initial = prefix +
                                "  backend = \"vulkan\"  # selected device\r\n"
                                "extra = [\r\n  [1, 2],\r\n  [3, 4],\r\n]\r\n" +
                                tail;
    std::ofstream(path, std::ios::binary) << initial;
    const auto bytes = [&] {
        std::ifstream file(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>{file}, {});
    };

    RenderingConfig settings;
    settings.backend = RenderingBackend::D3D12;
    settings.vsync = "ON";
    settings.antiAliasing = AntiAliasingMode::TAA;
    settings.taaSharpness = .625F;
    settings.textureMipBias = -.75F;
    const auto updated = UpdateEngineConfigRenderingAtomic(path, settings);
    ASSERT_TRUE(updated.IsOk()) << updated.GetError().Message();
    const auto expected = prefix +
                          "  backend = \"d3d12\"  # selected device\r\n"
                          "extra = [\r\n  [1, 2],\r\n  [3, 4],\r\n]\r\n"
                          "vsync = \"on\"\r\nanti_aliasing = \"taa\"\r\n"
                          "taa_sharpness = 0.625\r\ntexture_mip_bias = -0.75\r\n" +
                          tail;
    EXPECT_EQ(bytes(), expected);
    const auto reloaded = LoadEngineConfig(path);
    ASSERT_TRUE(reloaded.IsOk()) << reloaded.GetError().Message();
    EXPECT_EQ(reloaded.Unwrap().rendering.antiAliasing, settings.antiAliasing);
    EXPECT_FLOAT_EQ(reloaded.Unwrap().rendering.taaSharpness, settings.taaSharpness);
    EXPECT_FLOAT_EQ(reloaded.Unwrap().rendering.textureMipBias, settings.textureMipBias);
    settings.textureMipBias = 1.F;
    const auto rejected = UpdateEngineConfigRenderingAtomic(path, settings);
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(bytes(), expected);
    std::filesystem::remove(path);
}

TEST(EngineConfig, RenderingUpdateCreatesMinimalConfigWhenMissing) {
    const auto path = MakeTempPath("duct_engine_config_new_rendering_update.toml");
    std::filesystem::remove(path);
    auto written = UpdateEngineConfigRenderingAtomic(path, {});
    ASSERT_TRUE(written.IsOk()) << written.GetError().Message();
    const auto loaded = LoadEngineConfig(path);
    ASSERT_TRUE(loaded.IsOk());
    EXPECT_EQ(loaded.Unwrap().rendering.antiAliasing, AntiAliasingMode::Off);
    EXPECT_FLOAT_EQ(loaded.Unwrap().rendering.taaSharpness, .30F);
    EXPECT_FLOAT_EQ(loaded.Unwrap().rendering.textureMipBias, -.50F);
    std::filesystem::remove(path);
}

TEST(EngineConfig, RenderingValidationPolicySupportsCanonicalAndLegacyForms) {
    const auto path = MakeTempPath("duct_engine_config_validation_policy.toml");

    WriteFile(path, "[rendering]\nvalidation = \"required\"\n");
    auto required = LoadEngineConfig(path);
    ASSERT_TRUE(required.IsOk()) << required.GetError().Message();
    EXPECT_EQ(required.Unwrap().rendering.validationPolicy, RenderingValidationPolicy::Required);

    WriteFile(path, "[rendering]\nvalidation = \"OPTIONAL\"\n");
    auto optional = LoadEngineConfig(path);
    ASSERT_TRUE(optional.IsOk()) << optional.GetError().Message();
    EXPECT_EQ(optional.Unwrap().rendering.validationPolicy, RenderingValidationPolicy::Optional);

    WriteFile(path, "[rendering]\nvalidation = true\n");
    auto legacyEnabled = LoadEngineConfig(path);
    ASSERT_TRUE(legacyEnabled.IsOk()) << legacyEnabled.GetError().Message();
    EXPECT_EQ(legacyEnabled.Unwrap().rendering.validationPolicy,
              RenderingValidationPolicy::Optional);

    WriteFile(path, "[rendering]\nvalidation = false\n");
    auto legacyDisabled = LoadEngineConfig(path);
    ASSERT_TRUE(legacyDisabled.IsOk()) << legacyDisabled.GetError().Message();
    EXPECT_EQ(legacyDisabled.Unwrap().rendering.validationPolicy,
              RenderingValidationPolicy::Disabled);

    std::filesystem::remove(path);
}

TEST(EngineConfig, UnknownRenderingValidationPolicyFailsClosed) {
    const auto path = MakeTempPath("duct_engine_config_unknown_validation_policy.toml");
    WriteFile(path, "[rendering]\nvalidation = \"sometimes\"\n");

    auto result = LoadEngineConfig(path);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::FileCorrupted);
    std::filesystem::remove(path);
}

TEST(EngineConfig, MalformedRenderingBackendFailsClosed) {
    const auto path = MakeTempPath("duct_engine_config_malformed_backend.toml");
    WriteFile(path, "[rendering]\nbackend = d3d12\n");

    auto result = LoadEngineConfig(path);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::FileCorrupted);
    std::filesystem::remove(path);
}

TEST(EngineConfig, MalformedValuesReturnError) {
    const auto path = MakeTempPath("duct_engine_config_malformed.toml");
    WriteFile(path, "[window]\n"
                    "width = nope\n");
    auto result = LoadEngineConfig(path);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::FileCorrupted);
    std::filesystem::remove(path);
}

TEST(EngineConfig, ShaderDirParsing) {
    const auto path = MakeTempPath("duct_engine_config_shader_dir.toml");
    WriteFile(path, "[rendering]\n"
                    "shader_dir = \"custom_shaders\"\n");
    auto result = LoadEngineConfig(path);
    ASSERT_TRUE(result.IsOk());
    EXPECT_TRUE(result.Unwrap().rendering.shaderDir == "custom_shaders");
    std::filesystem::remove(path);
}

TEST(EngineConfig, SceneRenderModeParsing) {
    const auto path = MakeTempPath("duct_engine_config_scene_mode.toml");
    WriteFile(path, "[rendering]\n"
                    "mode = \"scene\"\n");
    auto result = LoadEngineConfig(path);
    ASSERT_TRUE(result.IsOk());
    EXPECT_TRUE(result.Unwrap().rendering.mode == "scene");
    std::filesystem::remove(path);
}

TEST(EngineConfig, LegacyRenderModesReturnError) {
    const auto path = MakeTempPath("duct_engine_config_legacy_render_mode.toml");
    for (const std::string mode : {"clear", "triangle", "textured_quad"}) {
        WriteFile(path, "[rendering]\nmode = \"" + mode + "\"\n");
        auto result = LoadEngineConfig(path);
        ASSERT_TRUE(result.IsErr()) << mode;
        EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::FileCorrupted);
    }
    std::filesystem::remove(path);
}

TEST(EngineConfig, EmptyShaderDirReturnsError) {
    const auto path = MakeTempPath("duct_engine_config_empty_shader_dir.toml");
    WriteFile(path, "[rendering]\n"
                    "shader_dir = \"\"\n");
    auto result = LoadEngineConfig(path);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::FileCorrupted);
    std::filesystem::remove(path);
}

TEST(EngineConfig, EngineResourceDirParsing) {
    const auto path = MakeTempPath("duct_engine_config_resource_dir.toml");
    WriteFile(path, "[resources]\n"
                    "engine_resource_dir = \"../resources/engine\"\n");
    auto result = LoadEngineConfig(path);
    ASSERT_TRUE(result.IsOk());
    EXPECT_TRUE(result.Unwrap().resources.engineResourceDir == "../resources/engine");
    std::filesystem::remove(path);
}

TEST(EngineConfig, EmptyEngineResourceDirReturnsError) {
    const auto path = MakeTempPath("duct_engine_config_empty_resource_dir.toml");
    WriteFile(path, "[resources]\n"
                    "engine_resource_dir = \"\"\n");
    auto result = LoadEngineConfig(path);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::FileCorrupted);
    std::filesystem::remove(path);
}

TEST(EngineConfig, InvalidVsyncReturnsError) {
    const auto path = MakeTempPath("duct_engine_config_bad_vsync.toml");
    WriteFile(path, "[rendering]\n"
                    "vsync = \"banana\"\n");
    auto result = LoadEngineConfig(path);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::FileCorrupted);
    std::filesystem::remove(path);
}

TEST(EngineConfig, DefaultSimulationTickRate) {
    EngineConfig config;
    EXPECT_EQ(config.simulation.tickRate, 60);
}

TEST(EngineConfig, SimulationTickRateParsing) {
    const auto path = MakeTempPath("duct_engine_config_tick_rate.toml");
    WriteFile(path, "[simulation]\n"
                    "tick_rate = 120\n");
    auto result = LoadEngineConfig(path);
    ASSERT_TRUE(result.IsOk());
    EXPECT_EQ(result.Unwrap().simulation.tickRate, 120);
    std::filesystem::remove(path);
}

TEST(EngineConfig, InvalidTickRateReturnsError) {
    const auto path = MakeTempPath("duct_engine_config_bad_tick_rate.toml");
    WriteFile(path, "[simulation]\n"
                    "tick_rate = 0\n");
    auto result = LoadEngineConfig(path);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::FileCorrupted);
    std::filesystem::remove(path);
}

TEST(EngineConfig, TickRateAboveAccumulatorRangeReturnsError) {
    const auto path = MakeTempPath("duct_engine_config_high_tick_rate.toml");
    WriteFile(path, "[simulation]\n"
                    "tick_rate = 1001\n");
    auto result = LoadEngineConfig(path);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::FileCorrupted);
    std::filesystem::remove(path);
}

TEST(EngineConfig, NativeUnicodeConfigPathLoadsWithoutNarrowRoundTrip) {
    const auto path = std::filesystem::temp_directory_path() /
                      std::filesystem::path{std::u8string{u8"引擎配置🛠.toml"}};
    WriteFile(path, "[window]\ntitle = \"Unicode Config\"\n");

    auto result = LoadEngineConfig(path);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().window.title, "Unicode Config");
    std::filesystem::remove(path);
}
