#include "editor-app/app/workbench/viewport/editor_viewport_camera.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/angle.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/math/mat4.h"
#include "engine/rendering/render_runtime/render_runtime_pipeline_registry.h"

#include <gtest/gtest.h>

#include <limits>
#include <string>

TEST(EditorViewportCamera, RejectsZeroViewportSize) {
    duct::editor::ViewportCameraState camera;

    auto widthResult = duct::editor::BuildSceneCameraView(camera, 0, 720);
    ASSERT_TRUE(widthResult.IsErr());
    EXPECT_EQ(widthResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto heightResult = duct::editor::BuildSceneCameraView(camera, 1280, 0);
    ASSERT_TRUE(heightResult.IsErr());
    EXPECT_EQ(heightResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorViewportCamera, BuildsActiveViewFromObservedViewportSize) {
    duct::editor::ViewportCameraState camera;
    camera.position = duct::math::float3{1.0F, 2.0F, -6.0F};

    auto result = duct::editor::BuildSceneCameraView(camera, 640, 360);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();

    const auto view = result.Unwrap();
    EXPECT_TRUE(view.hasActiveCamera);
    EXPECT_TRUE(duct::math::NearlyEqual(view.cameraPosition, camera.position));
    EXPECT_FALSE(duct::math::NearlyEqual(view.viewMatrix, duct::math::float4x4::Identity()));
    EXPECT_FALSE(duct::math::NearlyEqual(view.projectionMatrix, duct::math::float4x4::Identity()));
}

TEST(EditorViewportCamera, Horizontal90FovMatchesPerspectiveOn16By9) {
    duct::editor::ViewportCameraState camera;
    camera.horizontalFovRadians = duct::math::DegreesToRadians(90.0F);

    auto result = duct::editor::BuildSceneCameraView(camera, 1920, 1080);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();

    const float aspect = 1920.0F / 1080.0F;
    const float verticalFov =
        duct::editor::VerticalFovFromHorizontal(camera.horizontalFovRadians, aspect);
    EXPECT_NEAR(duct::math::RadiansToDegrees(verticalFov), 58.7155075F, 1e-3F);

    auto expected = duct::math::float4x4::TryPerspective(verticalFov, aspect, camera.nearPlane,
                                                         camera.farPlane);
    ASSERT_TRUE(expected.IsOk()) << expected.GetError().Message();
    EXPECT_TRUE(duct::math::NearlyEqual(result.Unwrap().projectionMatrix, expected.Unwrap()));
    EXPECT_NEAR(result.Unwrap().projectionMatrix.m[0][0], 1.0F, 1e-5F);
    EXPECT_NEAR(result.Unwrap().projectionMatrix.m[1][1], -aspect, 1e-5F);
}

TEST(EditorViewportCamera, UltrawideKeepsHorizontalFovAndShrinksVertical) {
    duct::editor::ViewportCameraState camera;
    camera.horizontalFovRadians = duct::math::DegreesToRadians(90.0F);

    auto wide = duct::editor::BuildSceneCameraView(camera, 2400, 1000);
    auto standard = duct::editor::BuildSceneCameraView(camera, 1600, 900);
    ASSERT_TRUE(wide.IsOk()) << wide.GetError().Message();
    ASSERT_TRUE(standard.IsOk()) << standard.GetError().Message();

    const float wideAspect = 2.4F;
    const float standardAspect = 1600.0F / 900.0F;
    const float wideVertical =
        duct::editor::VerticalFovFromHorizontal(camera.horizontalFovRadians, wideAspect);
    const float standardVertical =
        duct::editor::VerticalFovFromHorizontal(camera.horizontalFovRadians, standardAspect);
    EXPECT_LT(wideVertical, standardVertical);
    EXPECT_NEAR(wide.Unwrap().projectionMatrix.m[0][0], 1.0F, 1e-5F);
    EXPECT_NEAR(standard.Unwrap().projectionMatrix.m[0][0], 1.0F, 1e-5F);
}

TEST(EditorViewportCamera, PropagatesInvalidProjectionAsErr) {
    duct::editor::ViewportCameraState camera;
    camera.farPlane = camera.nearPlane;

    auto result = duct::editor::BuildSceneCameraView(camera, 640, 360);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(result.GetError().Message()).find("Perspective"), std::string::npos);
}

TEST(EditorViewportCamera, RejectsNonFiniteCameraState) {
    duct::editor::ViewportCameraState camera;
    camera.yawRadians = std::numeric_limits<float>::quiet_NaN();

    auto result = duct::editor::BuildSceneCameraView(camera, 640, 360);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorViewportController, OwnsScenePreviewRuntimePolicy) {
    const auto options = duct::editor::ViewportController::BuildScenePreviewCreateOptions();

    EXPECT_EQ(options.output, duct::render_runtime::ViewportOutput::ViewportTexture);
    EXPECT_EQ(options.environmentPolicy,
              duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment);
    EXPECT_TRUE(options.preserveSceneDepth);

    const auto environment = duct::editor::ViewportController::BuildPreviewEnvironmentOverride();
    EXPECT_FALSE(environment.drawSkybox);
    EXPECT_FALSE(environment.environmentAssetId.IsNull());

    const auto clear = duct::editor::ViewportController::BuildPreviewClearColor();
    EXPECT_NEAR(clear.r, 0.045F, 1.0e-6F);
    EXPECT_NEAR(clear.g, 0.048F, 1.0e-6F);
    EXPECT_NEAR(clear.b, 0.052F, 1.0e-6F);
    EXPECT_NEAR(clear.a, 1.0F, 1.0e-6F);
}

TEST(EditorViewportController, RenderSizeSubmitsSameExtentEveryCall) {
    duct::editor::ViewportController controller;

    auto first = controller.RenderSize(0, 1280, 720);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    auto second = controller.RenderSize(0, 1280, 720);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_EQ(first.Unwrap().width, second.Unwrap().width);
    EXPECT_EQ(first.Unwrap().height, second.Unwrap().height);
    EXPECT_EQ(controller.ActiveCameraSize()->width, 1280U);
    EXPECT_EQ(controller.ActiveCameraSize()->height, 720U);
}

TEST(EditorViewportController, RecordsPreviewDeviceLostDiagnostic) {
    duct::editor::ViewportController controller;

    controller.RecordPreviewDeviceLost("device removed");

    const auto& diagnostic = controller.PreviewDiagnostic();
    EXPECT_EQ(diagnostic.state, duct::editor::ViewportPreviewDiagnosticState::DeviceLost);
    EXPECT_TRUE(diagnostic.previewEnvironmentInvalidated);
    EXPECT_TRUE(diagnostic.rebuildDeferred);
    EXPECT_NE(diagnostic.message.find("device removed"), std::string::npos);
}

TEST(EditorViewportController, ClearPreviewDiagnosticRestoresReady) {
    duct::editor::ViewportController controller;
    controller.RecordPreviewDeviceLost("device removed");

    controller.ClearPreviewDiagnostic();

    const auto& diagnostic = controller.PreviewDiagnostic();
    EXPECT_EQ(diagnostic.state, duct::editor::ViewportPreviewDiagnosticState::Ready);
    EXPECT_FALSE(diagnostic.previewEnvironmentInvalidated);
    EXPECT_FALSE(diagnostic.rebuildDeferred);
    EXPECT_TRUE(diagnostic.message.empty());
}

TEST(EditorViewportController, ClearingFailureTextDoesNotPublishOrRebuildAnEnvironment) {
    duct::editor::ViewportController viewport;
    viewport.RecordPreviewDeviceLost("removed before the first submission");
    viewport.RecordPreviewDeviceLost("duplicate cleanup");
    EXPECT_EQ(viewport.PreviewDiagnostic().message, "removed before the first submission");
    viewport.ClearPreviewDiagnostic();
    EXPECT_FALSE(viewport.PreviewDiagnostic().lastSubmittedEnvironment.has_value());
    const duct::editor::PreviewEnvironmentUse submitted{{"asset.preview"}, {1, 2}, 17};
    viewport.RecordSubmittedPreviewEnvironment(submitted);
    viewport.RecordSubmittedPreviewEnvironment({{"another.output"}, {1, 2}, 17});
    viewport.RecordPreviewDeviceLost("tracking failed");
    viewport.ClearPreviewDiagnostic();
    ASSERT_TRUE(viewport.PreviewDiagnostic().lastSubmittedEnvironment.has_value());
    EXPECT_EQ(viewport.PreviewDiagnostic().lastSubmittedEnvironment->output, submitted.output);
    EXPECT_EQ(viewport.PreviewDiagnostic().lastSubmittedEnvironment->deviceGeneration, 17U);
    EXPECT_TRUE(viewport.PreviewDiagnostic().message.empty());
}

TEST(EditorViewportController, IndirectViewsAreTransientAndSeparateEditorPlayAndSlots) {
    using View = duct::render::IndirectLightingView;
    duct::editor::ViewportController controller;
    const auto workspace = controller.DisplayState();
    ASSERT_TRUE(controller.SetIndirectLightingView(0, false, View::IndirectOff).IsOk());
    ASSERT_TRUE(controller.SetIndirectLightingView(1, false, View::AOOnly).IsOk());
    ASSERT_TRUE(controller.SetIndirectLightingView(0, true, View::IndirectOnly).IsOk());
    EXPECT_EQ(controller.IndirectLightingView(0, false), View::IndirectOff);
    EXPECT_EQ(controller.IndirectLightingView(1, false), View::AOOnly);
    EXPECT_EQ(controller.IndirectLightingView(0, true), View::IndirectOnly);
    EXPECT_EQ(controller.IndirectLightingView(1, true), View::Normal);
    // Workspace projection has no lighting diagnostic field; a fresh controller starts normal.
    EXPECT_EQ(controller.DisplayState().layoutMode, workspace.layoutMode);
    duct::editor::ViewportController fresh;
    EXPECT_EQ(fresh.IndirectLightingView(0, false), View::Normal);
    EXPECT_EQ(fresh.IndirectLightingView(0, true), View::Normal);
}
