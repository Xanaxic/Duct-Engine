#include "editor-app/app/product/dispatch/editor_scene_intent_dispatcher.h"
#include "editor-app/app/product/projection/editor_scene_projector.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "tests/shared/ui_draw_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <limits>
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
        .textures = {{{.state = ::duct::editor::scene_viewport::TextureState::Valid,
                       .texture = {.index = 4, .generation = 2}}}},
    });

    ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
    const auto view = projection.Unwrap().View();
    EXPECT_EQ(view.viewport.toolLabel, "Select");
    EXPECT_EQ(view.viewport.stats[0], "1920 × 1080");
    EXPECT_EQ(view.viewport.stats[2], "FOV 90.0°");
    EXPECT_FALSE(view.viewport.layoutControlEnabled);
    EXPECT_EQ(view.textures[0].state, ::duct::editor::scene_viewport::TextureState::Valid);

    auto lost = Frame();
    lost.viewportDiagnostic = ViewportPreviewDiagnosticState::DeviceLost;
    lost.viewportDiagnosticMessage = "GPU device lost";
    EXPECT_TRUE(SceneProjection::Project(
                    {.frame = lost,
                     .textures = {{{.state = ::duct::editor::scene_viewport::TextureState::Valid,
                                    .texture = {.index = 4, .generation = 2}}}}})
                    .IsErr());
    EXPECT_TRUE(SceneProjection::Project(
                    {.frame = Frame(),
                     .textures = {{{.state = ::duct::editor::scene_viewport::TextureState::Valid,
                                    .texture = {.index = 4, .generation = 2},
                                    .unavailableReason = "stale failure"}}}})
                    .IsErr());
    auto unavailable = SceneProjection::Project(
        {.frame = lost,
         .textures = {{{.state = ::duct::editor::scene_viewport::TextureState::Unavailable}}}});
    ASSERT_TRUE(unavailable.IsOk()) << unavailable.GetError().Message();
    EXPECT_EQ(unavailable.Unwrap().View().textures[0].unavailableReason, "GPU device lost");
}

TEST(EditorViewportController, RenderModesDefaultByStableSlotAndSurviveLayoutChanges) {
    ViewportController controller;
    const std::array expected{ViewportRenderMode::Lit, ViewportRenderMode::Wireframe,
                              ViewportRenderMode::Wireframe, ViewportRenderMode::Wireframe};
    EXPECT_EQ(controller.State().renderModes, expected);
    ASSERT_TRUE(controller.SetLayout(scene_viewport::LayoutMode::TwoColumns).IsOk());
    EXPECT_EQ(controller.State().renderModes, expected);
    ASSERT_TRUE(controller.SetRenderMode(1, ViewportRenderMode::Lit).IsOk());
    ASSERT_TRUE(controller.SetLayout(scene_viewport::LayoutMode::Single).IsOk());
    ASSERT_TRUE(controller.SetLayout(scene_viewport::LayoutMode::Four).IsOk());
    EXPECT_EQ(controller.State().renderModes[1], ViewportRenderMode::Lit);
    EXPECT_EQ(controller.State().renderModes[2], ViewportRenderMode::Wireframe);
    auto invalid = controller.State();
    invalid.renderModes[3] = static_cast<ViewportRenderMode>(255);
    EXPECT_TRUE(controller.RestoreState(invalid).IsErr());
    EXPECT_TRUE(controller.SetRenderMode(0, static_cast<ViewportRenderMode>(255)).IsErr());
}

TEST(EditorSceneViewportIntegration, RenderModeIntentsRespectCapabilityAndVisibleSlots) {
    ViewportController controller;
    const std::array request{scene_viewport::Intent{scene_viewport::SetRenderModeIntent{
        .slot = 0, .renderMode = scene_viewport::RenderMode::Wireframe}}};
    const auto before = controller.State();
    auto unavailable = DispatchSceneViewportIntents(controller, request,
                                                    {.capabilities = {.layoutControl = true}});
    ASSERT_TRUE(unavailable.IsErr());
    EXPECT_EQ(unavailable.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_EQ(controller.State(), before);
    EXPECT_FALSE(controller.PersistenceDirty());
    ASSERT_TRUE(DispatchSceneViewportIntents(
                    controller, request,
                    {.capabilities = {.layoutControl = true, .wireframeShading = true}})
                    .IsOk());
    EXPECT_EQ(controller.State().renderModes[0], ViewportRenderMode::Wireframe);
    EXPECT_EQ(controller.State().activeSlot, before.activeSlot);
    EXPECT_TRUE(controller.PersistenceDirty());
    controller.AcknowledgePersistenceWrite();
    ASSERT_TRUE(controller.SetRenderMode(0, ViewportRenderMode::Wireframe).IsOk());
    EXPECT_FALSE(controller.PersistenceDirty());
    const std::array hidden{scene_viewport::Intent{scene_viewport::SetRenderModeIntent{
        .slot = 1, .renderMode = scene_viewport::RenderMode::Lit}}};
    auto rejected = DispatchSceneViewportIntents(
        controller, hidden, {.capabilities = {.layoutControl = true, .wireframeShading = true}});
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_FALSE(controller.PersistenceDirty());
    const std::array lit{scene_viewport::Intent{scene_viewport::SetRenderModeIntent{
        .slot = 0, .renderMode = scene_viewport::RenderMode::Lit}}};
    ASSERT_TRUE(
        DispatchSceneViewportIntents(controller, lit, {.capabilities = {.layoutControl = true}})
            .IsOk());
    EXPECT_EQ(controller.State().renderModes[0], ViewportRenderMode::Lit);
    EXPECT_TRUE(controller.PersistenceDirty());
}

TEST(EditorSceneViewportIntegration, ProjectorDisplaysEffectiveShadingWithoutChangingStorage) {
    ViewportWorkspaceState state;
    state.renderModes[0] = ViewportRenderMode::Wireframe;
    for (const bool supported : {false, true}) {
        SCOPED_TRACE(supported);
        auto projection = SceneProjection::Project(
            {.frame = Frame(),
             .uiState = state,
             .capabilities = {.layoutControl = true, .wireframeShading = supported},
             .textures = {{{.state = scene_viewport::TextureState::Valid,
                            .texture = {.index = 4, .generation = 2}}}}});
        ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
        const auto model = projection.Unwrap().View().viewport;
        EXPECT_EQ(model.cells[0].renderMode, supported ? scene_viewport::RenderMode::Wireframe
                                                       : scene_viewport::RenderMode::Lit);
        EXPECT_EQ(model.wireframeAvailable, supported);
        EXPECT_EQ(state.renderModes[0], ViewportRenderMode::Wireframe);
    }
}

TEST(EditorViewportController, BuildViewShadingUsesLinearThemeColorAndCapabilityFallback) {
    duct::tests::ui_draw::Context draw;
    ASSERT_TRUE(draw.Initialize().IsOk());
    ViewportController controller;
    ASSERT_TRUE(controller.SetRenderMode(0, ViewportRenderMode::Wireframe).IsOk());
    auto wireframe = controller.BuildViewShading(0, draw.theme, true);
    ASSERT_TRUE(wireframe.IsOk()) << wireframe.GetError().Message();
    const auto* mode = std::get_if<duct::render_runtime::ViewWireframeShading>(&wireframe.Unwrap());
    ASSERT_NE(mode, nullptr);
    auto color = duct::ui_theme::TryColor(draw.theme, duct::ui_theme::ColorRole::ViewportWireframe);
    ASSERT_TRUE(color.IsOk());
    EXPECT_FLOAT_EQ(mode->color.x, color.Unwrap().x);
    EXPECT_FLOAT_EQ(mode->color.y, color.Unwrap().y);
    EXPECT_FLOAT_EQ(mode->color.z, color.Unwrap().z);
    EXPECT_FLOAT_EQ(mode->color.w, color.Unwrap().w);
    auto unsupported = controller.BuildViewShading(0, draw.theme, false);
    ASSERT_TRUE(unsupported.IsOk());
    EXPECT_TRUE(std::holds_alternative<duct::render_runtime::ViewLitShading>(unsupported.Unwrap()));
    EXPECT_EQ(controller.State().renderModes[0], ViewportRenderMode::Wireframe);
    duct::ui_theme::RuntimeStore unavailableTheme;
    EXPECT_TRUE(controller.BuildViewShading(0, unavailableTheme, true).IsErr());
}

TEST(EditorSceneViewportIntegration,
     DiagnosticMenuSelectionIsPerSlotAndWorldAndOverridesWireframe) {
    using View = duct::render::IndirectLightingView;
    using Mode = scene_viewport::RenderMode;
    duct::tests::ui_draw::Context draw;
    ASSERT_TRUE(draw.Initialize().IsOk());
    ViewportController controller;
    ASSERT_TRUE(controller.SetLayout(scene_viewport::LayoutMode::TwoColumns).IsOk());
    controller.AcknowledgePersistenceWrite();
    const auto workspace = controller.State();
    const std::array editor{scene_viewport::Intent{
        scene_viewport::SetRenderModeIntent{.slot = 1, .renderMode = Mode::IndirectOnly}}};
    ASSERT_TRUE(
        DispatchSceneViewportIntents(
            controller, editor, {.capabilities = {.layoutControl = true, .wireframeShading = true}})
            .IsOk());
    EXPECT_EQ(controller.IndirectLightingView(1, false), View::IndirectOnly);
    EXPECT_EQ(controller.IndirectLightingView(0, false), View::Normal);
    EXPECT_EQ(controller.IndirectLightingView(1, true), View::Normal);
    EXPECT_EQ(controller.State(), workspace);
    EXPECT_FALSE(controller.PersistenceDirty());
    auto shading = controller.BuildViewShading(1, draw.theme, true);
    ASSERT_TRUE(shading.IsOk());
    EXPECT_TRUE(std::holds_alternative<duct::render_runtime::ViewLitShading>(shading.Unwrap()));
    auto playShading = controller.BuildViewShading(1, draw.theme, true, true);
    ASSERT_TRUE(playShading.IsOk());
    EXPECT_TRUE(
        std::holds_alternative<duct::render_runtime::ViewWireframeShading>(playShading.Unwrap()));
    const std::array play{scene_viewport::Intent{
        scene_viewport::SetRenderModeIntent{.slot = 1, .renderMode = Mode::AOOnly}}};
    ASSERT_TRUE(DispatchSceneViewportIntents(
                    controller, play, {.capabilities = {.layoutControl = true}, .playWorld = true})
                    .IsOk());
    EXPECT_EQ(controller.IndirectLightingView(1, false), View::IndirectOnly);
    EXPECT_EQ(controller.IndirectLightingView(1, true), View::AOOnly);
    const std::array wireframe{scene_viewport::Intent{
        scene_viewport::SetRenderModeIntent{.slot = 1, .renderMode = Mode::Wireframe}}};
    ASSERT_TRUE(DispatchSceneViewportIntents(
                    controller, wireframe,
                    {.capabilities = {.layoutControl = true, .wireframeShading = true}})
                    .IsOk());
    EXPECT_EQ(controller.IndirectLightingView(1, false), View::Normal);
    EXPECT_EQ(controller.IndirectLightingView(1, true), View::AOOnly);
    const std::array lit{scene_viewport::Intent{
        scene_viewport::SetRenderModeIntent{.slot = 1, .renderMode = Mode::Lit}}};
    ASSERT_TRUE(DispatchSceneViewportIntents(
                    controller, lit, {.capabilities = {.layoutControl = true}, .playWorld = true})
                    .IsOk());
    EXPECT_EQ(controller.IndirectLightingView(1, true), View::Normal);
    EXPECT_EQ(controller.State().renderModes[1], ViewportRenderMode::Lit);
}

TEST(EditorSceneViewportIntegration, ProjectorDisplaysDiagnosticModeBeforeStoredWireframe) {
    using View = duct::render::IndirectLightingView;
    for (const auto mode : {View::IndirectOff, View::IndirectOnly, View::AOOnly}) {
        SCOPED_TRACE(static_cast<int>(mode));
        ViewportWorkspaceState state;
        state.renderModes[0] = ViewportRenderMode::Wireframe;
        auto projection = SceneProjection::Project(
            {.frame = Frame(),
             .uiState = state,
             .capabilities = {.layoutControl = true, .wireframeShading = true},
             .indirectLightingViews = {mode},
             .textures = {{{.state = scene_viewport::TextureState::Valid,
                            .texture = {.index = 4, .generation = 2}}}}});
        ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
        auto moved = std::move(projection).Unwrap();
        const auto expected = mode == View::IndirectOff ? scene_viewport::RenderMode::IndirectOff
                              : mode == View::IndirectOnly
                                  ? scene_viewport::RenderMode::IndirectOnly
                                  : scene_viewport::RenderMode::AOOnly;
        EXPECT_EQ(moved.View().viewport.cells[0].renderMode, expected);
        EXPECT_EQ(state.renderModes[0], ViewportRenderMode::Wireframe);
    }
}

TEST(EditorSceneViewportIntegration, DispatchesUiStateAtomicallyAndRejectsInvalidProjection) {
    ViewportController state;
    const std::array valid{
        ::duct::editor::scene_viewport::Intent{::duct::editor::scene_viewport::SetLayoutIntent{
            .mode = ::duct::editor::scene_viewport::LayoutMode::Four}},
        scene_viewport::Intent{scene_viewport::SetProjectionIntent{
            .slot = 2, .projection = scene_viewport::Projection::Right}},
    };
    ASSERT_TRUE(
        DispatchSceneViewportIntents(state, valid, {.capabilities = {.layoutControl = true}})
            .IsOk());
    EXPECT_EQ(state.State().layoutMode, ::duct::editor::scene_viewport::LayoutMode::Four);
    EXPECT_EQ(state.Camera(2).projection, ViewportProjection::Right);
    EXPECT_EQ(state.State().activeSlot, 0U);

    const auto before = state.State();
    const std::array invalid{
        ::duct::editor::scene_viewport::Intent{::duct::editor::scene_viewport::SetLayoutIntent{
            .mode = ::duct::editor::scene_viewport::LayoutMode::Single}},
        scene_viewport::Intent{scene_viewport::SetProjectionIntent{
            .slot = 0, .projection = static_cast<scene_viewport::Projection>(255)}},
    };
    EXPECT_TRUE(
        DispatchSceneViewportIntents(state, invalid, {.capabilities = {.layoutControl = true}})
            .IsErr());
    EXPECT_EQ(state.State().layoutMode, before.layoutMode);
    EXPECT_EQ(state.State().activeSlot, before.activeSlot);
}

TEST(EditorViewportController, PersistenceTracksEveryFieldAgainstLoadedAndSavedState) {
    ViewportController controller;
    ViewportWorkspaceState loaded;
    loaded.layoutMode = scene_viewport::LayoutMode::Four;
    loaded.activeSlot = 1;
    ASSERT_TRUE(controller.RestoreState(loaded).IsOk());
    EXPECT_FALSE(controller.PersistenceDirty());

    ASSERT_TRUE(controller.SetLayout(scene_viewport::LayoutMode::Three).IsOk());
    EXPECT_TRUE(controller.PersistenceDirty());
    ASSERT_TRUE(controller.SetLayout(loaded.layoutMode).IsOk());
    EXPECT_FALSE(controller.PersistenceDirty());
    ASSERT_TRUE(controller.Activate(2).IsOk());
    EXPECT_TRUE(controller.PersistenceDirty());
    controller.AcknowledgePersistenceWrite();
    EXPECT_FALSE(controller.PersistenceDirty());
    ASSERT_TRUE(controller.SetProjection(2, ViewportProjection::Right).IsOk());
    EXPECT_TRUE(controller.PersistenceDirty());
    controller.AcknowledgePersistenceWrite();
    EXPECT_FALSE(controller.PersistenceDirty());
    auto camera = controller.Camera(3);
    camera.position.x += 3;
    ASSERT_TRUE(controller.SetCamera(3, camera).IsOk());
    EXPECT_TRUE(controller.PersistenceDirty());
    controller.AcknowledgePersistenceWrite();
    EXPECT_FALSE(controller.PersistenceDirty());
    camera.orthographicHeight *= 2;
    ASSERT_TRUE(controller.SetCamera(3, camera).IsOk());
    EXPECT_TRUE(controller.PersistenceDirty());
    controller.AcknowledgePersistenceWrite();
    EXPECT_FALSE(controller.PersistenceDirty());
    camera.focusDistance += 3;
    ASSERT_TRUE(controller.SetCamera(3, camera).IsOk());
    EXPECT_TRUE(controller.PersistenceDirty());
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

    auto chromeBinding = binding;
    chromeBinding.geometry.chromeRects[0] = {.min = {350, 250}, .max = {450, 350}};
    pointer.data.mouseMove.position.desktop = {.x = 400, .y = 300};
    auto chrome = ResolveSceneViewportEventTarget(chromeBinding, pointer);
    ASSERT_TRUE(chrome.IsOk());
    EXPECT_EQ(chrome.Unwrap(), SceneViewportEventTarget::None);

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
    auto camera = controller.ActiveCamera();
    camera.position = {3.0F, 4.0F, 5.0F};
    ASSERT_TRUE(controller.SetCamera(0, camera).IsOk());
    const auto cameraBefore = controller.ActiveCamera();
    const auto selectedEntity = duct::core::GenerateSceneEntityIdV4();
    const std::array selected{selectedEntity};
    auto frame = Frame();
    frame.selectedEntities = selected;

    controller.BeginViewportLayoutFrame();
    ASSERT_TRUE(controller.ObserveViewportPane(0, Window(1), Geometry(900.0F, 500.0F)).IsOk());
    ASSERT_TRUE(controller.ActivePane().has_value());
    EXPECT_EQ(controller.ActivePane()->renderSize.width, 900U);

    controller.BeginViewportLayoutFrame();
    ASSERT_TRUE(
        controller.ObserveViewportPane(0, Window(2), Geometry(1200.0F, 700.0F, 1.25F)).IsOk());
    ASSERT_TRUE(controller.ActivePane().has_value());
    EXPECT_EQ(controller.ActivePane()->window, Window(2));
    EXPECT_EQ(controller.ActivePane()->renderSize.width, 1500U);
    EXPECT_EQ(controller.ActivePane()->renderSize.height, 875U);
    EXPECT_EQ(controller.ActiveCamera().position, cameraBefore.position);
    ASSERT_EQ(frame.selectedEntities.size(), 1U);
    EXPECT_EQ(frame.selectedEntities.front(), selectedEntity);
}

TEST(EditorSceneViewportIntegration, ViewportObservationTracksHover) {
    ViewportController controller;
    controller.BeginViewportLayoutFrame();
    ASSERT_TRUE(controller.ObserveViewportPane(0, Window(1), Geometry(900.0F, 500.0F)).IsOk());
    EXPECT_TRUE(controller.ActivePaneHovered());
}

TEST(EditorSceneViewportIntegration, LayoutKeepsSlotIdentitiesAndRetainsOnlyVisibleObservations) {
    ViewportController controller;
    ASSERT_TRUE(controller.SetLayout(scene_viewport::LayoutMode::Four).IsOk());
    std::array<duct::render::OutputId, 4> ids;
    for (std::size_t slot = 0; slot < 4; ++slot) {
        ids[slot] = ViewportController::OutputId(slot);
        for (std::size_t previous = 0; previous < slot; ++previous) {
            EXPECT_NE(ids[slot], ids[previous]);
        }
        ASSERT_TRUE(
            controller.ObserveViewportPane(slot, Window(1), Geometry(800.0F - 100.0F * slot, 600))
                .IsOk());
    }
    auto camera = controller.Camera(3);
    camera.orthographicHeight = 7.0F;
    ASSERT_TRUE(controller.SetCamera(3, camera).IsOk());
    ASSERT_TRUE(controller.Activate(3).IsOk());
    ASSERT_TRUE(controller.SetLayout(scene_viewport::LayoutMode::Single).IsOk());
    EXPECT_EQ(controller.ViewCount(), 1U);
    EXPECT_EQ(controller.State().activeSlot, 0U);
    ASSERT_TRUE(controller.Pane(0));
    for (std::size_t slot = 1; slot < 4; ++slot)
        EXPECT_FALSE(controller.Pane(slot));
    EXPECT_TRUE(controller.Activate(1).IsErr());
    ASSERT_TRUE(controller.SetLayout(scene_viewport::LayoutMode::Three).IsOk());
    EXPECT_EQ(controller.ViewCount(), 3U);
    EXPECT_EQ(controller.Camera(0).projection, ViewportProjection::Perspective);
    EXPECT_EQ(controller.Camera(3).projection, ViewportProjection::Right);
    ASSERT_TRUE(controller.SetLayout(scene_viewport::LayoutMode::Four).IsOk());
    EXPECT_FLOAT_EQ(controller.Camera(3).orthographicHeight, 7.0F);
    for (std::size_t slot = 0; slot < 4; ++slot) {
        EXPECT_EQ(ViewportController::OutputId(slot), ids[slot]);
    }
}

TEST(EditorSceneViewportIntegration, LeftAndRightUseTheZYGridAndConstructionPlane) {
    duct::tests::ui_draw::Context draw;
    ASSERT_TRUE(draw.Initialize().IsOk());
    ViewportController controller;
    for (const auto projection : {ViewportProjection::Left, ViewportProjection::Right}) {
        SCOPED_TRACE(static_cast<int>(projection));
        ASSERT_TRUE(controller.SetProjection(0, projection).IsOk());
        auto config = controller.BuildAnalyticGridOverlayConfig(0, draw.theme);
        ASSERT_TRUE(config.IsOk()) << config.GetError().Message();
        EXPECT_EQ(config.Unwrap().plane, duct::render_overlays::GridPlane::ZY);
        EXPECT_EQ(controller.ConstructionPlane(0).normal, (duct::math::float3{1, 0, 0}));
    }
}

TEST(EditorSceneViewportIntegration, ProjectionSwitchUsesExplicitFocusAndSavedAngles) {
    ViewportController controller;
    auto camera = controller.ActiveCamera();
    camera.projection = ViewportProjection::Front;
    camera.position = {0, 0, 9};
    camera.focusDistance = 9;
    camera.yawRadians = 0.6F;
    camera.pitchRadians = -0.2F;
    ASSERT_TRUE(controller.SetCamera(0, camera).IsOk());
    ASSERT_TRUE(controller.SetProjection(0, ViewportProjection::Top).IsOk());
    EXPECT_EQ(controller.ActiveCamera().position, (duct::math::float3{0, 9, 0}));
    ASSERT_TRUE(controller.SetProjection(0, ViewportProjection::Front).IsOk());
    EXPECT_EQ(controller.ActiveCamera().position, (duct::math::float3{0, 0, 9}));
    ASSERT_TRUE(controller.SetProjection(0, ViewportProjection::Perspective).IsOk());
    EXPECT_FLOAT_EQ(controller.ActiveCamera().yawRadians, 0.6F);
    EXPECT_FLOAT_EQ(controller.ActiveCamera().pitchRadians, -0.2F);
}

TEST(EditorSceneViewportIntegration, LevelProjectionSwitchesPreserveFocusAndPositionAcrossCycles) {
    for (const auto position : {duct::math::float3{0, 0, 8}, duct::math::float3{2, 0, 8}}) {
        ViewportController controller;
        auto initial = controller.ActiveCamera();
        initial.position = position;
        initial.focusDistance = 8;
        initial.yawRadians = 0;
        initial.pitchRadians = 0;
        ASSERT_TRUE(controller.SetCamera(0, initial).IsOk());
        const auto& camera = controller.ActiveCamera();
        ASSERT_TRUE(controller.ObserveViewportPane(0, Window(1), Geometry(1600, 900)).IsOk());
        const auto focus = position + duct::math::float3{0, 0, -8};
        const std::array projections{ViewportProjection::Top, ViewportProjection::Front,
                                     ViewportProjection::Left, ViewportProjection::Right,
                                     ViewportProjection::Perspective};
        std::array<duct::math::float3, 5> firstPositions{};
        for (int cycle = 0; cycle < 32; ++cycle) {
            SCOPED_TRACE(cycle);
            for (std::size_t index = 0; index < projections.size(); ++index) {
                ASSERT_TRUE(controller.SetProjection(0, projections[index]).IsOk());
                const auto axes = BuildViewportCameraAxes(camera);
                EXPECT_EQ(camera.position + axes.forward * camera.focusDistance, focus);
                if (cycle == 0)
                    firstPositions[index] = camera.position;
                else
                    EXPECT_EQ(camera.position, firstPositions[index]);
            }
            EXPECT_EQ(camera.position, position);
        }
    }
}

TEST(EditorSceneViewportIntegration,
     ProjectionSwitchPreservesScaleAndUsesOrthographicZoomOnReturn) {
    ViewportController controller;
    auto initial = controller.ActiveCamera();
    initial.position = {0, 0, 8};
    initial.focusDistance = 8;
    ASSERT_TRUE(controller.SetCamera(0, initial).IsOk());
    const auto& camera = controller.ActiveCamera();
    ASSERT_TRUE(controller.ObserveViewportPane(0, Window(1), Geometry(1600, 900)).IsOk());
    auto perspective = controller.BuildActiveCameraView();
    ASSERT_TRUE(perspective.IsOk());
    ASSERT_TRUE(controller.SetProjection(0, ViewportProjection::Front).IsOk());
    auto orthographic = controller.BuildActiveCameraView();
    ASSERT_TRUE(orthographic.IsOk());
    EXPECT_NEAR(orthographic.Unwrap().projectionMatrix.m[0][0],
                perspective.Unwrap().projectionMatrix.m[0][0] / 8.0F, 0.000001F);
    EXPECT_NEAR(orthographic.Unwrap().projectionMatrix.m[1][1],
                perspective.Unwrap().projectionMatrix.m[1][1] / 8.0F, 0.000001F);
    auto zoomed = camera;
    zoomed.orthographicHeight *= 2;
    ASSERT_TRUE(controller.SetCamera(0, zoomed).IsOk());
    ASSERT_TRUE(controller.SetProjection(0, ViewportProjection::Perspective).IsOk());
    EXPECT_FLOAT_EQ(camera.focusDistance, 16);
    EXPECT_EQ(camera.position, (duct::math::float3{0, 0, 16}));
    EXPECT_EQ(camera.position + BuildViewportCameraAxes(camera).forward * camera.focusDistance,
              (duct::math::float3{}));
}

TEST(EditorSceneViewportIntegration,
     ProjectionSwitchClampsFocusAndRejectsNonFiniteWithoutMutation) {
    ViewportController controller;
    auto initial = controller.ActiveCamera();
    initial.focusDistance = 0;
    ASSERT_TRUE(controller.SetCamera(0, initial).IsOk());
    const auto& camera = controller.ActiveCamera();
    ASSERT_TRUE(controller.SetProjection(0, ViewportProjection::Top).IsOk());
    EXPECT_EQ(camera.focusDistance, kMinimumViewportFocusDistance);
    for (const float invalid :
         {std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        const auto before = camera;
        auto rejected = camera;
        rejected.focusDistance = invalid;
        EXPECT_TRUE(controller.SetCamera(0, rejected).IsErr());
        EXPECT_TRUE(BuildSceneCameraView(rejected, 640, 480).IsErr());
        EXPECT_EQ(camera.focusDistance, before.focusDistance);
        EXPECT_EQ(camera.position, before.position);
        EXPECT_EQ(camera.projection, before.projection);
        EXPECT_EQ(camera.orthographicHeight, before.orthographicHeight);
    }
}

TEST(EditorSceneViewportIntegration, OverlayCameraViewUsesCurrentPaneSizeNotLastValidSize) {
    ViewportController firstFrame;
    EXPECT_FALSE(firstFrame.ActiveCameraSize().has_value());
    auto firstSize = ViewportController::MakeRenderSize(1200.0F, 700.0F, 1.0F);
    ASSERT_TRUE(firstSize.IsOk()) << firstSize.GetError().Message();
    auto firstView = firstFrame.BuildCameraView(0, firstSize.Unwrap());
    ASSERT_TRUE(firstView.IsOk()) << firstView.GetError().Message();

    ViewportController controller;
    controller.BeginViewportLayoutFrame();
    ASSERT_TRUE(controller.ObserveViewportPane(0, Window(1), Geometry(900.0F, 500.0F)).IsOk());
    auto staleView = controller.BuildActiveCameraView();
    ASSERT_TRUE(staleView.IsOk()) << staleView.GetError().Message();

    auto currentSize = ViewportController::MakeRenderSize(1200.0F, 700.0F, 1.0F);
    ASSERT_TRUE(currentSize.IsOk()) << currentSize.GetError().Message();
    EXPECT_EQ(currentSize.Unwrap().width, 1200U);
    EXPECT_EQ(currentSize.Unwrap().height, 700U);
    auto currentView = controller.BuildCameraView(0, currentSize.Unwrap());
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

TEST(EditorSceneViewportIntegration, PrimaryOnlyPresentationPreservesEverySplitAndActiveSlot) {
    for (const auto layout :
         {scene_viewport::LayoutMode::TwoColumns, scene_viewport::LayoutMode::TwoRows,
          scene_viewport::LayoutMode::Three, scene_viewport::LayoutMode::Four}) {
        SCOPED_TRACE(static_cast<int>(layout));
        ViewportController controller;
        ASSERT_TRUE(controller.SetLayout(layout).IsOk());
        const auto count = controller.ViewCount();
        ASSERT_TRUE(controller.Activate(count - 1).IsOk());
        controller.AcknowledgePersistenceWrite();
        const auto original = controller.State();
        controller.FreezeActiveSlot(true);
        controller.SetPrimaryOnly(true);
        EXPECT_EQ(controller.ViewCount(), 1U);
        EXPECT_EQ(controller.DisplayActiveSlot(), 0U);
        EXPECT_EQ(controller.DisplayState().layoutMode, scene_viewport::LayoutMode::Single);
        EXPECT_EQ(controller.State(), original);
        EXPECT_FALSE(controller.PersistenceDirty());
        ASSERT_TRUE(controller.Activate(0).IsOk());
        EXPECT_EQ(controller.State().activeSlot, count - 1);
        controller.SetPrimaryOnly(false);
        EXPECT_EQ(controller.ViewCount(), count);
        EXPECT_EQ(controller.DisplayActiveSlot(), count - 1);
        EXPECT_EQ(controller.State(), original);
    }
}
