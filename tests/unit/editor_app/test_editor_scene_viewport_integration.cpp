#include "editor-app/app/product/dispatch/editor_scene_intent_dispatcher.h"
#include "editor-app/app/product/projection/editor_scene_projector.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"

#include <gtest/gtest.h>

#include <array>
#include <optional>
#include <variant>

namespace {

using namespace duct::editor;

constexpr auto Window(std::uint32_t index) -> duct::platform::WindowId {
    return {.index = index, .generation = 1};
}

auto Geometry(float width, float height, float dpi = 1.0F)
    -> ::duct::editor::scene_viewport::PaneGeometry {
    return {
        .paneRect = {.min = {.x = 0.0F, .y = 0.0F}, .max = {.x = width, .y = height}},
        .imageRect = {.min = {.x = 0.0F, .y = 0.0F}, .max = {.x = width, .y = height}},
        .dpiScale = dpi,
        .visible = true,
        .paneFocused = true,
        .paneHovered = true,
        .imageFocused = true,
        .imageHovered = true,
    };
}

auto Frame() -> ProductFrameView {
    return {
        .frameSerial = 7,
        .activeDocumentName = "foundry_blockout.ductscene",
        .activeToolName = "Select",
        .viewportCamera = {},
        .viewportSize = ViewportSize{.width = 1920, .height = 1080},
    };
}

TEST(EditorSceneViewportIntegration, ProjectsOnlyRealFrameAndTextureFacts) {
    auto projection = SceneProjection::Project({
        .frame = Frame(),
        .texture = {.state = ::duct::editor::scene_viewport::TextureState::Valid,
                    .texture = {.index = 4, .generation = 2}},
    });

    ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
    const auto view = projection.Unwrap().View();
    EXPECT_EQ(view.viewport.toolLabel, "Select");
    EXPECT_EQ(view.viewport.stats[0], "1920 × 1080");
    EXPECT_EQ(view.viewport.stats[2], "FOV 90.0°");
    EXPECT_FALSE(view.viewport.layoutControlEnabled);
    EXPECT_FALSE(view.viewport.transportControlsEnabled);
    EXPECT_EQ(view.texture.state, ::duct::editor::scene_viewport::TextureState::Valid);

    auto lost = Frame();
    lost.viewportDiagnostic = ViewportPreviewDiagnosticState::DeviceLost;
    lost.viewportDiagnosticMessage = "GPU device lost";
    EXPECT_TRUE(SceneProjection::Project(
                    {.frame = lost,
                     .texture = {.state = ::duct::editor::scene_viewport::TextureState::Valid,
                                 .texture = {.index = 4, .generation = 2}}})
                    .IsErr());
    EXPECT_TRUE(SceneProjection::Project(
                    {.frame = Frame(),
                     .texture = {.state = ::duct::editor::scene_viewport::TextureState::Valid,
                                 .texture = {.index = 4, .generation = 2},
                                 .unavailableReason = "stale failure"}})
                    .IsErr());
    auto unavailable = SceneProjection::Project(
        {.frame = lost,
         .texture = {.state = ::duct::editor::scene_viewport::TextureState::Unavailable}});
    ASSERT_TRUE(unavailable.IsOk()) << unavailable.GetError().Message();
    EXPECT_EQ(unavailable.Unwrap().View().texture.unavailableReason, "GPU device lost");
}

TEST(EditorSceneViewportIntegration, DispatchesUiStateAtomicallyAndRejectsFakeTransport) {
    SceneViewportUiState state{};
    const std::array valid{
        ::duct::editor::scene_viewport::Intent{::duct::editor::scene_viewport::SetLayoutIntent{
            .mode = ::duct::editor::scene_viewport::LayoutMode::Quad}},
        ::duct::editor::scene_viewport::Intent{
            ::duct::editor::scene_viewport::SelectCellIntent{.stableId = "front"}},
    };
    ASSERT_TRUE(
        DispatchSceneViewportIntents(state, valid, {.capabilities = {.layoutControl = true}})
            .IsOk());
    EXPECT_EQ(state.layoutMode, ::duct::editor::scene_viewport::LayoutMode::Quad);
    EXPECT_EQ(state.activeView, SceneViewportView::Front);

    const auto before = state;
    const std::array invalid{
        ::duct::editor::scene_viewport::Intent{::duct::editor::scene_viewport::SetLayoutIntent{
            .mode = ::duct::editor::scene_viewport::LayoutMode::Single}},
        ::duct::editor::scene_viewport::Intent{
            ::duct::editor::scene_viewport::RequestTransportIntent{
                .action = ::duct::editor::scene_viewport::TransportAction::Play}},
    };
    EXPECT_TRUE(
        DispatchSceneViewportIntents(
            state, invalid, {.capabilities = {.layoutControl = true, .transportControls = true}})
            .IsErr());
    EXPECT_EQ(state.layoutMode, before.layoutMode);
    EXPECT_EQ(state.activeView, before.activeView);
}

TEST(EditorSceneViewportIntegration, RoutesInputOnlyFromTheBoundPlatformWindowAndImage) {
    const SceneViewportInputBinding binding{
        .window = Window(3),
        .geometry = Geometry(800.0F, 600.0F),
    };
    duct::platform::Event pointer;
    pointer.type = duct::platform::EventType::MouseMove;
    pointer.windowId = Window(3);
    pointer.data.mouseMove.position.hasDesktop = true;
    pointer.data.mouseMove.position.desktop = {.x = 400.0F, .y = 300.0F};
    auto targeted = ResolveSceneViewportEventTarget(binding, pointer);
    ASSERT_TRUE(targeted.IsOk());
    EXPECT_EQ(targeted.Unwrap(), SceneViewportEventTarget::Pointer);

    pointer.windowId = Window(4);
    auto wrongWindow = ResolveSceneViewportEventTarget(binding, pointer);
    ASSERT_TRUE(wrongWindow.IsOk());
    EXPECT_EQ(wrongWindow.Unwrap(), SceneViewportEventTarget::None);

    pointer.windowId = Window(3);
    pointer.data.mouseMove.position.desktop = {.x = 900.0F, .y = 300.0F};
    auto outside = ResolveSceneViewportEventTarget(binding, pointer);
    ASSERT_TRUE(outside.IsOk());
    EXPECT_EQ(outside.Unwrap(), SceneViewportEventTarget::None);

    duct::platform::Event key;
    key.type = duct::platform::EventType::KeyDown;
    key.windowId = Window(3);
    auto focusedKey = ResolveSceneViewportEventTarget(binding, key);
    ASSERT_TRUE(focusedKey.IsOk());
    EXPECT_EQ(focusedKey.Unwrap(), SceneViewportEventTarget::Keyboard);

    key.windowId = Window(4);
    auto wrongWindowKey = ResolveSceneViewportEventTarget(binding, key);
    ASSERT_TRUE(wrongWindowKey.IsOk());
    EXPECT_EQ(wrongWindowKey.Unwrap(), SceneViewportEventTarget::None);
}

TEST(EditorSceneViewportIntegration, ProductViewportMovementPreservesDomainState) {
    ViewportController controller;
    controller.Camera().position = {3.0F, 4.0F, 5.0F};
    const auto cameraBefore = controller.Camera();
    const auto selectedEntity = duct::core::GenerateSceneEntityIdV4();
    const std::array selected{selectedEntity};
    auto frame = Frame();
    frame.selectedEntities = selected;

    controller.BeginViewportLayoutFrame();
    ASSERT_TRUE(controller.ObserveViewportPane(Window(1), Geometry(900.0F, 500.0F)).IsOk());
    ASSERT_TRUE(controller.CurrentPane().has_value());
    EXPECT_EQ(controller.CurrentPane()->renderSize.width, 900U);

    controller.BeginViewportLayoutFrame();
    ASSERT_TRUE(controller.ObserveViewportPane(Window(2), Geometry(1200.0F, 700.0F, 1.25F)).IsOk());
    ASSERT_TRUE(controller.CurrentPane().has_value());
    EXPECT_EQ(controller.CurrentPane()->window, Window(2));
    EXPECT_EQ(controller.CurrentPane()->renderSize.width, 1500U);
    EXPECT_EQ(controller.CurrentPane()->renderSize.height, 875U);
    EXPECT_EQ(controller.Camera().position, cameraBefore.position);
    ASSERT_EQ(frame.selectedEntities.size(), 1U);
    EXPECT_EQ(frame.selectedEntities.front(), selectedEntity);
}

TEST(EditorSceneViewportIntegration, ObserveDoesNotGrantViewportKeyboardOwner) {
    ViewportController controller;
    controller.BeginViewportLayoutFrame();
    ASSERT_TRUE(controller.ObserveViewportPane(Window(1), Geometry(900.0F, 500.0F)).IsOk());
    EXPECT_FALSE(controller.LastImageFocused());
    EXPECT_TRUE(controller.LastPaneHovered());
}

TEST(EditorSceneViewportIntegration, PointerHitAssignsViewportKeyboardOwnerAcrossLayoutReset) {
    ViewportController controller;
    EXPECT_FALSE(controller.LastImageFocused());

    controller.SetViewportKeyboardOwned(true);
    EXPECT_TRUE(controller.LastImageFocused());

    controller.BeginViewportLayoutFrame();
    EXPECT_FALSE(controller.CurrentPane().has_value());
    EXPECT_TRUE(controller.LastImageFocused());

    controller.SetViewportKeyboardOwned(false);
    EXPECT_FALSE(controller.LastImageFocused());
}

TEST(EditorSceneViewportIntegration, OverlayCameraViewUsesCurrentPaneSizeNotLastValidSize) {
    ViewportController firstFrame;
    EXPECT_FALSE(firstFrame.LastValidCameraSize().has_value());
    auto firstSize = ViewportController::MakeRenderSize(1200.0F, 700.0F, 1.0F);
    ASSERT_TRUE(firstSize.IsOk()) << firstSize.GetError().Message();
    auto firstView = firstFrame.BuildCameraView(firstSize.Unwrap());
    ASSERT_TRUE(firstView.IsOk()) << firstView.GetError().Message();

    ViewportController controller;
    controller.BeginViewportLayoutFrame();
    ASSERT_TRUE(controller.ObserveViewportPane(Window(1), Geometry(900.0F, 500.0F)).IsOk());
    auto staleView = controller.BuildCurrentCameraView();
    ASSERT_TRUE(staleView.IsOk()) << staleView.GetError().Message();

    auto currentSize = ViewportController::MakeRenderSize(1200.0F, 700.0F, 1.0F);
    ASSERT_TRUE(currentSize.IsOk()) << currentSize.GetError().Message();
    EXPECT_EQ(currentSize.Unwrap().width, 1200U);
    EXPECT_EQ(currentSize.Unwrap().height, 700U);
    auto currentView = controller.BuildCameraView(currentSize.Unwrap());
    ASSERT_TRUE(currentView.IsOk()) << currentView.GetError().Message();

    // Horizontal FOV stays fixed; viewport aspect changes the vertical projection scale.
    EXPECT_FLOAT_EQ(staleView.Unwrap().projectionMatrix.m[0][0],
                    currentView.Unwrap().projectionMatrix.m[0][0]);
    EXPECT_NE(staleView.Unwrap().projectionMatrix.m[1][1],
              currentView.Unwrap().projectionMatrix.m[1][1]);
    EXPECT_FLOAT_EQ(firstView.Unwrap().projectionMatrix.m[1][1],
                    currentView.Unwrap().projectionMatrix.m[1][1]);
}

} // namespace
