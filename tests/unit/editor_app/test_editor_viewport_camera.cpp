#include "editor-app/app/workbench/viewport/editor_viewport_camera.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/epsilon.h"
#include "engine/rendering/render_runtime/render_runtime_pipeline_registry.h"

#include <gtest/gtest.h>

#include <limits>
#include <string>

TEST(EditorViewportCamera, RejectsZeroViewportSize) {
    duct::editor::EditorViewportCameraState camera;

    auto widthResult = duct::editor::BuildEditorSceneCameraView(camera, 0, 720);
    ASSERT_TRUE(widthResult.IsErr());
    EXPECT_EQ(widthResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto heightResult = duct::editor::BuildEditorSceneCameraView(camera, 1280, 0);
    ASSERT_TRUE(heightResult.IsErr());
    EXPECT_EQ(heightResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorViewportCamera, BuildsActiveViewFromObservedViewportSize) {
    duct::editor::EditorViewportCameraState camera;
    camera.position = duct::math::float3{1.0F, 2.0F, -6.0F};

    auto result = duct::editor::BuildEditorSceneCameraView(camera, 640, 360);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();

    const auto view = result.Unwrap();
    EXPECT_TRUE(view.hasActiveCamera);
    EXPECT_TRUE(duct::math::NearlyEqual(view.cameraPosition, camera.position));
    EXPECT_FALSE(duct::math::NearlyEqual(view.viewMatrix, duct::math::float4x4::Identity()));
    EXPECT_FALSE(duct::math::NearlyEqual(view.projectionMatrix, duct::math::float4x4::Identity()));
}

TEST(EditorViewportCamera, PropagatesInvalidProjectionAsErr) {
    duct::editor::EditorViewportCameraState camera;
    camera.farPlane = camera.nearPlane;

    auto result = duct::editor::BuildEditorSceneCameraView(camera, 640, 360);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(result.GetError().Message()).find("Perspective"), std::string::npos);
}

TEST(EditorViewportCamera, RejectsNonFiniteCameraState) {
    duct::editor::EditorViewportCameraState camera;
    camera.yawRadians = std::numeric_limits<float>::quiet_NaN();

    auto result = duct::editor::BuildEditorSceneCameraView(camera, 640, 360);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorViewportController, OwnsScenePreviewRuntimePolicy) {
    const auto options = duct::editor::EditorViewportController::BuildScenePreviewCreateOptions();

    EXPECT_EQ(options.output, duct::render_runtime::RuntimeViewportOutput::ViewportTexture);
    EXPECT_FALSE(options.bootstrapSampleScene);
    EXPECT_EQ(options.cameraSource,
              duct::render_runtime::RuntimeCameraSource::ExternalSceneCameraView);
    EXPECT_EQ(options.environmentPolicy,
              duct::render_runtime::RuntimeEnvironmentPolicy::AllowNoEnvironment);
    EXPECT_TRUE(options.preserveSceneDepth);

    const auto environment =
        duct::editor::EditorViewportController::BuildPreviewEnvironmentOverride();
    EXPECT_FALSE(environment.drawSkybox);
    EXPECT_FALSE(environment.environmentAssetId.IsNull());
}

TEST(EditorViewportController, RecordsPreviewDeviceLostDiagnostic) {
    duct::editor::EditorViewportController controller;

    controller.RecordPreviewDeviceLost("device removed");

    const auto& diagnostic = controller.PreviewDiagnostic();
    EXPECT_EQ(diagnostic.state, duct::editor::EditorViewportPreviewDiagnosticState::DeviceLost);
    EXPECT_TRUE(diagnostic.previewEnvironmentInvalidated);
    EXPECT_TRUE(diagnostic.rebuildDeferred);
    EXPECT_NE(diagnostic.message.find("device removed"), std::string::npos);
}

TEST(EditorViewportController, ClearPreviewDiagnosticRestoresReady) {
    duct::editor::EditorViewportController controller;
    controller.RecordPreviewDeviceLost("device removed");

    controller.ClearPreviewDiagnostic();

    const auto& diagnostic = controller.PreviewDiagnostic();
    EXPECT_EQ(diagnostic.state, duct::editor::EditorViewportPreviewDiagnosticState::Ready);
    EXPECT_FALSE(diagnostic.previewEnvironmentInvalidated);
    EXPECT_FALSE(diagnostic.rebuildDeferred);
    EXPECT_TRUE(diagnostic.message.empty());
}
