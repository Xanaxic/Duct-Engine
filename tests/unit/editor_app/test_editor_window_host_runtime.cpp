#include "editor-app/app/workspace/editor_window_host_runtime.h"

#include "engine/platform/window_chrome_internal.h"

#include <gtest/gtest.h>

#include <optional>
#include <span>
#include <utility>

namespace {

using namespace duct::editor;

class FakeManagedWindowPlatform final : public IEditorManagedWindowPlatform {
  public:
    duct::dgui::DguiPlatformViewportInfo info{
        .id = duct::dgui::DguiPlatformViewportId{700},
        .windowId = duct::platform::WindowId{.index = 5, .generation = 2},
        .kind = duct::dgui::DguiPlatformViewportKind::Auxiliary,
        .logicalWidth = 960,
        .logicalHeight = 640,
        .dpiScale = 1.0F,
        .active = true,
        .focused = true,
    };
    duct::platform::WindowChromeCapabilities capabilities{
        .borderless = true,
        .customEditorChrome = true,
        .snapLayoutHitTest = true,
        .clientChromeHitTest = true,
    };
    std::optional<duct::platform::WindowHitTestProvider> submittedProvider;
    std::size_t queryCount = 0;
    std::size_t configureCount = 0;
    std::size_t submitCount = 0;
    std::size_t minimizeCount = 0;
    std::size_t maximizeCount = 0;

    auto QueryPlatformViewport(duct::dgui::DguiPlatformViewportId viewport) const
        -> duct::Result<duct::dgui::DguiPlatformViewportInfo> override {
        ++const_cast<FakeManagedWindowPlatform*>(this)->queryCount;
        if (viewport != info.id) {
            return duct::Result<duct::dgui::DguiPlatformViewportInfo>::Err(
                duct::ErrorCode::InvalidData, "unknown viewport", duct::ErrorSubsystem::Editor);
        }
        return duct::Result<duct::dgui::DguiPlatformViewportInfo>::Ok(info);
    }

    auto ConfigureCustomChrome(duct::dgui::DguiPlatformViewportId viewport)
        -> duct::Result<duct::platform::WindowChromeCapabilities> override {
        ++configureCount;
        if (viewport != info.id) {
            return duct::Result<duct::platform::WindowChromeCapabilities>::Err(
                duct::ErrorCode::InvalidData, "unknown viewport", duct::ErrorSubsystem::Editor);
        }
        return duct::Result<duct::platform::WindowChromeCapabilities>::Ok(capabilities);
    }

    auto SubmitHitTestProvider(duct::dgui::DguiPlatformViewportId viewport,
                               duct::platform::WindowHitTestProvider provider)
        -> duct::Result<void> override {
        if (viewport != info.id) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "unknown viewport",
                                           duct::ErrorSubsystem::Editor);
        }
        ++submitCount;
        submittedProvider = std::move(provider);
        return duct::Result<void>::Ok();
    }

    auto Minimize(duct::dgui::DguiPlatformViewportId viewport) -> duct::Result<void> override {
        if (viewport != info.id) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "unknown viewport",
                                           duct::ErrorSubsystem::Editor);
        }
        ++minimizeCount;
        return duct::Result<void>::Ok();
    }

    auto MaximizeOrRestore(duct::dgui::DguiPlatformViewportId viewport)
        -> duct::Result<void> override {
        if (viewport != info.id) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "unknown viewport",
                                           duct::ErrorSubsystem::Editor);
        }
        ++maximizeCount;
        return duct::Result<void>::Ok();
    }
};

[[nodiscard]] auto HostId(std::uint64_t value) -> EditorWindowHostId {
    return EditorWindowHostId{value};
}

[[nodiscard]] auto ReadyWindow(bool closeRequested = false)
    -> duct::dgui::DguiAuxiliaryHostWindowResult {
    return duct::dgui::DguiAuxiliaryHostWindowResult{
        .visible = true,
        .focused = true,
        .closeRequested = closeRequested,
        .platformWindowReady = true,
        .platformViewport = duct::dgui::DguiPlatformViewportId{700},
        .dpiScale = 1.0F,
        .windowRect = {.min = {.x = 100.0F, .y = 100.0F}, .max = {.x = 1060.0F, .y = 740.0F}},
        .chromeRect = {.min = {.x = 100.0F, .y = 100.0F}, .max = {.x = 1060.0F, .y = 132.0F}},
        .contentRect = {.min = {.x = 100.0F, .y = 132.0F}, .max = {.x = 1060.0F, .y = 740.0F}},
    };
}

[[nodiscard]] auto Chrome(duct::editor_widgets::DuctSecondaryWindowChromeKind kind,
                          duct::editor_widgets::DuctSecondaryWindowChromeAction action)
    -> duct::editor_widgets::DuctSecondaryWindowChromeResult {
    auto layout = duct::editor_widgets::BuildDuctSecondaryWindowChromeLayout(
        duct::editor_widgets::DuctSecondaryWindowChromeLayoutDesc{
            .kind = kind,
            .logicalWidth = 960,
            .titleBarHeight = 32,
            .buttonWidth = 46,
        });
    EXPECT_TRUE(layout.IsOk()) << layout.GetError().Message();
    return duct::editor_widgets::DuctSecondaryWindowChromeResult{
        .action = action,
        .layout = layout.Unwrap(),
    };
}

TEST(EditorWindowHostRuntime, SubmitsPerWindowHitTestWithCaptionExclusionsAndResizeFallbacks) {
    FakeManagedWindowPlatform platform;
    EditorChromeController chromeController;
    EditorWindowHostRuntime runtime;
    ASSERT_TRUE(runtime
                    .RegisterHost(EditorWindowHostRegistration{
                        .id = HostId(1),
                        .kind = EditorWindowHostKind::Workspace,
                    })
                    .IsOk());

    auto prepared = runtime.PrepareFrame(platform, chromeController, HostId(1), ReadyWindow());
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    EXPECT_FALSE(prepared.Unwrap().awaitingPlatformWindow);
    EXPECT_TRUE(prepared.Unwrap().active);
    EXPECT_EQ(platform.configureCount, 1U);
    const duct::editor_widgets::DuctWindowChromeRect workspaceTab{
        .x = 160.0F, .y = 0.0F, .width = 300.0F, .height = 32.0F};
    const auto decision = runtime.FinalizeFrame(
        platform, chromeController, prepared.Unwrap(),
        Chrome(duct::editor_widgets::DuctSecondaryWindowChromeKind::Workspace,
               duct::editor_widgets::DuctSecondaryWindowChromeAction::None),
        std::span<const duct::editor_widgets::DuctWindowChromeRect>{&workspaceTab, 1});

    ASSERT_TRUE(decision.IsOk()) << decision.GetError().Message();
    EXPECT_FALSE(decision.Unwrap().intent.has_value());
    ASSERT_TRUE(platform.submittedProvider.has_value());
    const auto& provider = *platform.submittedProvider;
    EXPECT_EQ(duct::platform::detail::ResolveWindowHitTestRegion(provider, 960, 640, 200, 20),
              duct::platform::WindowHitTestRegion::Client);
    EXPECT_EQ(duct::platform::detail::ResolveWindowHitTestRegion(provider, 960, 640, 600, 20),
              duct::platform::WindowHitTestRegion::Caption);
    EXPECT_EQ(duct::platform::detail::ResolveWindowHitTestRegion(provider, 960, 640, 880, 20),
              duct::platform::WindowHitTestRegion::MaximizeButton);
    EXPECT_EQ(duct::platform::detail::ResolveWindowHitTestRegion(provider, 960, 640, 0, 0),
              duct::platform::WindowHitTestRegion::ResizeTopLeft);
    EXPECT_EQ(duct::platform::detail::ResolveWindowHitTestRegion(provider, 960, 640, 959, 639),
              duct::platform::WindowHitTestRegion::ResizeBottomRight);
}

TEST(EditorWindowHostRuntime, DoesNotPretendAProvisionalViewportIsReady) {
    FakeManagedWindowPlatform platform;
    EditorChromeController chromeController;
    EditorWindowHostRuntime runtime;
    ASSERT_TRUE(runtime
                    .RegisterHost(EditorWindowHostRegistration{
                        .id = HostId(2),
                        .kind = EditorWindowHostKind::Workspace,
                    })
                    .IsOk());
    auto provisional = ReadyWindow();
    provisional.platformWindowReady = false;

    auto prepared = runtime.PrepareFrame(platform, chromeController, HostId(2), provisional);

    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    EXPECT_TRUE(prepared.Unwrap().awaitingPlatformWindow);
    EXPECT_FALSE(prepared.Unwrap().active);
    EXPECT_EQ(platform.queryCount, 0U);
    EXPECT_EQ(platform.configureCount, 0U);
}

TEST(EditorWindowHostRuntime, WorkspaceCloseWaitsForReturnCommitBeforeDestruction) {
    FakeManagedWindowPlatform platform;
    EditorChromeController chromeController;
    EditorWindowHostRuntime runtime;
    ASSERT_TRUE(runtime
                    .RegisterHost(EditorWindowHostRegistration{
                        .id = HostId(3),
                        .kind = EditorWindowHostKind::Workspace,
                    })
                    .IsOk());
    auto prepared = runtime.PrepareFrame(platform, chromeController, HostId(3), ReadyWindow());
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    auto decision =
        runtime.FinalizeFrame(platform, chromeController, prepared.Unwrap(),
                              Chrome(duct::editor_widgets::DuctSecondaryWindowChromeKind::Workspace,
                                     duct::editor_widgets::DuctSecondaryWindowChromeAction::Close));

    ASSERT_TRUE(decision.IsOk()) << decision.GetError().Message();
    ASSERT_TRUE(decision.Unwrap().intent.has_value());
    EXPECT_EQ(decision.Unwrap().intent->kind,
              EditorWindowHostIntentKind::ReturnWorkspacesToPrimary);
    auto readyBefore = runtime.IsDestructionReady(HostId(3));
    ASSERT_TRUE(readyBefore.IsOk());
    EXPECT_FALSE(readyBefore.Unwrap());
    EXPECT_TRUE(runtime.CommitCloseIntent(*decision.Unwrap().intent).IsOk());
    auto readyAfter = runtime.IsDestructionReady(HostId(3));
    ASSERT_TRUE(readyAfter.IsOk());
    EXPECT_TRUE(readyAfter.Unwrap());
    EXPECT_TRUE(chromeController.ManagedWindowState(platform.info.windowId).IsOk());
    EXPECT_TRUE(runtime.ReleaseDestroyedHost(chromeController, HostId(3)).IsOk());
    EXPECT_TRUE(chromeController.ManagedWindowState(platform.info.windowId).IsErr());
    EXPECT_TRUE(runtime.IsDestructionReady(HostId(3)).IsErr());
}

TEST(EditorWindowHostRuntime, ToolPlatformCloseHidesPanesAndToolHasNoMinimizeAction) {
    FakeManagedWindowPlatform platform;
    EditorChromeController chromeController;
    EditorWindowHostRuntime runtime;
    ASSERT_TRUE(runtime
                    .RegisterHost(EditorWindowHostRegistration{
                        .id = HostId(4),
                        .kind = EditorWindowHostKind::Tool,
                    })
                    .IsOk());
    auto prepared = runtime.PrepareFrame(platform, chromeController, HostId(4), ReadyWindow(true));
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    auto decision =
        runtime.FinalizeFrame(platform, chromeController, prepared.Unwrap(),
                              Chrome(duct::editor_widgets::DuctSecondaryWindowChromeKind::Tool,
                                     duct::editor_widgets::DuctSecondaryWindowChromeAction::None));

    ASSERT_TRUE(decision.IsOk()) << decision.GetError().Message();
    ASSERT_TRUE(decision.Unwrap().intent.has_value());
    EXPECT_EQ(decision.Unwrap().intent->kind, EditorWindowHostIntentKind::HideHostedPanes);

    EditorWindowHostRuntime secondRuntime;
    ASSERT_TRUE(secondRuntime
                    .RegisterHost(EditorWindowHostRegistration{
                        .id = HostId(5),
                        .kind = EditorWindowHostKind::Tool,
                    })
                    .IsOk());
    auto secondPrepared =
        secondRuntime.PrepareFrame(platform, chromeController, HostId(5), ReadyWindow());
    ASSERT_TRUE(secondPrepared.IsOk()) << secondPrepared.GetError().Message();
    auto invalidMinimize = secondRuntime.FinalizeFrame(
        platform, chromeController, secondPrepared.Unwrap(),
        Chrome(duct::editor_widgets::DuctSecondaryWindowChromeKind::Tool,
               duct::editor_widgets::DuctSecondaryWindowChromeAction::Minimize));
    ASSERT_TRUE(invalidMinimize.IsErr());
    EXPECT_EQ(invalidMinimize.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(platform.minimizeCount, 0U);
}

} // namespace
