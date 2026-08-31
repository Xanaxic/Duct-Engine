#include "engine/ui/editor_framework/editor_debug_draw_list.h"
#include "engine/ui/editor_framework/editor_settings.h"
#include "engine/ui/editor_framework/editor_viewport_camera_tuning.h"

#include "engine/core/math/angle.h"
#include "engine/core/math/epsilon.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>

// ---------------------------------------------------------------------------
// Camera state clamp tests
// ---------------------------------------------------------------------------

TEST(EditorViewportCameraClamp, PitchClampedToMinus89To89Degrees) {
    duct::editor::EditorViewportCameraState cam;

    cam.pitchRadians = duct::math::DegreesToRadians(200.0F);
    duct::editor::ClampCameraState(cam);
    EXPECT_LE(cam.pitchRadians, duct::math::DegreesToRadians(89.0F) + 1e-5F);

    cam.pitchRadians = duct::math::DegreesToRadians(-200.0F);
    duct::editor::ClampCameraState(cam);
    EXPECT_GE(cam.pitchRadians, duct::math::DegreesToRadians(-89.0F) - 1e-5F);
}

TEST(EditorViewportCameraClamp, FovClampedTo20To90Degrees) {
    duct::editor::EditorViewportCameraState cam;

    cam.verticalFovRadians = duct::math::DegreesToRadians(5.0F);
    duct::editor::ClampCameraState(cam);
    EXPECT_GE(cam.verticalFovRadians, duct::math::DegreesToRadians(20.0F) - 1e-5F);

    cam.verticalFovRadians = duct::math::DegreesToRadians(180.0F);
    duct::editor::ClampCameraState(cam);
    EXPECT_LE(cam.verticalFovRadians, duct::math::DegreesToRadians(90.0F) + 1e-5F);
}

TEST(EditorViewportCameraClamp, NearPlaneClampedToPositive) {
    duct::editor::EditorViewportCameraState cam;

    cam.nearPlane = 0.0F;
    duct::editor::ClampCameraState(cam);
    EXPECT_GT(cam.nearPlane, 0.0F);

    cam.nearPlane = -5.0F;
    duct::editor::ClampCameraState(cam);
    EXPECT_GT(cam.nearPlane, 0.0F);
}

TEST(EditorViewportCameraClamp, FarPlaneClampedAboveNearPlane) {
    duct::editor::EditorViewportCameraState cam;
    cam.nearPlane = 0.5F;
    cam.farPlane = 0.1F; // farPlane <= nearPlane
    duct::editor::ClampCameraState(cam);
    EXPECT_GT(cam.farPlane, cam.nearPlane);
}

TEST(EditorViewportCameraClamp, NonFinitePitchResetToZero) {
    duct::editor::EditorViewportCameraState cam;
    cam.pitchRadians = std::numeric_limits<float>::quiet_NaN();
    duct::editor::ClampCameraState(cam);
    EXPECT_TRUE(duct::math::IsFinite(cam.pitchRadians));
}

TEST(EditorViewportCameraClamp, NonFiniteFovResetToDefault) {
    duct::editor::EditorViewportCameraState cam;
    cam.verticalFovRadians = std::numeric_limits<float>::infinity();
    duct::editor::ClampCameraState(cam);
    EXPECT_TRUE(duct::math::IsFinite(cam.verticalFovRadians));
    EXPECT_GE(cam.verticalFovRadians, duct::math::DegreesToRadians(20.0F));
    EXPECT_LE(cam.verticalFovRadians, duct::math::DegreesToRadians(90.0F));
}

// ---------------------------------------------------------------------------
// Camera tuning clamp tests
// ---------------------------------------------------------------------------

TEST(EditorViewportCameraTuningClamp, MoveSpeedClampedToMin) {
    duct::editor::EditorViewportCameraTuning t;
    t.moveSpeed = 0.0F;
    duct::editor::ClampCameraTuning(t);
    EXPECT_GE(t.moveSpeed, t.minMoveSpeed);
    EXPECT_GT(t.moveSpeed, 0.0F);
}

TEST(EditorViewportCameraTuningClamp, MoveSpeedClampedToMax) {
    duct::editor::EditorViewportCameraTuning t;
    t.moveSpeed = 9999.0F;
    duct::editor::ClampCameraTuning(t);
    EXPECT_LE(t.moveSpeed, t.maxMoveSpeed);
}

TEST(EditorViewportCameraTuningClamp, NonFiniteMoveSpeedResetToMin) {
    duct::editor::EditorViewportCameraTuning t;
    t.moveSpeed = std::numeric_limits<float>::quiet_NaN();
    duct::editor::ClampCameraTuning(t);
    EXPECT_TRUE(duct::math::IsFinite(t.moveSpeed));
    EXPECT_GT(t.moveSpeed, 0.0F);
}

TEST(EditorViewportCameraTuningClamp, BoostMultiplierClampedToAtLeastOne) {
    duct::editor::EditorViewportCameraTuning t;
    t.boostMultiplier = 0.5F;
    duct::editor::ClampCameraTuning(t);
    EXPECT_GE(t.boostMultiplier, 1.0F);
}

TEST(EditorViewportCameraTuningClamp, NonFiniteBoostMultiplierResetToOne) {
    duct::editor::EditorViewportCameraTuning t;
    t.boostMultiplier = std::numeric_limits<float>::quiet_NaN();
    duct::editor::ClampCameraTuning(t);
    EXPECT_GE(t.boostMultiplier, 1.0F);
    EXPECT_TRUE(duct::math::IsFinite(t.boostMultiplier));
}

// ---------------------------------------------------------------------------
// Geometric speed adjust tests (spec §2.2 — dy>0 *factor, dy<0 /factor, clamp)
// ---------------------------------------------------------------------------

TEST(EditorViewportSpeedAdjust, WheelUpMultipliesByFactor) {
    duct::editor::EditorViewportCameraTuning t;
    t.moveSpeed = 5.0F;
    t.speedAdjustFactor = 1.15F;
    t.minMoveSpeed = 0.05F;
    t.maxMoveSpeed = 500.0F;

    // Simulate one wheel-up notch (dy > 0).
    t.moveSpeed *= t.speedAdjustFactor;
    t.moveSpeed = std::clamp(t.moveSpeed, t.minMoveSpeed, t.maxMoveSpeed);

    EXPECT_NEAR(t.moveSpeed, 5.0F * 1.15F, 1e-4F);
    EXPECT_LE(t.moveSpeed, t.maxMoveSpeed);
}

TEST(EditorViewportSpeedAdjust, WheelDownDividesByFactor) {
    duct::editor::EditorViewportCameraTuning t;
    t.moveSpeed = 5.0F;
    t.speedAdjustFactor = 1.15F;
    t.minMoveSpeed = 0.05F;
    t.maxMoveSpeed = 500.0F;

    // Simulate one wheel-down notch (dy < 0).
    t.moveSpeed /= t.speedAdjustFactor;
    t.moveSpeed = std::clamp(t.moveSpeed, t.minMoveSpeed, t.maxMoveSpeed);

    EXPECT_NEAR(t.moveSpeed, 5.0F / 1.15F, 1e-3F);
    EXPECT_GE(t.moveSpeed, t.minMoveSpeed);
}

TEST(EditorViewportSpeedAdjust, ClampAtMaxOnManyWheelUp) {
    duct::editor::EditorViewportCameraTuning t;
    t.moveSpeed = 400.0F;
    t.speedAdjustFactor = 1.15F;
    t.minMoveSpeed = 0.05F;
    t.maxMoveSpeed = 500.0F;

    for (int i = 0; i < 100; ++i) {
        t.moveSpeed *= t.speedAdjustFactor;
        t.moveSpeed = std::clamp(t.moveSpeed, t.minMoveSpeed, t.maxMoveSpeed);
    }
    EXPECT_EQ(t.moveSpeed, t.maxMoveSpeed);
}

TEST(EditorViewportSpeedAdjust, ClampAtMinOnManyWheelDown) {
    duct::editor::EditorViewportCameraTuning t;
    t.moveSpeed = 0.1F;
    t.speedAdjustFactor = 1.15F;
    t.minMoveSpeed = 0.05F;
    t.maxMoveSpeed = 500.0F;

    for (int i = 0; i < 100; ++i) {
        t.moveSpeed /= t.speedAdjustFactor;
        t.moveSpeed = std::clamp(t.moveSpeed, t.minMoveSpeed, t.maxMoveSpeed);
    }
    EXPECT_EQ(t.moveSpeed, t.minMoveSpeed);
}

TEST(EditorViewportSpeedAdjust, MultiNotchAccumulationIsGeometric) {
    duct::editor::EditorViewportCameraTuning t;
    t.moveSpeed = 5.0F;
    t.speedAdjustFactor = 1.15F;
    t.minMoveSpeed = 0.05F;
    t.maxMoveSpeed = 500.0F;

    // 3 notches up → expected = 5 * 1.15^3
    const float expected = 5.0F * 1.15F * 1.15F * 1.15F;
    for (int i = 0; i < 3; ++i) {
        t.moveSpeed *= t.speedAdjustFactor;
        t.moveSpeed = std::clamp(t.moveSpeed, t.minMoveSpeed, t.maxMoveSpeed);
    }
    EXPECT_NEAR(t.moveSpeed, expected, 1e-3F);
}

// ---------------------------------------------------------------------------
// EditorDebugDrawList tests
// ---------------------------------------------------------------------------

TEST(EditorDebugDrawList, AddLineProducesTwoVertices) {
    duct::editor::EditorDebugDrawList dl;
    dl.AddLine({0.0F, 0.0F, 0.0F}, {1.0F, 0.0F, 0.0F}, {1.0F, 0.0F, 0.0F, 1.0F});
    EXPECT_EQ(dl.VertexCount(), 2U);
    EXPECT_EQ(dl.LineCount(), 1U);
}

TEST(EditorDebugDrawList, ClearRemovesAllVertices) {
    duct::editor::EditorDebugDrawList dl;
    dl.AddLine({0.0F, 0.0F, 0.0F}, {1.0F, 0.0F, 0.0F}, {1.0F, 1.0F, 1.0F, 1.0F});
    dl.Clear();
    EXPECT_EQ(dl.VertexCount(), 0U);
    EXPECT_EQ(dl.LineCount(), 0U);
}

TEST(EditorDebugDrawList, AddGridXZVertexCountMatchesFormula) {
    duct::editor::EditorDebugDrawList dl;
    const std::int32_t halfCount = 10;
    // Expected: (2 * halfCount + 1) lines along X + same along Z = 2*(21) = 42 lines
    // Each line = 2 vertices → 84 vertices.
    dl.AddGridXZ(1.0F, halfCount, {0.3F, 0.3F, 0.3F, 1.0F}, // minor
                 {0.5F, 0.5F, 0.5F, 1.0F},                  // major
                 {1.0F, 0.0F, 0.0F, 1.0F},                  // axis X
                 {0.0F, 0.0F, 1.0F, 1.0F});                 // axis Z
    const std::size_t expectedLines = static_cast<std::size_t>(2 * (2 * halfCount + 1));
    EXPECT_EQ(dl.LineCount(), expectedLines);
    EXPECT_EQ(dl.VertexCount(), expectedLines * 2U);
}

TEST(EditorDebugDrawList, AddGridXZZeroHalfCountProducesNoLines) {
    duct::editor::EditorDebugDrawList dl;
    dl.AddGridXZ(1.0F, 0, {}, {}, {}, {});
    EXPECT_EQ(dl.LineCount(), 0U);
}

TEST(EditorDebugDrawList, AddGridXZOriginLineIsAxisColor) {
    duct::editor::EditorDebugDrawList dl;
    const duct::math::float4 minorColor{0.2F, 0.2F, 0.2F, 1.0F};
    const duct::math::float4 majorColor{0.5F, 0.5F, 0.5F, 1.0F};
    const duct::math::float4 axisX{1.0F, 0.0F, 0.0F, 1.0F};
    const duct::math::float4 axisZ{0.0F, 0.0F, 1.0F, 1.0F};

    dl.AddGridXZ(1.0F, 5, minorColor, majorColor, axisX, axisZ);

    // The two central lines (i==0) should use the axis colours.
    // For AddGridXZ with halfCount=5, the lines at index i==0 (offset=0)
    // should be coloured axisZ (line parallel to Z at x=0) and axisX
    // (line parallel to X at z=0).
    // We scan all vertices for the axis colours.
    bool foundAxisX = false;
    bool foundAxisZ = false;
    const auto colEqual = [](duct::math::float4 a, duct::math::float4 b) {
        return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
    };
    for (const auto& v : dl.GetVertices()) {
        if (colEqual(v.color, axisX)) {
            foundAxisX = true;
        }
        if (colEqual(v.color, axisZ)) {
            foundAxisZ = true;
        }
    }
    EXPECT_TRUE(foundAxisX) << "Expected to find axis-X colour in grid vertices";
    EXPECT_TRUE(foundAxisZ) << "Expected to find axis-Z colour in grid vertices";
}

// ---------------------------------------------------------------------------
// EditorSettings round-trip tests
// ---------------------------------------------------------------------------

namespace {

// Returns a temporary directory path for test I/O.
std::filesystem::path TestTempDir() {
    return std::filesystem::temp_directory_path() / "duct_test_editor_viewport";
}

} // namespace

TEST(EditorSettings, MissingFileReturnsDefaults) {
    const auto path = TestTempDir() / "nonexistent_settings_xyz.toml";
    // Ensure the file does not exist.
    std::error_code ec;
    std::filesystem::remove(path, ec);

    auto result = duct::editor_framework::LoadEditorSettings(path);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();

    const auto& s = result.Unwrap();
    // Should equal defaults.
    const duct::editor_framework::EditorSettings defaults{};
    EXPECT_EQ(s.viewportCamera.moveSpeed, defaults.viewportCamera.moveSpeed);
    EXPECT_EQ(s.viewportCamera.boostMultiplier, defaults.viewportCamera.boostMultiplier);
    EXPECT_EQ(s.viewportCamera.mouseSensitivity, defaults.viewportCamera.mouseSensitivity);
    EXPECT_EQ(s.viewportCamera.minMoveSpeed, defaults.viewportCamera.minMoveSpeed);
    EXPECT_EQ(s.viewportCamera.maxMoveSpeed, defaults.viewportCamera.maxMoveSpeed);
    EXPECT_EQ(s.viewportCamera.speedAdjustFactor, defaults.viewportCamera.speedAdjustFactor);
    EXPECT_EQ(s.window.chromeMode, defaults.window.chromeMode);
    EXPECT_FALSE(s.window.placement.has_value());
    EXPECT_EQ(s.uiScale, duct::ui_runtime::UiUserScale::Percent100);
}

TEST(EditorSettings, WriteReadRoundTrip) {
    const auto dir = TestTempDir();
    const auto path = dir / "editor_settings_roundtrip.toml";

    std::error_code ec;
    std::filesystem::create_directories(dir, ec);

    duct::editor_framework::EditorSettings written;
    written.uiScale = duct::ui_runtime::UiUserScale::Percent150;
    written.viewportCamera.moveSpeed = 12.5F;
    written.viewportCamera.boostMultiplier = 3.0F;
    written.viewportCamera.mouseSensitivity = 0.005F;
    written.viewportCamera.minMoveSpeed = 0.1F;
    written.viewportCamera.maxMoveSpeed = 300.0F;
    written.viewportCamera.speedAdjustFactor = 1.2F;
    written.window.chromeMode = duct::platform::WindowChromeMode::NativeDecorated;
    written.window.placement = duct::platform::WindowPlacement{
        .x = -120,
        .y = 80,
        .width = 1600,
        .height = 900,
        .maximized = true,
    };

    auto saveResult = duct::editor_framework::SaveEditorSettingsAtomic(written, path);
    ASSERT_TRUE(saveResult.IsOk()) << saveResult.GetError().Message();

    auto loadResult = duct::editor_framework::LoadEditorSettings(path);
    ASSERT_TRUE(loadResult.IsOk()) << loadResult.GetError().Message();

    const auto& read = loadResult.Unwrap();
    EXPECT_NEAR(read.viewportCamera.moveSpeed, written.viewportCamera.moveSpeed, 1e-5F);
    EXPECT_NEAR(read.viewportCamera.boostMultiplier, written.viewportCamera.boostMultiplier, 1e-5F);
    EXPECT_NEAR(read.viewportCamera.mouseSensitivity, written.viewportCamera.mouseSensitivity,
                1e-6F);
    EXPECT_NEAR(read.viewportCamera.minMoveSpeed, written.viewportCamera.minMoveSpeed, 1e-5F);
    EXPECT_NEAR(read.viewportCamera.maxMoveSpeed, written.viewportCamera.maxMoveSpeed, 1e-4F);
    EXPECT_NEAR(read.viewportCamera.speedAdjustFactor, written.viewportCamera.speedAdjustFactor,
                1e-5F);
    EXPECT_EQ(read.version, duct::editor_framework::EditorSettings::kCurrentVersion);
    EXPECT_EQ(read.uiScale, written.uiScale);
    EXPECT_EQ(read.window.chromeMode, written.window.chromeMode);
    ASSERT_TRUE(read.window.placement.has_value());
    EXPECT_EQ(read.window.placement->x, written.window.placement->x);
    EXPECT_EQ(read.window.placement->y, written.window.placement->y);
    EXPECT_EQ(read.window.placement->width, written.window.placement->width);
    EXPECT_EQ(read.window.placement->height, written.window.placement->height);
    EXPECT_EQ(read.window.placement->maximized, written.window.placement->maximized);

    // Cleanup.
    std::filesystem::remove(path, ec);
}

TEST(EditorSettings, BorderlessChromeModeRoundTripsWithoutFallback) {
    const auto dir = TestTempDir();
    const auto path = dir / "editor_settings_borderless.toml";

    std::error_code ec;
    std::filesystem::create_directories(dir, ec);

    duct::editor_framework::EditorSettings written;
    written.window.chromeMode = duct::platform::WindowChromeMode::Borderless;
    auto saved = duct::editor_framework::SaveEditorSettingsAtomic(written, path);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();

    auto loaded = duct::editor_framework::LoadEditorSettings(path);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_EQ(loaded.Unwrap().window.chromeMode, duct::platform::WindowChromeMode::Borderless);

    std::filesystem::remove(path, ec);
}

TEST(EditorSettings, CorruptedTomlReturnsErr) {
    const auto dir = TestTempDir();
    const auto path = dir / "editor_settings_corrupt.toml";

    std::error_code ec;
    std::filesystem::create_directories(dir, ec);

    // Write intentionally bad TOML (unterminated section header).
    {
        std::ofstream f(path);
        f << "[unterminated_section";
    }

    auto result = duct::editor_framework::LoadEditorSettings(path);
    EXPECT_TRUE(result.IsErr());

    std::filesystem::remove(path, ec);
}

TEST(EditorSettings, MissingFieldsFilledWithDefaults) {
    const auto dir = TestTempDir();
    const auto path = dir / "editor_settings_missing_fields.toml";

    std::error_code ec;
    std::filesystem::create_directories(dir, ec);

    // Write a partial settings file (only version + move_speed).
    {
        std::ofstream f(path);
        f << "version = 1\n[viewport_camera]\nmove_speed = 7.5\n";
    }

    auto result = duct::editor_framework::LoadEditorSettings(path);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();

    const auto& s = result.Unwrap();
    EXPECT_NEAR(s.viewportCamera.moveSpeed, 7.5F, 1e-5F);

    const duct::editor_framework::EditorSettings defaults{};
    // Other fields should be defaults.
    EXPECT_NEAR(s.viewportCamera.boostMultiplier, defaults.viewportCamera.boostMultiplier, 1e-5F);
    EXPECT_NEAR(s.viewportCamera.mouseSensitivity, defaults.viewportCamera.mouseSensitivity, 1e-6F);
    EXPECT_EQ(s.window.chromeMode, defaults.window.chromeMode);
    EXPECT_FALSE(s.window.placement.has_value());
    EXPECT_EQ(s.uiScale, duct::ui_runtime::UiUserScale::Percent100);

    std::filesystem::remove(path, ec);
}

TEST(EditorSettings, InvalidUiScaleReturnsErr) {
    const auto dir = TestTempDir();
    const auto path = dir / "editor_settings_invalid_ui_scale.toml";

    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    {
        std::ofstream f(path);
        f << "version = 3\n[ui]\nscale = \"automatic\"\n";
    }

    auto result = duct::editor_framework::LoadEditorSettings(path);
    EXPECT_TRUE(result.IsErr());
    std::filesystem::remove(path, ec);
}

TEST(EditorSettings, IncompleteWindowPlacementReturnsErr) {
    const auto dir = TestTempDir();
    const auto path = dir / "editor_settings_incomplete_window.toml";

    std::error_code ec;
    std::filesystem::create_directories(dir, ec);

    {
        std::ofstream f(path);
        f << "version = 2\n[window]\nchrome_mode = \"custom_editor_chrome\"\nx = 20\n";
    }

    auto result = duct::editor_framework::LoadEditorSettings(path);
    EXPECT_TRUE(result.IsErr());

    std::filesystem::remove(path, ec);
}
