#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "editor-app/app/product/diagnostics/editor_output_log_store.h"
#include "editor-app/app/product/dispatch/editor_input_ownership.h"
#include "editor-app/app/product/projection/editor_output_log_projector.h"
#include "editor-app/app/workbench/editor_workbench.h"
#include "tests/unit/editor_app/editor_box_resource_test_support.h"

#include "engine/application/engine_context.h"
#include "engine/application/event_routing.h"
#include "engine/application/render_path.h"
#include "engine/core/log/log.h"
#include "engine/core/log/recent_log.h"
#include "engine/ecs/world.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_binding_registry.h"
#include "engine/ui/editor_framework/editor_builtin_actions.h"
#include "engine/ui/editor_framework/editor_input_system.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace duct::editor {
namespace {

[[nodiscard]] auto Contains(std::span<const editor_framework::InputContext> contexts,
                            editor_framework::InputContext value) -> bool {
    for (const auto context : contexts) {
        if (context == value) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto MakeKey(platform::EventType type, platform::KeyCode key) -> platform::Event {
    platform::Event event;
    event.type = type;
    event.data.key.key = static_cast<std::int32_t>(key);
    return event;
}

class WorkbenchKeyboardRenderPath final : public app::IRenderPath {
  public:
    explicit WorkbenchKeyboardRenderPath(Workbench& workbench) : workbench_(&workbench) {}

    auto Name() const noexcept -> std::string_view override { return "workbench-keyboard"; }
    auto Tick(app::EngineContext&) -> Result<void> override { return Result<void>::Ok(); }
    auto BuildFrameGraph(app::RenderPathFrameContext&) -> Result<void> override {
        return Result<void>::Ok();
    }
    void OnFramebufferResized(app::EngineContext&, std::uint32_t, std::uint32_t) override {}
    void Shutdown(app::RenderPathShutdownContext) override {}

    auto HandleEvent(app::EngineContext& engine, const platform::Event& event)
        -> Result<app::EventDisposition> override {
        return workbench_->HandleEvent(engine, event);
    }

  private:
    Workbench* workbench_ = nullptr;
};

class SupplementalWindowOwner final : public app::ISupplementalPresentationPath {
  public:
    [[nodiscard]] bool OwnsSupplementalWindow(platform::WindowId window) const noexcept override {
        return window == supplementalWindow;
    }

    [[nodiscard]] auto CollectPresentationTargets(app::EngineContext&)
        -> Result<std::vector<rhi::PresentationTargetHandle>> override {
        return Result<std::vector<rhi::PresentationTargetHandle>>::Ok({});
    }

    [[nodiscard]] auto OnSupplementalFrameOutcome(app::EngineContext&,
                                                  const app::SupplementalFrameOutcome&)
        -> Result<void> override {
        return Result<void>::Ok();
    }

    [[nodiscard]] auto ServiceSupplementalRetirements(app::EngineContext&)
        -> Result<void> override {
        return Result<void>::Ok();
    }

    platform::WindowId supplementalWindow{2, 1};
};

TEST(EditorSceneEditingClosure, ViewportToolShortcutsDoNotShareNavigationCapture) {
    ecs::World world;
    scene::World sceneWorld(world);
    app::EngineContext engine{.world = &world, .sceneWorld = &sceneWorld};
    test_support::BoxResourceHarness editorBox;
    ASSERT_TRUE(editorBox.Initialize().IsOk());
    editorBox.Bind(engine);
    Workbench workbench;
    SettingsSession settings;
    ASSERT_TRUE(workbench.Initialize(engine, {.settings = &settings}).IsOk())
        << "Workbench Initialize failed";
    workbench.SetInputCaptureState({
        .imguiInitialized = true,
        .wantTextInput = false,
    });

    platform::Input input;
    input.BeginFrame();
    engine.input = &input;
    WorkbenchKeyboardRenderPath path{workbench};

    const auto down = MakeKey(platform::EventType::KeyDown, platform::KeyCode::W);
    auto decision = app::RouteEventDecision(down, &path, engine);
    EXPECT_TRUE(decision.consumed);
    EXPECT_FALSE(decision.applyToInput);
    if (decision.applyToInput) {
        input.ApplyEvent(down);
    }
    EXPECT_FALSE(input.IsKeyDown(platform::KeyCode::W));
    EXPECT_FALSE(input.WasKeyPressed(platform::KeyCode::W));

    const auto captured = ActiveInputContexts({.navigationCaptured = true});
    EXPECT_TRUE(Contains(captured, editor_framework::InputContext::Viewport));
    EXPECT_FALSE(Contains(captured, editor_framework::InputContext::Workspace));
    EXPECT_FALSE(Contains(captured, editor_framework::InputContext::Gizmo));

    editor_framework::ActionRegistry actions;
    editor_framework::BindingRegistry bindings{actions};
    editor_framework::InputSystem inputSystem{actions, bindings};
    ASSERT_TRUE(editor_framework::RegisterBuiltinActionsAndBindings(actions, bindings).IsOk());
    auto capturedTrigger =
        inputSystem.ResolveTriggerEvent({.event = down, .activeContexts = captured});
    ASSERT_TRUE(capturedTrigger.IsOk()) << capturedTrigger.GetError().Message();
    EXPECT_FALSE(capturedTrigger.Unwrap().claimed);

    workbench.Shutdown(engine, WorkbenchShutdownPolicy::DiscardTransientState);
}

TEST(EditorSceneEditingClosure, TextInputBlocksToolKeysBeforePlatformInput) {
    ecs::World world;
    scene::World sceneWorld(world);
    app::EngineContext engine{.world = &world, .sceneWorld = &sceneWorld};
    test_support::BoxResourceHarness editorBox;
    ASSERT_TRUE(editorBox.Initialize().IsOk());
    editorBox.Bind(engine);
    Workbench workbench;
    SettingsSession settings;
    ASSERT_TRUE(workbench.Initialize(engine, {.settings = &settings}).IsOk())
        << "Workbench Initialize failed";
    workbench.SetInputCaptureState({
        .imguiInitialized = true,
        .wantTextInput = true,
    });

    platform::Input input;
    input.BeginFrame();
    engine.input = &input;
    WorkbenchKeyboardRenderPath path{workbench};

    const auto down = MakeKey(platform::EventType::KeyDown, platform::KeyCode::W);
    auto decision = app::RouteEventDecision(down, &path, engine);
    EXPECT_TRUE(decision.consumed);
    EXPECT_FALSE(decision.applyToInput);
    if (decision.applyToInput) {
        input.ApplyEvent(down);
    }
    EXPECT_FALSE(input.IsKeyDown(platform::KeyCode::W));
    EXPECT_FALSE(input.WasKeyPressed(platform::KeyCode::W));

    workbench.Shutdown(engine, WorkbenchShutdownPolicy::DiscardTransientState);
}

TEST(EditorSceneEditingClosure, CaptureGateIsInstalledAtFrameResolutionAndReadOnlyForEvents) {
    // SetInputCaptureState is the frame-resolution writer that EditorRenderPath calls after
    // ImGui's NewFrame. Event arbitration reads the most recent install and never writes it, so a
    // same-frame click that focuses a text field takes effect at the next frame's resolution.
    // This test drives the workbench writer directly; it does not run EditorRenderPath.
    ecs::World world;
    scene::World sceneWorld(world);
    app::EngineContext engine{
        .primaryWindowId = {1, 1}, .world = &world, .sceneWorld = &sceneWorld};
    test_support::BoxResourceHarness editorBox;
    ASSERT_TRUE(editorBox.Initialize().IsOk());
    editorBox.Bind(engine);
    Workbench workbench;
    SettingsSession settings;
    ASSERT_TRUE(workbench.Initialize(engine, {.settings = &settings}).IsOk());
    workbench.SetInputCaptureState({.imguiInitialized = true, .wantTextInput = false});
    WorkbenchKeyboardRenderPath path{workbench};

    platform::Event click;
    click.type = platform::EventType::MouseButtonDown;
    click.windowId = engine.primaryWindowId;
    click.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Left);
    auto clickDecision = app::RouteEventDecision(click, &path, engine);
    EXPECT_TRUE(clickDecision.consumed);

    // J is not bound to a shortcut; it only stays out of platform::Input while a text gate holds.
    const auto key = MakeKey(platform::EventType::KeyDown, platform::KeyCode::J);
    auto before = app::RouteEventDecision(key, &path, engine);
    EXPECT_FALSE(before.consumed);
    EXPECT_TRUE(before.applyToInput);

    // The routed click did not write the gate either: an unbound key still reaches platform::Input.
    const auto unbound = MakeKey(platform::EventType::KeyDown, platform::KeyCode::K);
    auto afterClick = app::RouteEventDecision(unbound, &path, engine);
    EXPECT_FALSE(afterClick.consumed);
    EXPECT_TRUE(afterClick.applyToInput);

    // A new frame resolution is the only writer: the same key is now gated by text input.
    workbench.SetInputCaptureState({.imguiInitialized = true, .wantTextInput = true});
    auto after = app::RouteEventDecision(key, &path, engine);
    EXPECT_TRUE(after.consumed);
    EXPECT_FALSE(after.applyToInput);

    workbench.Shutdown(engine, WorkbenchShutdownPolicy::DiscardTransientState);
}

TEST(EditorSceneEditingClosure, IdleEscapeIsConsumedInPrimaryAndSupplementalWindows) {
    ecs::World world;
    scene::World sceneWorld(world);
    app::EngineContext engine{
        .primaryWindowId = {1, 1}, .world = &world, .sceneWorld = &sceneWorld};
    test_support::BoxResourceHarness editorBox;
    ASSERT_TRUE(editorBox.Initialize().IsOk());
    editorBox.Bind(engine);
    Workbench workbench;
    SettingsSession settings;
    ASSERT_TRUE(workbench.Initialize(engine, {.settings = &settings}).IsOk());
    workbench.SetInputCaptureState({.imguiInitialized = true});
    WorkbenchKeyboardRenderPath path{workbench};
    SupplementalWindowOwner supplemental;

    auto escape = MakeKey(platform::EventType::KeyDown, platform::KeyCode::Escape);
    escape.windowId = engine.primaryWindowId;
    auto primary = app::RouteApplicationEventDecision(escape, &path, &supplemental, engine);
    ASSERT_TRUE(primary.IsOk()) << primary.GetError().Message();
    EXPECT_TRUE(primary.Unwrap().consumed);
    EXPECT_FALSE(primary.Unwrap().requestQuit);

    escape.windowId = supplemental.supplementalWindow;
    auto secondary = app::RouteApplicationEventDecision(escape, &path, &supplemental, engine);
    ASSERT_TRUE(secondary.IsOk()) << secondary.GetError().Message();
    EXPECT_TRUE(secondary.Unwrap().consumed);
    EXPECT_TRUE(secondary.Unwrap().routedToSupplementalOwner);
    EXPECT_FALSE(secondary.Unwrap().requestQuit);

    workbench.Shutdown(engine, WorkbenchShutdownPolicy::DiscardTransientState);
}

TEST(EditorSceneEditingClosure, UnchangedOutputLogDoesNotRebuildProjection) {
    (void)log::Shutdown();
    ASSERT_TRUE(log::Init({.enableConsoleSink = false, .enableFileSink = false}).IsOk());
    log::SetLevel(log::Level::Verbose);
    OutputLogUiState state;
    OutputLogStore store;
    ASSERT_TRUE(store.Sync(state, true).IsOk());
    ASSERT_TRUE(store.Sync(state, true).IsOk());
    const auto idle = store.LastSyncStats();
    EXPECT_TRUE(idle.reusedIdle);
    EXPECT_FALSE(idle.copiedDelta);
    EXPECT_FALSE(idle.formattedEntries);
    EXPECT_FALSE(idle.rebuiltFilter);
    const auto sequence = log::SnapshotRecentEntries().nextSequence;
    for (int frame = 0; frame < 600; ++frame) {
        ASSERT_TRUE(store.Sync(state, true).IsOk());
        EXPECT_TRUE(store.LastSyncStats().reusedIdle);
    }
    EXPECT_EQ(log::SnapshotRecentEntries().nextSequence, sequence);
    EXPECT_TRUE(log::Shutdown().IsOk());
}

} // namespace
} // namespace duct::editor
