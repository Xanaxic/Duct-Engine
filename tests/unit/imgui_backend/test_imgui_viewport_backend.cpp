#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/ui/imgui_backend/imgui_backend.h"
#include "engine/ui/imgui_backend/imgui_backend_fault_injection_internal.h"
#include "engine/ui/imgui_backend/imgui_context.h"
#include "engine/ui/imgui_backend/imgui_platform_input.h"
#include "engine/ui/imgui_backend/imgui_viewport_backend.h"
#include "engine/ui/imgui_backend/imgui_viewport_pointer_state_internal.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <imgui.h>

#include <SDL3/SDL_mouse.h>
#include <gtest/gtest.h>

#include <optional>
#include <utility>
#include <variant>
#include <vector>

#ifndef DUCT_SHADER_DIR
#define DUCT_SHADER_DIR "../../../../shaders"
#endif

namespace {

using duct::imgui_backend::ImGuiBackendDesc;
using duct::imgui_backend::ImGuiContextOwner;
using duct::imgui_backend::ImGuiPlatformInput;
using duct::imgui_backend::ImGuiPlatformViewportId;
using duct::imgui_backend::ImGuiPlatformViewportKind;
using duct::imgui_backend::ImGuiViewportBackend;
using duct::imgui_backend::MultiViewportBudgetDesc;
using duct::imgui_backend::MultiViewportPolicy;
using duct::imgui_backend::detail::ImGuiViewportPointerStateAccess;
using duct::platform::InitDesc;
using duct::platform::Platform;
using duct::platform::PointerRoutingPolicy;
using duct::platform::Window;
using duct::platform::WindowDesc;
using duct::platform::WindowSurfaceIntent;
using duct::tests::rendering::MockDevice;

struct RequiredHarness {
    std::optional<Platform> platform;
    std::optional<Window> window;
    MockDevice device;
    ImGuiContextOwner context;
    ImGuiPlatformInput input;
    ImGuiViewportBackend viewports;

    [[nodiscard]] auto Initialize(PointerRoutingPolicy pointerPolicy) -> duct::Result<void> {
        auto platformResult = Platform::Create(InitDesc{
            .appName = "ImGui Viewport Backend Test",
            .pointerRouting = pointerPolicy,
        });
        if (platformResult.IsErr()) {
            return duct::Result<void>::Err(std::move(platformResult).TakeError());
        }
        platform.emplace(std::move(platformResult).Unwrap());
        auto windowResult = platform->CreateWindow(WindowDesc{
            .title = "ImGui Viewport Backend Main",
            .width = 640,
            .height = 480,
            .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly,
            .initialVisibility = duct::platform::WindowInitialVisibility::Visible,
        });
        if (windowResult.IsErr()) {
            return duct::Result<void>::Err(std::move(windowResult).TakeError());
        }
        window.emplace(std::move(windowResult).Unwrap());
        device.SetBackend(duct::rhi::Backend::D3D12);
        device.SetPrimaryPresentationTarget(640, 480, duct::rhi::Format::B8G8R8A8_UNorm,
                                            window->Id());

        auto contextResult = context.Create();
        if (contextResult.IsErr()) {
            return contextResult;
        }
        auto inputResult = input.Initialize(context.Get(), viewports.SharedPlatformState(), true);
        if (inputResult.IsErr()) {
            context.Destroy();
            return inputResult;
        }
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto InitializeViewports(MultiViewportBudgetDesc budget = {})
        -> duct::Result<void> {
        ImGuiBackendDesc desc{};
        desc.device = &device;
        desc.colorFormat = duct::rhi::Format::B8G8R8A8_UNorm;
        desc.multiViewportPolicy = MultiViewportPolicy::Required;
        desc.platform = &platform.value();
        desc.primaryWindow = &window.value();
        desc.primaryPresentationTarget = device.PrimaryPresentationTarget();
        desc.supplementalWindowSurfaceIntent = WindowSurfaceIntent::NativeHandleOnly;
        desc.multiViewportBudget = budget;
        return viewports.Initialize(context.Get(), desc);
    }

    void Shutdown() {
        viewports.Shutdown();
        input.Shutdown();
        context.Destroy();
        window.reset();
        platform.reset();
    }

    ~RequiredHarness() { Shutdown(); }
};

void ConfigureAuxiliaryViewport(ImGuiViewport& viewport, ImGuiID id) {
    viewport.ID = id;
    viewport.Pos = ImVec2(80.0F, 90.0F);
    viewport.Size = ImVec2(400.0F, 260.0F);
    viewport.ParentViewportId = ImGui::GetMainViewport()->ID;
}

void PrepareMouseSnapshotFrame(ImGuiIO& io) {
    io.DisplaySize = ImVec2(640.0F, 480.0F);
    io.DeltaTime = 1.0F / 60.0F;
    io.ConfigInputTrickleEventQueue = false;
    io.Fonts->AddFontDefault();
    unsigned char* pixels = nullptr;
    int width = 0;
    int height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
}

struct PointerTargetState {
    bool hovered = false;
    bool active = false;
    bool pressed = false;
};

auto DrawPointerTarget(ImVec2 origin) -> PointerTargetState {
    ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);
    ImGui::SetNextWindowPos(origin);
    ImGui::SetNextWindowSize({300.0F, 200.0F});
    ImGui::Begin("pointer hover target", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings);
    ImGui::SetCursorScreenPos({origin.x + 80.0F, origin.y + 80.0F});
    const bool pressed = ImGui::InvisibleButton("target", {80.0F, 60.0F});
    const PointerTargetState result{
        .hovered = ImGui::IsItemHovered(), .active = ImGui::IsItemActive(), .pressed = pressed};
    ImGui::End();
    return result;
}

} // namespace

TEST(ImGuiViewportBackend, PhysicalHoverResumesAfterFocusLossWithoutFocusGain) {
    RequiredHarness harness;
    ASSERT_TRUE(harness.Initialize(PointerRoutingPolicy::CrossWindowDrag).IsOk());
    auto required = harness.InitializeViewports();
    if (required.IsErr() && required.GetError().Code() == duct::ErrorCode::InvalidData &&
        required.GetError().Message() ==
            "Required ImGui multi-viewport capability set is incomplete for this window system")
        GTEST_SKIP() << required.GetError().Message();
    ASSERT_TRUE(required.IsOk()) << required.GetError().Message();
    auto& io = ImGui::GetIO();
    PrepareMouseSnapshotFrame(io);
    const auto origin = ImGui::GetMainViewport()->Pos;
    io.AddFocusEvent(false);
    for (const bool overWindow : {true, true, false, true}) {
        const auto hoveredWindow = overWindow ? std::optional{harness.window->Id()} : std::nullopt;
        auto admission = ImGuiViewportPointerStateAccess::ApplySampledPointerState(
            harness.viewports, harness.input, *harness.window,
            duct::platform::DesktopLogicalPosition{origin.x + 100.0F, origin.y + 100.0F},
            hoveredWindow);
        ASSERT_TRUE(admission.IsOk());
        harness.context.BeginFrame(admission.Unwrap());
        const auto target = DrawPointerTarget(origin);
        if (ImGui::GetFrameCount() > 1)
            EXPECT_EQ(target.hovered, overWindow);
        EXPECT_EQ(io.AppFocusLost, ImGui::GetFrameCount() == 1);
        EXPECT_EQ(io.ConfigFlags & ImGuiConfigFlags_NoMouse, 0);
        ImGui::EndFrame();
        ASSERT_TRUE(harness.viewports.UpdateAfterRender().IsOk());
    }
}

TEST(ImGuiViewportBackend, OcclusionKeepsActivePointerMotionAndRelease) {
    RequiredHarness harness;
    ASSERT_TRUE(harness.Initialize(PointerRoutingPolicy::CrossWindowDrag).IsOk());
    auto required = harness.InitializeViewports();
    if (required.IsErr() && required.GetError().Code() == duct::ErrorCode::InvalidData &&
        required.GetError().Message() ==
            "Required ImGui multi-viewport capability set is incomplete for this window system")
        GTEST_SKIP() << required.GetError().Message();
    ASSERT_TRUE(required.IsOk()) << required.GetError().Message();
    auto& io = ImGui::GetIO();
    PrepareMouseSnapshotFrame(io);
    const auto origin = ImGui::GetMainViewport()->Pos;
    const auto draw = [&](bool overWindow, float offset) {
        const auto hoveredWindow = overWindow ? std::optional{harness.window->Id()} : std::nullopt;
        auto admission = ImGuiViewportPointerStateAccess::ApplySampledPointerState(
            harness.viewports, harness.input, *harness.window,
            duct::platform::DesktopLogicalPosition{origin.x + offset, origin.y + 100.0F},
            hoveredWindow);
        EXPECT_TRUE(admission.IsOk());
        harness.context.BeginFrame(admission.Unwrap());
        const auto target = DrawPointerTarget(origin);
        ImGui::EndFrame();
        EXPECT_TRUE(harness.viewports.UpdateAfterRender().IsOk());
        return target;
    };
    draw(true, 100.0F);
    ASSERT_TRUE(draw(true, 100.0F).hovered);
    io.AddMouseButtonEvent(0, true);
    ASSERT_TRUE(draw(true, 100.0F).active);
    const auto outside = draw(false, 110.0F);
    EXPECT_FALSE(outside.hovered);
    EXPECT_TRUE(outside.active);
    EXPECT_FLOAT_EQ(io.MousePos.x, origin.x + 110.0F);
    EXPECT_FLOAT_EQ(io.MouseDelta.x, 10.0F);
    io.AddMouseButtonEvent(0, false);
    const auto released = draw(false, 110.0F);
    EXPECT_FALSE(released.active);
    EXPECT_FALSE(released.pressed);
    EXPECT_TRUE(ImGui::IsMouseReleased(0));
    EXPECT_FLOAT_EQ(io.MousePos.x, origin.x + 110.0F);
}

TEST(ImGuiViewportBackend, DisabledInstallsNoViewportCallbacksOrFlags) {
    ImGuiContextOwner context;
    ASSERT_TRUE(context.Create().IsOk());
    ImGuiPlatformInput input;
    ImGuiViewportBackend viewports;
    ASSERT_TRUE(input.Initialize(context.Get(), viewports.SharedPlatformState(), false).IsOk());

    ImGuiBackendDesc desc{};
    desc.multiViewportPolicy = MultiViewportPolicy::Disabled;
    ASSERT_TRUE(viewports.Initialize(context.Get(), desc).IsOk());

    ImGui::SetCurrentContext(context.Get());
    const ImGuiIO& io = ImGui::GetIO();
    const ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    EXPECT_EQ(io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable, 0);
    EXPECT_EQ(io.BackendFlags & ImGuiBackendFlags_PlatformHasViewports, 0);
    EXPECT_EQ(io.BackendFlags & ImGuiBackendFlags_RendererHasViewports, 0);
    EXPECT_EQ(platformIo.Platform_CreateWindow, nullptr);
    EXPECT_EQ(platformIo.Renderer_CreateWindow, nullptr);

    viewports.Shutdown();
    input.Shutdown();
    context.Destroy();
}

TEST(ImGuiViewportBackend, PointerPreviewMoveNotificationsDoNotOverrideTheNextPointerPosition) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    ASSERT_TRUE(harness.InitializeViewports().IsOk());
    PrepareMouseSnapshotFrame(ImGui::GetIO());
    for (float x : {80.0F, 100.0F, 120.0F, 140.0F}) {
        ImGui::NewFrame();
        ImGuiWindowClass windowClass{};
        windowClass.ViewportFlagsOverrideSet =
            ImGuiViewportFlags_NoInputs | ImGuiViewportFlags_NoDecoration |
            ImGuiViewportFlags_NoAutoMerge | ImGuiViewportFlags_NoTaskBarIcon;
        ImGui::SetNextWindowClass(&windowClass);
        ImGui::SetNextWindowPos({x, 90.0F});
        ImGui::SetNextWindowSize({100.0F, 30.0F});
        ImGui::Begin("Pointer preview", nullptr,
                     ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoTitleBar |
                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize);
        auto* viewport = ImGui::GetWindowViewport();
        EXPECT_FLOAT_EQ(viewport->Pos.x, x);
        EXPECT_FLOAT_EQ(ImGui::GetWindowPos().x, x);
        ImGui::GetWindowDrawList()->AddRectFilled({x, 90.0F}, {x + 100.0F, 120.0F}, 0xFFFFFFFFU);
        ImGui::End();
        ImGui::Render();
        ASSERT_TRUE(harness.viewports.UpdateAfterRender().IsOk());
        auto* window = static_cast<Window*>(viewport->PlatformHandle);
        ASSERT_NE(window, nullptr);
        auto position = window->GetPosition();
        ASSERT_TRUE(position.IsOk());
        EXPECT_EQ(position.Unwrap().x, static_cast<int>(x));
        duct::platform::Event moved{};
        moved.type = duct::platform::EventType::WindowMoved;
        moved.windowId = window->Id();
        moved.data.windowMoved = position.Unwrap();
        ASSERT_TRUE(harness.viewports.ProcessEvent(moved).IsOk());
    }
}

TEST(ImGuiViewportBackend, RequiredRejectsSingleWindowPointerPolicyBeforeAdvertisingFlags) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::SingleWindowDefault);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    ASSERT_TRUE(required.IsErr());
    EXPECT_EQ(required.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(required.GetError().Message().find("CrossWindowDrag"), std::string_view::npos);
    EXPECT_EQ(ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable, 0);
    EXPECT_EQ(ImGui::GetPlatformIO().Platform_CreateWindow, nullptr);
}

TEST(ImGuiViewportBackend, RequiredInstallsCallbacksOnlyAfterBorrowingMainViewport) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    ImGuiIO& io = ImGui::GetIO();
    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport* mainViewport = ImGui::GetMainViewport();
    EXPECT_NE(mainViewport->PlatformUserData, nullptr);
    EXPECT_NE(mainViewport->RendererUserData, nullptr);
    EXPECT_EQ(mainViewport->PlatformHandle, &harness.window.value());
    EXPECT_NE(io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable, 0);
    EXPECT_NE(io.BackendFlags & ImGuiBackendFlags_PlatformHasViewports, 0);
    EXPECT_NE(io.BackendFlags & ImGuiBackendFlags_HasParentViewport, 0);
    EXPECT_NE(io.BackendFlags & ImGuiBackendFlags_RendererHasViewports, 0);
    EXPECT_NE(platformIo.Platform_CreateWindow, nullptr);
    EXPECT_NE(platformIo.Renderer_CreateWindow, nullptr);

    harness.viewports.Shutdown();
    EXPECT_EQ(io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable, 0);
    EXPECT_EQ(io.BackendFlags & ImGuiBackendFlags_PlatformHasViewports, 0);
    EXPECT_EQ(mainViewport->PlatformUserData, nullptr);
    EXPECT_EQ(mainViewport->RendererUserData, nullptr);
}

TEST(ImGuiViewportBackend, TypedViewportQueryMapsPrimaryAndAuxiliaryDuctWindows) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    const auto primaryId = ImGuiPlatformViewportId{ImGui::GetMainViewport()->ID};
    auto primary = harness.viewports.QueryPlatformViewport(primaryId);
    ASSERT_TRUE(primary.IsOk()) << primary.GetError().Message();
    EXPECT_EQ(primary.Unwrap().id, primaryId);
    EXPECT_EQ(primary.Unwrap().windowId, harness.window->Id());
    EXPECT_EQ(primary.Unwrap().kind, ImGuiPlatformViewportKind::Primary);
    EXPECT_EQ(primary.Unwrap().logicalWidth, 640U);
    EXPECT_EQ(primary.Unwrap().logicalHeight, 480U);
    EXPECT_GT(primary.Unwrap().dpiScale, 0.0F);
    EXPECT_TRUE(primary.Unwrap().active);

    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    ConfigureAuxiliaryViewport(auxiliary, 0xA171U);
    platformIo.Platform_CreateWindow(&auxiliary);
    ASSERT_NE(auxiliary.PlatformUserData, nullptr);

    const auto auxiliaryId = ImGuiPlatformViewportId{auxiliary.ID};
    auto mapped = harness.viewports.QueryPlatformViewport(auxiliaryId);
    ASSERT_TRUE(mapped.IsOk()) << mapped.GetError().Message();
    EXPECT_EQ(mapped.Unwrap().id, auxiliaryId);
    EXPECT_TRUE(mapped.Unwrap().windowId.IsValid());
    EXPECT_NE(mapped.Unwrap().windowId, harness.window->Id());
    EXPECT_EQ(mapped.Unwrap().kind, ImGuiPlatformViewportKind::Auxiliary);
    EXPECT_EQ(mapped.Unwrap().logicalWidth, 400U);
    EXPECT_EQ(mapped.Unwrap().logicalHeight, 260U);
    EXPECT_GT(mapped.Unwrap().dpiScale, 0.0F);
    EXPECT_FALSE(mapped.Unwrap().active);

    platformIo.Platform_DestroyWindow(&auxiliary);
    auto stale = harness.viewports.QueryPlatformViewport(auxiliaryId);
    ASSERT_TRUE(stale.IsErr());
    EXPECT_EQ(stale.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ImGuiViewportBackend, ManagedDuctHostUsesCustomChromeAndDefersOsClose) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    ConfigureAuxiliaryViewport(auxiliary, 0xD0C7U);
    auxiliary.Flags = ImGuiViewportFlags_NoAutoMerge | ImGuiViewportFlags_NoDecoration;
    platformIo.Platform_CreateWindow(&auxiliary);
    ASSERT_NE(auxiliary.PlatformHandle, nullptr);
    auto* auxiliaryWindow = static_cast<Window*>(auxiliary.PlatformHandle);
    ASSERT_NE(auxiliaryWindow, nullptr);

    const auto viewportId = ImGuiPlatformViewportId{auxiliary.ID};
    auto capabilities = harness.viewports.ConfigureToolWindow(
        viewportId, {.minimumWidth = 220, .minimumHeight = 172});
    ASSERT_TRUE(capabilities.IsOk()) << capabilities.GetError().Message();
    EXPECT_TRUE(capabilities.Unwrap().customEditorChrome);
    platformIo.Platform_SetWindowSize(&auxiliary, ImVec2{100.0F, 80.0F});
    auto constrainedSize = auxiliaryWindow->GetLogicalSize();
    ASSERT_TRUE(constrainedSize.IsOk()) << constrainedSize.GetError().Message();
    EXPECT_GE(constrainedSize.Unwrap().first, 220U);
    EXPECT_GE(constrainedSize.Unwrap().second, 172U);

    duct::platform::WindowHitTestProvider provider;
    provider.regions.push_back({
        .region = duct::platform::WindowHitTestRegion::MaximizeButton,
        .rect = {.x = 320, .y = 0, .width = 40, .height = 32},
    });
    ASSERT_TRUE(harness.viewports.SubmitHitTestProvider(viewportId, std::move(provider)).IsOk());

    duct::platform::Event closed;
    closed.type = duct::platform::EventType::WindowClose;
    closed.windowId = auxiliaryWindow->Id();
    ASSERT_TRUE(harness.viewports.ProcessEvent(closed).IsOk());
    EXPECT_TRUE(auxiliary.PlatformRequestClose);

    auto beforeProductCommit = harness.viewports.GetDiagnostics();
    ASSERT_TRUE(beforeProductCommit.IsOk()) << beforeProductCommit.GetError().Message();
    EXPECT_EQ(beforeProductCommit.Unwrap().liveAuxiliaryWindows, 1U);
    EXPECT_EQ(beforeProductCommit.Unwrap().retiringWindowLeases, 0U);

    platformIo.Renderer_DestroyWindow(&auxiliary);
    platformIo.Platform_DestroyWindow(&auxiliary);
    auto afterProductCommit = harness.viewports.GetDiagnostics();
    ASSERT_TRUE(afterProductCommit.IsOk()) << afterProductCommit.GetError().Message();
    EXPECT_EQ(afterProductCommit.Unwrap().liveAuxiliaryWindows, 0U);
    EXPECT_EQ(afterProductCommit.Unwrap().retiringWindowLeases, 0U);
}

TEST(ImGuiViewportBackend, PointerPreviewKeepsCompactBoundsAndBorderlessChrome) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    auto& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport preview;
    ConfigureAuxiliaryViewport(preview, 0xD0C8U);
    preview.Size = {60.0F, 20.0F};
    preview.Flags = ImGuiViewportFlags_NoAutoMerge | ImGuiViewportFlags_NoDecoration |
                    ImGuiViewportFlags_NoInputs | ImGuiViewportFlags_NoFocusOnAppearing |
                    ImGuiViewportFlags_NoTaskBarIcon | ImGuiViewportFlags_TopMost;
    platformIo.Platform_CreateWindow(&preview);
    ASSERT_NE(preview.PlatformHandle, nullptr);
    auto* window = static_cast<Window*>(preview.PlatformHandle);
    auto transparent = window->HasTransparentFramebuffer();
    ASSERT_TRUE(transparent.IsOk()) << transparent.GetError().Message();
    EXPECT_TRUE(transparent.Unwrap());
    auto capabilities = window->GetChromeCapabilities();
    ASSERT_TRUE(capabilities.IsOk()) << capabilities.GetError().Message();
    EXPECT_FALSE(capabilities.Unwrap().customEditorChrome);
    auto mapped = harness.viewports.QueryPlatformViewport(ImGuiPlatformViewportId{preview.ID});
    ASSERT_TRUE(mapped.IsOk()) << mapped.GetError().Message();
    EXPECT_EQ(mapped.Unwrap().logicalWidth, 60U);
    EXPECT_EQ(mapped.Unwrap().logicalHeight, 20U);
    platformIo.Platform_DestroyWindow(&preview);
}

TEST(ImGuiViewportBackend, RequiredRejectsSurfaceIntentThatDoesNotMatchRhiBackend) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    harness.device.SetBackend(duct::rhi::Backend::Vulkan);
    auto required = harness.InitializeViewports();
    ASSERT_TRUE(required.IsErr());
    EXPECT_EQ(required.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(required.GetError().Message().find("WindowSurfaceIntent"), std::string_view::npos);
    EXPECT_EQ(ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable, 0);
}

TEST(ImGuiViewportBackend, RequiredRejectsZeroManagedWindowOrFaultBudget) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports(MultiViewportBudgetDesc{
        .maxManagedAuxiliaryWindows = 0,
        .maxQueuedFaults = 1,
    });
    ASSERT_TRUE(required.IsErr());
    EXPECT_EQ(required.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable, 0);
}

TEST(ImGuiViewportBackend, ManagedWindowBudgetBoundsLiveAndRetiringLeases) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports(MultiViewportBudgetDesc{
        .maxManagedAuxiliaryWindows = 1,
        .maxQueuedFaults = 4,
    });
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport first;
    ConfigureAuxiliaryViewport(first, 0xB001U);
    platformIo.Platform_CreateWindow(&first);
    ASSERT_NE(first.PlatformUserData, nullptr);

    auto diagnostics = harness.viewports.GetDiagnostics();
    ASSERT_TRUE(diagnostics.IsOk());
    EXPECT_EQ(diagnostics.Unwrap().liveAuxiliaryWindows, 1U);
    EXPECT_EQ(diagnostics.Unwrap().managedAuxiliaryWindowBudget, 1U);
    EXPECT_FALSE(diagnostics.Unwrap().stickyFatalError);

    ImGuiViewport rejected;
    ConfigureAuxiliaryViewport(rejected, 0xB002U);
    platformIo.Platform_CreateWindow(&rejected);
    EXPECT_EQ(rejected.PlatformUserData, nullptr);
    EXPECT_TRUE(rejected.PlatformRequestClose);
    diagnostics = harness.viewports.GetDiagnostics();
    ASSERT_TRUE(diagnostics.IsOk());
    EXPECT_EQ(diagnostics.Unwrap().liveAuxiliaryWindows, 1U);
    EXPECT_TRUE(diagnostics.Unwrap().stickyFatalError);

    platformIo.Renderer_DestroyWindow(&rejected);
    platformIo.Platform_DestroyWindow(&rejected);
    platformIo.Renderer_DestroyWindow(&first);
    platformIo.Platform_DestroyWindow(&first);
}

TEST(ImGuiViewportBackend, FaultQueueBudgetLatchesOverflowWithoutGrowing) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports(MultiViewportBudgetDesc{
        .maxManagedAuxiliaryWindows = 2,
        .maxQueuedFaults = 1,
    });
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    using Access = duct::imgui_backend::detail::ImGuiBackendFaultInjectionAccess;
    using Stage = duct::imgui_backend::SupplementalFaultStage;
    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport first;
    ConfigureAuxiliaryViewport(first, 0xB101U);
    ASSERT_TRUE(Access::ArmOneShot(harness.viewports, Stage::PresentationTargetCreate).IsOk());
    platformIo.Platform_CreateWindow(&first);
    platformIo.Renderer_CreateWindow(&first);
    EXPECT_TRUE(first.PlatformRequestClose);

    ImGuiViewport second;
    ConfigureAuxiliaryViewport(second, 0xB102U);
    ASSERT_TRUE(Access::ArmOneShot(harness.viewports, Stage::PresentationTargetCreate).IsOk());
    platformIo.Platform_CreateWindow(&second);
    platformIo.Renderer_CreateWindow(&second);
    EXPECT_TRUE(second.PlatformRequestClose);

    auto diagnostics = harness.viewports.GetDiagnostics();
    ASSERT_TRUE(diagnostics.IsOk());
    EXPECT_EQ(diagnostics.Unwrap().queuedFaults, 1U);
    EXPECT_EQ(diagnostics.Unwrap().faultQueueBudget, 1U);
    EXPECT_TRUE(diagnostics.Unwrap().stickyFatalError);

    platformIo.Renderer_DestroyWindow(&first);
    platformIo.Platform_DestroyWindow(&first);
    platformIo.Renderer_DestroyWindow(&second);
    platformIo.Platform_DestroyWindow(&second);
}

TEST(ImGuiViewportBackend, OneShotFailureInjectionRejectsUnsupportedAndConcurrentStages) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    using Access = duct::imgui_backend::detail::ImGuiBackendFaultInjectionAccess;
    using Stage = duct::imgui_backend::SupplementalFaultStage;
    auto unsupported = Access::ArmOneShot(harness.viewports, Stage::Acquire);
    ASSERT_TRUE(unsupported.IsErr());
    EXPECT_EQ(unsupported.GetError().Code(), duct::ErrorCode::InvalidData);

    ASSERT_TRUE(Access::ArmOneShot(harness.viewports, Stage::Resize).IsOk());
    auto concurrent = Access::ArmOneShot(harness.viewports, Stage::Present);
    ASSERT_TRUE(concurrent.IsErr());
    EXPECT_EQ(concurrent.GetError().Code(), duct::ErrorCode::InvalidState);

    auto pending = Access::PendingOneShot(harness.viewports);
    ASSERT_TRUE(pending.IsOk());
    ASSERT_TRUE(pending.Unwrap().has_value());
    EXPECT_EQ(*pending.Unwrap(), Stage::Resize);
}

TEST(ImGuiViewportBackend, TargetCreationInjectionIsTypedAndOneShot) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    using Access = duct::imgui_backend::detail::ImGuiBackendFaultInjectionAccess;
    using Stage = duct::imgui_backend::SupplementalFaultStage;
    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ASSERT_TRUE(Access::ArmOneShot(harness.viewports, Stage::PresentationTargetCreate).IsOk());

    ImGuiViewport injected;
    ConfigureAuxiliaryViewport(injected, 0x1A11U);
    platformIo.Platform_CreateWindow(&injected);
    ASSERT_NE(injected.PlatformUserData, nullptr);
    platformIo.Renderer_CreateWindow(&injected);
    EXPECT_EQ(injected.RendererUserData, nullptr);
    EXPECT_TRUE(injected.PlatformRequestClose);

    auto faults = harness.viewports.TakeFaults();
    ASSERT_TRUE(faults.IsOk());
    ASSERT_EQ(faults.Unwrap().size(), 1U);
    EXPECT_EQ(faults.Unwrap().front().stage, Stage::PresentationTargetCreate);
    EXPECT_EQ(faults.Unwrap().front().failure.Code(), duct::ErrorCode::BackendFailure);
    auto primary = harness.viewports.QueryPlatformViewport(
        ImGuiPlatformViewportId{ImGui::GetMainViewport()->ID});
    ASSERT_TRUE(primary.IsOk()) << primary.GetError().Message();
    EXPECT_EQ(primary.Unwrap().kind, ImGuiPlatformViewportKind::Primary);
    EXPECT_EQ(primary.Unwrap().windowId, harness.window->Id());
    EXPECT_TRUE(primary.Unwrap().active);
    auto pending = Access::PendingOneShot(harness.viewports);
    ASSERT_TRUE(pending.IsOk());
    EXPECT_FALSE(pending.Unwrap().has_value());
    platformIo.Renderer_DestroyWindow(&injected);
    platformIo.Platform_DestroyWindow(&injected);

    ImGuiViewport next;
    ConfigureAuxiliaryViewport(next, 0x1A12U);
    platformIo.Platform_CreateWindow(&next);
    platformIo.Renderer_CreateWindow(&next);
    EXPECT_NE(next.RendererUserData, nullptr);
    EXPECT_FALSE(next.PlatformRequestClose);
    platformIo.Renderer_DestroyWindow(&next);
    platformIo.Platform_DestroyWindow(&next);
    ASSERT_TRUE(
        harness.viewports.ServiceRetirements(duct::rhi::PresentationRetirementServiceMode::PollOnly)
            .IsOk());
}

TEST(ImGuiViewportBackend, ResizeInjectionClosesOnlyItsAuxiliaryAndQueuesTypedFault) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    using Access = duct::imgui_backend::detail::ImGuiBackendFaultInjectionAccess;
    using Stage = duct::imgui_backend::SupplementalFaultStage;
    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    ConfigureAuxiliaryViewport(auxiliary, 0x1A21U);
    platformIo.Platform_CreateWindow(&auxiliary);
    platformIo.Renderer_CreateWindow(&auxiliary);
    ASSERT_NE(auxiliary.RendererUserData, nullptr);
    ASSERT_TRUE(Access::ArmOneShot(harness.viewports, Stage::Resize).IsOk());

    platformIo.Renderer_SetWindowSize(&auxiliary, ImVec2{520.0F, 310.0F});
    EXPECT_TRUE(auxiliary.PlatformRequestClose);
    EXPECT_FALSE(harness.platform->ShouldQuit());
    auto faults = harness.viewports.TakeFaults();
    ASSERT_TRUE(faults.IsOk());
    ASSERT_EQ(faults.Unwrap().size(), 1U);
    EXPECT_EQ(faults.Unwrap().front().stage, Stage::Resize);
    EXPECT_EQ(faults.Unwrap().front().failure.Code(), duct::ErrorCode::BackendFailure);

    platformIo.Renderer_DestroyWindow(&auxiliary);
    platformIo.Platform_DestroyWindow(&auxiliary);
    ASSERT_TRUE(
        harness.viewports.ServiceRetirements(duct::rhi::PresentationRetirementServiceMode::PollOnly)
            .IsOk());
}

TEST(ImGuiViewportBackend, ResizeInjectionCloseRequestSurvivesPlatformWindowUpdate) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(640.0F, 480.0F);
    io.DeltaTime = 1.0F / 60.0F;
    io.Fonts->AddFontDefault();
    unsigned char* pixels = nullptr;
    int atlasWidth = 0;
    int atlasHeight = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &atlasWidth, &atlasHeight);

    const ImVec2 mainPosition = ImGui::GetMainViewport()->Pos;
    bool open = true;
    const auto drawFrame = [&](ImVec2 size) {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(mainPosition.x + 680.0F, mainPosition.y + 40.0F),
                                ImGuiCond_Always);
        ImGui::SetNextWindowSize(size, ImGuiCond_Always);
        ImGui::Begin("Resize injection platform update", &open, ImGuiWindowFlags_NoSavedSettings);
        ImGui::TextUnformatted("resize fault probe");
        ImGui::End();
        ImGui::Render();
        return harness.viewports.UpdateAfterRender();
    };

    ASSERT_TRUE(drawFrame(ImVec2(360.0F, 240.0F)).IsOk());
    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ASSERT_GT(platformIo.Viewports.Size, 1);
    ImGuiViewport* auxiliary = platformIo.Viewports.back();
    ASSERT_NE(auxiliary, nullptr);
    ASSERT_NE(auxiliary->RendererUserData, nullptr);

    using Access = duct::imgui_backend::detail::ImGuiBackendFaultInjectionAccess;
    using Stage = duct::imgui_backend::SupplementalFaultStage;
    ASSERT_TRUE(Access::ArmOneShot(harness.viewports, Stage::Resize).IsOk());
    ASSERT_TRUE(drawFrame(ImVec2(520.0F, 310.0F)).IsOk());

    auto faults = harness.viewports.TakeFaults();
    ASSERT_TRUE(faults.IsOk());
    ASSERT_EQ(faults.Unwrap().size(), 1U);
    EXPECT_EQ(faults.Unwrap().front().stage, Stage::Resize);
    EXPECT_TRUE(auxiliary->PlatformRequestClose)
        << "UpdatePlatformWindows cleared the resize-failure close request";
}

TEST(ImGuiViewportBackend, PresentInjectionKeepsAuxiliaryHiddenAndQueuesTypedFault) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    using Access = duct::imgui_backend::detail::ImGuiBackendFaultInjectionAccess;
    using Stage = duct::imgui_backend::SupplementalFaultStage;
    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    ConfigureAuxiliaryViewport(auxiliary, 0x1A31U);
    platformIo.Platform_CreateWindow(&auxiliary);
    auto* auxiliaryWindow = static_cast<Window*>(auxiliary.PlatformHandle);
    ASSERT_NE(auxiliaryWindow, nullptr);
    platformIo.Renderer_CreateWindow(&auxiliary);
    platformIo.Platform_ShowWindow(&auxiliary);
    auto targets = harness.viewports.CollectPresentationTargets();
    ASSERT_TRUE(targets.IsOk());
    ASSERT_EQ(targets.Unwrap().size(), 1U);
    const auto target = targets.Unwrap().front();
    ASSERT_TRUE(Access::ArmOneShot(harness.viewports, Stage::Present).IsOk());

    const duct::rhi::PresentationTargetSubmitOutcome outcome = duct::rhi::PresentedTarget{
        .target = target,
        .width = 400,
        .height = 260,
    };
    const duct::imgui_backend::SupplementalFrameReportView report{
        .progress = duct::rhi::GpuProgressValue{1},
        .outcomes = std::span{&outcome, 1U},
        .submitted = true,
    };
    ASSERT_TRUE(harness.viewports.ProcessFrameReport(report).IsOk());
    EXPECT_TRUE(auxiliary.PlatformRequestClose);
    auto visible = auxiliaryWindow->IsVisible();
    ASSERT_TRUE(visible.IsOk());
    EXPECT_FALSE(visible.Unwrap());
    targets = harness.viewports.CollectPresentationTargets();
    ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
    EXPECT_TRUE(targets.Unwrap().empty());
    auto faults = harness.viewports.TakeFaults();
    ASSERT_TRUE(faults.IsOk());
    ASSERT_EQ(faults.Unwrap().size(), 1U);
    EXPECT_EQ(faults.Unwrap().front().stage, Stage::Present);
    EXPECT_EQ(faults.Unwrap().front().failure.Code(), duct::ErrorCode::BackendFailure);

    platformIo.Renderer_DestroyWindow(&auxiliary);
    platformIo.Platform_DestroyWindow(&auxiliary);
    ASSERT_TRUE(
        harness.viewports.ServiceRetirements(duct::rhi::PresentationRetirementServiceMode::PollOnly)
            .IsOk());
}

TEST(ImGuiViewportBackend, PlatformWindowOperationFailureClosesOnlyItsAuxiliary) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    using Access = duct::imgui_backend::detail::ImGuiBackendFaultInjectionAccess;
    using Stage = duct::imgui_backend::SupplementalFaultStage;
    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    ConfigureAuxiliaryViewport(auxiliary, 0x1A35U);
    platformIo.Platform_CreateWindow(&auxiliary);
    platformIo.Renderer_CreateWindow(&auxiliary);
    ASSERT_NE(auxiliary.PlatformUserData, nullptr);
    ASSERT_NE(auxiliary.RendererUserData, nullptr);
    ASSERT_TRUE(Access::ArmOneShot(harness.viewports, Stage::PlatformWindowOperation).IsOk());

    platformIo.Platform_SetWindowTitle(&auxiliary, "Injected auxiliary title failure");

    EXPECT_TRUE(auxiliary.PlatformRequestClose);
    EXPECT_FALSE(harness.platform->ShouldQuit());
    auto faults = harness.viewports.TakeFaults();
    ASSERT_TRUE(faults.IsOk());
    ASSERT_EQ(faults.Unwrap().size(), 1U);
    EXPECT_EQ(faults.Unwrap().front().stage, Stage::PlatformWindowOperation);
    EXPECT_TRUE(faults.Unwrap().front().windowId.has_value());
    EXPECT_TRUE(faults.Unwrap().front().presentationTarget.has_value());
    auto diagnostics = harness.viewports.GetDiagnostics();
    ASSERT_TRUE(diagnostics.IsOk());
    EXPECT_FALSE(diagnostics.Unwrap().stickyFatalError);

    platformIo.Renderer_DestroyWindow(&auxiliary);
    platformIo.Platform_DestroyWindow(&auxiliary);
    ASSERT_TRUE(
        harness.viewports.ServiceRetirements(duct::rhi::PresentationRetirementServiceMode::PollOnly)
            .IsOk());
}

TEST(ImGuiViewportBackend, FirstShowFailureKeepsAuxiliaryHiddenAndUsesLocalFaultPolicy) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    using Access = duct::imgui_backend::detail::ImGuiBackendFaultInjectionAccess;
    using Stage = duct::imgui_backend::SupplementalFaultStage;
    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    ConfigureAuxiliaryViewport(auxiliary, 0x1A36U);
    platformIo.Platform_CreateWindow(&auxiliary);
    platformIo.Renderer_CreateWindow(&auxiliary);
    ASSERT_NE(auxiliary.PlatformUserData, nullptr);
    ASSERT_NE(auxiliary.RendererUserData, nullptr);
    auto* auxiliaryWindow = static_cast<Window*>(auxiliary.PlatformHandle);
    ASSERT_NE(auxiliaryWindow, nullptr);
    platformIo.Platform_ShowWindow(&auxiliary);
    auto targets = harness.viewports.CollectPresentationTargets();
    ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
    ASSERT_EQ(targets.Unwrap().size(), 1U);
    const auto target = targets.Unwrap().front();
    ASSERT_TRUE(Access::ArmOneShot(harness.viewports, Stage::PlatformWindowOperation).IsOk());

    const duct::rhi::PresentationTargetSubmitOutcome outcome = duct::rhi::PresentedTarget{
        .target = target,
        .width = 400,
        .height = 260,
    };
    const duct::imgui_backend::SupplementalFrameReportView report{
        .progress = duct::rhi::GpuProgressValue{1},
        .outcomes = std::span{&outcome, 1U},
        .submitted = true,
    };
    ASSERT_TRUE(harness.viewports.ProcessFrameReport(report).IsOk());

    EXPECT_TRUE(auxiliary.PlatformRequestClose);
    auto visible = auxiliaryWindow->IsVisible();
    ASSERT_TRUE(visible.IsOk()) << visible.GetError().Message();
    EXPECT_FALSE(visible.Unwrap());
    auto faults = harness.viewports.TakeFaults();
    ASSERT_TRUE(faults.IsOk());
    ASSERT_EQ(faults.Unwrap().size(), 1U);
    EXPECT_EQ(faults.Unwrap().front().stage, Stage::PlatformWindowOperation);
    auto diagnostics = harness.viewports.GetDiagnostics();
    ASSERT_TRUE(diagnostics.IsOk());
    EXPECT_FALSE(diagnostics.Unwrap().stickyFatalError);

    platformIo.Renderer_DestroyWindow(&auxiliary);
    platformIo.Platform_DestroyWindow(&auxiliary);
    ASSERT_TRUE(
        harness.viewports.ServiceRetirements(duct::rhi::PresentationRetirementServiceMode::PollOnly)
            .IsOk());
}

TEST(ImGuiViewportBackend, NativeRevealBeforeFirstPresentKeepsAuxiliaryAlive) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    ConfigureAuxiliaryViewport(auxiliary, 0x1A37U);
    platformIo.Platform_CreateWindow(&auxiliary);
    platformIo.Renderer_CreateWindow(&auxiliary);
    auto* auxiliaryWindow = static_cast<Window*>(auxiliary.PlatformHandle);
    ASSERT_NE(auxiliaryWindow, nullptr);
    platformIo.Platform_ShowWindow(&auxiliary);

    ASSERT_TRUE(auxiliaryWindow->Show(duct::platform::WindowShowActivation::NoActivate).IsOk());
    auto targets = harness.viewports.CollectPresentationTargets();
    ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
    ASSERT_EQ(targets.Unwrap().size(), 1U);
    const auto target = targets.Unwrap().front();

    const duct::rhi::PresentationTargetSubmitOutcome outcome = duct::rhi::PresentedTarget{
        .target = target,
        .width = 400,
        .height = 260,
    };
    const duct::imgui_backend::SupplementalFrameReportView report{
        .progress = duct::rhi::GpuProgressValue{1},
        .outcomes = std::span{&outcome, 1U},
        .submitted = true,
    };
    ASSERT_TRUE(harness.viewports.ProcessFrameReport(report).IsOk());

    EXPECT_FALSE(auxiliary.PlatformRequestClose);
    auto visible = auxiliaryWindow->IsVisible();
    ASSERT_TRUE(visible.IsOk()) << visible.GetError().Message();
    EXPECT_TRUE(visible.Unwrap());
    auto faults = harness.viewports.TakeFaults();
    ASSERT_TRUE(faults.IsOk());
    EXPECT_TRUE(faults.Unwrap().empty());
    targets = harness.viewports.CollectPresentationTargets();
    ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
    ASSERT_EQ(targets.Unwrap().size(), 1U);
    EXPECT_EQ(targets.Unwrap().front(), target);

    platformIo.Renderer_DestroyWindow(&auxiliary);
    platformIo.Platform_DestroyWindow(&auxiliary);
    ASSERT_TRUE(
        harness.viewports.ServiceRetirements(duct::rhi::PresentationRetirementServiceMode::PollOnly)
            .IsOk());
}

TEST(ImGuiViewportBackend, ReleaseInjectionPerformsRealCleanupAndQueuesTypedFault) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    using Access = duct::imgui_backend::detail::ImGuiBackendFaultInjectionAccess;
    using Stage = duct::imgui_backend::SupplementalFaultStage;
    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    ConfigureAuxiliaryViewport(auxiliary, 0x1A41U);
    platformIo.Platform_CreateWindow(&auxiliary);
    platformIo.Renderer_CreateWindow(&auxiliary);
    ASSERT_NE(auxiliary.RendererUserData, nullptr);
    ASSERT_TRUE(Access::ArmOneShot(harness.viewports, Stage::Retirement).IsOk());

    platformIo.Renderer_DestroyWindow(&auxiliary);
    EXPECT_EQ(auxiliary.RendererUserData, nullptr);
    auto faults = harness.viewports.TakeFaults();
    ASSERT_TRUE(faults.IsOk());
    ASSERT_EQ(faults.Unwrap().size(), 1U);
    EXPECT_EQ(faults.Unwrap().front().stage, Stage::Retirement);
    EXPECT_EQ(faults.Unwrap().front().failure.Code(), duct::ErrorCode::BackendFailure);
    EXPECT_TRUE(faults.Unwrap().front().presentationTarget.has_value());

    platformIo.Platform_DestroyWindow(&auxiliary);
    ASSERT_TRUE(
        harness.viewports.ServiceRetirements(duct::rhi::PresentationRetirementServiceMode::PollOnly)
            .IsOk());
    auto targets = harness.viewports.CollectPresentationTargets();
    ASSERT_TRUE(targets.IsOk());
    EXPECT_TRUE(targets.Unwrap().empty());
}

TEST(ImGuiViewportBackend, RealReleaseFailureHoldsWindowLeaseUntilRetryAndStaysFatal) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    ConfigureAuxiliaryViewport(auxiliary, 0x1A51U);
    platformIo.Platform_CreateWindow(&auxiliary);
    platformIo.Renderer_CreateWindow(&auxiliary);
    ASSERT_NE(auxiliary.RendererUserData, nullptr);
    harness.device.SetFailNextReleasePresentationTarget(true);

    platformIo.Renderer_DestroyWindow(&auxiliary);
    platformIo.Platform_DestroyWindow(&auxiliary);
    auto diagnostics = harness.viewports.GetDiagnostics();
    ASSERT_TRUE(diagnostics.IsOk());
    EXPECT_EQ(diagnostics.Unwrap().retiringWindowLeases, 1U);
    EXPECT_EQ(diagnostics.Unwrap().unreleasedRetiringTargets, 1U);
    EXPECT_TRUE(diagnostics.Unwrap().stickyFatalError);

    auto retried = harness.viewports.ServiceRetirements(
        duct::rhi::PresentationRetirementServiceMode::PollOnly);
    ASSERT_TRUE(retried.IsErr());
    EXPECT_EQ(retried.GetError().Code(), duct::ErrorCode::BackendFailure);
    diagnostics = harness.viewports.GetDiagnostics();
    ASSERT_TRUE(diagnostics.IsOk());
    EXPECT_EQ(diagnostics.Unwrap().retiringWindowLeases, 0U);
    EXPECT_EQ(diagnostics.Unwrap().unreleasedRetiringTargets, 0U);
    EXPECT_TRUE(diagnostics.Unwrap().stickyFatalError);
}

TEST(ImGuiViewportBackend, DeviceLostShutdownDropsUnprovenAuxiliaryRetirementWithoutFatal) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    ConfigureAuxiliaryViewport(auxiliary, 0x1A61U);
    platformIo.Platform_CreateWindow(&auxiliary);
    platformIo.Renderer_CreateWindow(&auxiliary);
    ASSERT_NE(auxiliary.RendererUserData, nullptr);
    harness.device.SetFailNextReleasePresentationTarget(true);
    platformIo.Renderer_DestroyWindow(&auxiliary);
    platformIo.Platform_DestroyWindow(&auxiliary);
    auto diagnostics = harness.viewports.GetDiagnostics();
    ASSERT_TRUE(diagnostics.IsOk());
    ASSERT_EQ(diagnostics.Unwrap().retiringWindowLeases, 1U);

    // Device-lost shutdown abandons the unproven retirement instead of terminating the process.
    harness.device.NotifyDeviceLost();
    harness.viewports.Shutdown();

    EXPECT_FALSE(harness.viewports.IsRequired());
}

TEST(ImGuiViewportBackend, AuxiliaryPresentationEligibilityTracksItsExplicitLifecycle) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    auxiliary.ID = 0xD0C7U;
    auxiliary.Pos = ImVec2(80.0F, 90.0F);
    auxiliary.Size = ImVec2(400.0F, 260.0F);
    auxiliary.Flags = ImGuiViewportFlags_NoDecoration | ImGuiViewportFlags_NoTaskBarIcon;
    auxiliary.ParentViewportId = ImGui::GetMainViewport()->ID;

    platformIo.Platform_CreateWindow(&auxiliary);
    ASSERT_NE(auxiliary.PlatformUserData, nullptr);
    auto* auxiliaryWindow = static_cast<Window*>(auxiliary.PlatformHandle);
    ASSERT_NE(auxiliaryWindow, nullptr);
    ASSERT_TRUE(auxiliaryWindow->Id().IsValid());
    auto initialVisibility = auxiliaryWindow->IsVisible();
    ASSERT_TRUE(initialVisibility.IsOk()) << initialVisibility.GetError().Message();
    EXPECT_FALSE(initialVisibility.Unwrap());

    platformIo.Renderer_CreateWindow(&auxiliary);
    ASSERT_NE(auxiliary.RendererUserData, nullptr);
    auto targets = harness.viewports.CollectPresentationTargets();
    ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
    EXPECT_TRUE(targets.Unwrap().empty());

    platformIo.Platform_ShowWindow(&auxiliary);
    auto stillHidden = auxiliaryWindow->IsVisible();
    ASSERT_TRUE(stillHidden.IsOk()) << stillHidden.GetError().Message();
    EXPECT_FALSE(stillHidden.Unwrap());
    targets = harness.viewports.CollectPresentationTargets();
    ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
    ASSERT_EQ(targets.Unwrap().size(), 1U);
    const auto target = targets.Unwrap().front();

    const duct::rhi::PresentationTargetSubmitOutcome notPresented = duct::rhi::NotPresentedTarget{
        .target = target,
        .reason = duct::rhi::NotPresentedReason::Occluded,
    };
    const duct::imgui_backend::SupplementalFrameReportView notPresentedReport{
        .progress = duct::rhi::GpuProgressValue{1},
        .outcomes = std::span{&notPresented, 1U},
        .submitted = true,
    };
    ASSERT_TRUE(harness.viewports.ProcessFrameReport(notPresentedReport).IsOk());
    EXPECT_FALSE(auxiliary.PlatformRequestClose);
    stillHidden = auxiliaryWindow->IsVisible();
    ASSERT_TRUE(stillHidden.IsOk()) << stillHidden.GetError().Message();
    EXPECT_FALSE(stillHidden.Unwrap());
    targets = harness.viewports.CollectPresentationTargets();
    ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
    ASSERT_EQ(targets.Unwrap().size(), 1U);
    EXPECT_EQ(targets.Unwrap().front(), target);

    const duct::rhi::PresentationTargetSubmitOutcome outcome = duct::rhi::PresentedTarget{
        .target = target,
        .width = 400,
        .height = 260,
    };
    const duct::imgui_backend::SupplementalFrameReportView report{
        .progress = duct::rhi::GpuProgressValue{2},
        .outcomes = std::span{&outcome, 1U},
        .submitted = true,
    };
    ASSERT_TRUE(harness.viewports.ProcessFrameReport(report).IsOk());
    auto visible = auxiliaryWindow->IsVisible();
    ASSERT_TRUE(visible.IsOk()) << visible.GetError().Message();
    EXPECT_TRUE(visible.Unwrap());
    targets = harness.viewports.CollectPresentationTargets();
    ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
    ASSERT_EQ(targets.Unwrap().size(), 1U);
    EXPECT_EQ(targets.Unwrap().front(), target);

    duct::platform::Event minimized{};
    minimized.type = duct::platform::EventType::WindowMinimized;
    minimized.windowId = auxiliaryWindow->Id();
    ASSERT_TRUE(harness.viewports.ProcessEvent(minimized).IsOk());
    targets = harness.viewports.CollectPresentationTargets();
    ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
    EXPECT_TRUE(targets.Unwrap().empty());

    duct::platform::Event restored{};
    restored.type = duct::platform::EventType::WindowRestored;
    restored.windowId = auxiliaryWindow->Id();
    ASSERT_TRUE(harness.viewports.ProcessEvent(restored).IsOk());
    targets = harness.viewports.CollectPresentationTargets();
    ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
    ASSERT_EQ(targets.Unwrap().size(), 1U);
    EXPECT_EQ(targets.Unwrap().front(), target);

    platformIo.Renderer_DestroyWindow(&auxiliary);
    platformIo.Platform_DestroyWindow(&auxiliary);
    EXPECT_EQ(auxiliary.RendererUserData, nullptr);
    EXPECT_EQ(auxiliary.PlatformUserData, nullptr);
    ASSERT_TRUE(
        harness.viewports.ServiceRetirements(duct::rhi::PresentationRetirementServiceMode::PollOnly)
            .IsOk());
    targets = harness.viewports.CollectPresentationTargets();
    ASSERT_TRUE(targets.IsOk());
    EXPECT_TRUE(targets.Unwrap().empty());
    const auto diagnostics = harness.viewports.GetDiagnostics();
    ASSERT_TRUE(diagnostics.IsOk()) << diagnostics.GetError().Message();
    EXPECT_EQ(diagnostics.Unwrap().liveAuxiliaryWindows, 0U);
    EXPECT_EQ(diagnostics.Unwrap().retiringWindowLeases, 0U);
}

TEST(ImGuiViewportBackend, AcquireSurfaceLostClosesOnlyItsAuxiliaryTarget) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    ConfigureAuxiliaryViewport(auxiliary, 0xD0C8U);
    platformIo.Platform_CreateWindow(&auxiliary);
    platformIo.Renderer_CreateWindow(&auxiliary);
    platformIo.Platform_ShowWindow(&auxiliary);
    auto targets = harness.viewports.CollectPresentationTargets();
    ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
    ASSERT_EQ(targets.Unwrap().size(), 1U);
    const auto target = targets.Unwrap().front();

    const duct::rhi::UnavailablePresentationTarget outOfDate{
        .target = target,
        .reason = duct::rhi::PresentationUnavailableReason::OutOfDate,
    };
    const duct::imgui_backend::SupplementalFrameReportView transientReport{
        .unavailable = std::span{&outOfDate, 1U},
    };
    ASSERT_TRUE(harness.viewports.ProcessFrameReport(transientReport).IsOk());
    EXPECT_FALSE(auxiliary.PlatformRequestClose);
    auto faults = harness.viewports.TakeFaults();
    ASSERT_TRUE(faults.IsOk());
    EXPECT_TRUE(faults.Unwrap().empty());

    const duct::rhi::UnavailablePresentationTarget surfaceLost{
        .target = target,
        .reason = duct::rhi::PresentationUnavailableReason::SurfaceLost,
    };
    const duct::imgui_backend::SupplementalFrameReportView terminalReport{
        .unavailable = std::span{&surfaceLost, 1U},
    };
    ASSERT_TRUE(harness.viewports.ProcessFrameReport(terminalReport).IsOk());
    EXPECT_TRUE(auxiliary.PlatformRequestClose);
    EXPECT_FALSE(harness.platform->ShouldQuit());
    faults = harness.viewports.TakeFaults();
    ASSERT_TRUE(faults.IsOk());
    ASSERT_EQ(faults.Unwrap().size(), 1U);
    EXPECT_EQ(faults.Unwrap().front().stage, duct::imgui_backend::SupplementalFaultStage::Acquire);
    EXPECT_EQ(faults.Unwrap().front().failure.Code(), duct::ErrorCode::BackendFailure);
    auto diagnostics = harness.viewports.GetDiagnostics();
    ASSERT_TRUE(diagnostics.IsOk());
    EXPECT_FALSE(diagnostics.Unwrap().stickyFatalError);

    platformIo.Renderer_DestroyWindow(&auxiliary);
    platformIo.Platform_DestroyWindow(&auxiliary);
    ASSERT_TRUE(
        harness.viewports.ServiceRetirements(duct::rhi::PresentationRetirementServiceMode::PollOnly)
            .IsOk());
}

TEST(ImGuiViewportBackend, PresentSurfaceLostClosesOnlyItsAuxiliaryTarget) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    ConfigureAuxiliaryViewport(auxiliary, 0xD0C9U);
    platformIo.Platform_CreateWindow(&auxiliary);
    platformIo.Renderer_CreateWindow(&auxiliary);
    platformIo.Platform_ShowWindow(&auxiliary);
    auto targets = harness.viewports.CollectPresentationTargets();
    ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
    ASSERT_EQ(targets.Unwrap().size(), 1U);
    const auto target = targets.Unwrap().front();

    const duct::rhi::PresentationTargetSubmitOutcome surfaceLost = duct::rhi::NotPresentedTarget{
        .target = target,
        .reason = duct::rhi::NotPresentedReason::SurfaceLost,
    };
    const duct::imgui_backend::SupplementalFrameReportView report{
        .progress = duct::rhi::GpuProgressValue{1},
        .outcomes = std::span{&surfaceLost, 1U},
        .submitted = true,
    };
    ASSERT_TRUE(harness.viewports.ProcessFrameReport(report).IsOk());
    EXPECT_TRUE(auxiliary.PlatformRequestClose);
    EXPECT_FALSE(harness.platform->ShouldQuit());
    auto faults = harness.viewports.TakeFaults();
    ASSERT_TRUE(faults.IsOk());
    ASSERT_EQ(faults.Unwrap().size(), 1U);
    EXPECT_EQ(faults.Unwrap().front().stage, duct::imgui_backend::SupplementalFaultStage::Present);
    EXPECT_EQ(faults.Unwrap().front().failure.Code(), duct::ErrorCode::BackendFailure);
    auto diagnostics = harness.viewports.GetDiagnostics();
    ASSERT_TRUE(diagnostics.IsOk());
    EXPECT_FALSE(diagnostics.Unwrap().stickyFatalError);

    platformIo.Renderer_DestroyWindow(&auxiliary);
    platformIo.Platform_DestroyWindow(&auxiliary);
    ASSERT_TRUE(
        harness.viewports.ServiceRetirements(duct::rhi::PresentationRetirementServiceMode::PollOnly)
            .IsOk());
}

TEST(ImGuiViewportBackend, AuxiliaryEventsSetOnlyTheirOwningViewportRequests) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    auxiliary.ID = 0xE7E7U;
    auxiliary.Pos = ImVec2(40.0F, 60.0F);
    auxiliary.Size = ImVec2(300.0F, 180.0F);
    auxiliary.ParentViewportId = ImGui::GetMainViewport()->ID;
    platformIo.Platform_CreateWindow(&auxiliary);
    ASSERT_NE(auxiliary.PlatformHandle, nullptr);
    auto* auxiliaryWindow = static_cast<Window*>(auxiliary.PlatformHandle);

    duct::platform::Event moved;
    moved.type = duct::platform::EventType::WindowMoved;
    moved.windowId = auxiliaryWindow->Id();
    moved.data.windowMoved = {.x = -120, .y = 75};
    ASSERT_TRUE(harness.viewports.ProcessEvent(moved).IsOk());
    EXPECT_TRUE(auxiliary.PlatformRequestMove);
    EXPECT_FALSE(auxiliary.PlatformRequestResize);
    EXPECT_FALSE(auxiliary.PlatformRequestClose);

    duct::platform::Event resized;
    resized.type = duct::platform::EventType::WindowResize;
    resized.windowId = auxiliaryWindow->Id();
    resized.data.windowResize = {.width = 420, .height = 260};
    ASSERT_TRUE(harness.viewports.ProcessEvent(resized).IsOk());
    EXPECT_TRUE(auxiliary.PlatformRequestResize);
    EXPECT_FALSE(auxiliary.PlatformRequestClose);

    duct::platform::Event closed;
    closed.type = duct::platform::EventType::WindowClose;
    closed.windowId = auxiliaryWindow->Id();
    ASSERT_TRUE(harness.viewports.ProcessEvent(closed).IsOk());
    EXPECT_TRUE(auxiliary.PlatformRequestClose);

    closed.windowId = duct::platform::WindowId{999U, 1U};
    EXPECT_TRUE(harness.viewports.ProcessEvent(closed).IsErr());

    platformIo.Renderer_DestroyWindow(&auxiliary);
    platformIo.Platform_DestroyWindow(&auxiliary);
}

TEST(ImGuiViewportBackend, SampledPrimaryPointerPositionAndWindowSelectPrimaryViewport) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    ImGuiIO& io = ImGui::GetIO();
    PrepareMouseSnapshotFrame(io);
    constexpr duct::platform::DesktopLogicalPosition kPosition{.x = 321.0F, .y = 654.0F};
    ASSERT_TRUE(
        ImGuiViewportPointerStateAccess::ApplySampledPointerState(
            harness.viewports, harness.input, *harness.window, kPosition, harness.window->Id())
            .IsOk());
    ImGui::NewFrame();
    EXPECT_EQ(io.MousePos.x, kPosition.x);
    EXPECT_EQ(io.MousePos.y, kPosition.y);
    EXPECT_EQ(io.MouseHoveredViewport, ImGui::GetMainViewport()->ID);
    ImGui::EndFrame();
}

TEST(ImGuiViewportBackend, SampledAuxiliaryPointerPositionAndWindowSelectAuxiliaryViewport) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    ConfigureAuxiliaryViewport(auxiliary, 0xEA01U);
    platformIo.Platform_CreateWindow(&auxiliary);
    ASSERT_NE(auxiliary.PlatformHandle, nullptr);
    const auto* auxiliaryWindow = static_cast<const Window*>(auxiliary.PlatformHandle);

    ImGuiIO& io = ImGui::GetIO();
    PrepareMouseSnapshotFrame(io);
    constexpr duct::platform::DesktopLogicalPosition kPosition{.x = -77.0F, .y = 1088.0F};
    ASSERT_TRUE(
        ImGuiViewportPointerStateAccess::ApplySampledPointerState(
            harness.viewports, harness.input, *harness.window, kPosition, auxiliaryWindow->Id())
            .IsOk());
    ImGui::NewFrame();
    EXPECT_EQ(io.MousePos.x, kPosition.x);
    EXPECT_EQ(io.MousePos.y, kPosition.y);
    EXPECT_EQ(io.MouseHoveredViewport, auxiliary.ID);
    ImGui::EndFrame();

    platformIo.Platform_DestroyWindow(&auxiliary);
}

TEST(ImGuiViewportBackend, PhysicalHoverUpdatesWithoutReplacingQueuedReleaseCoordinates) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    auto& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    ConfigureAuxiliaryViewport(auxiliary, 0xEA02U);
    platformIo.Platform_CreateWindow(&auxiliary);
    ASSERT_NE(auxiliary.PlatformHandle, nullptr);
    const auto* auxiliaryWindow = static_cast<const Window*>(auxiliary.PlatformHandle);
    auto& io = ImGui::GetIO();
    PrepareMouseSnapshotFrame(io);

    for (const auto hoveredWindow :
         {std::optional{auxiliaryWindow->Id()}, std::optional<duct::platform::WindowId>{}}) {
        io.AddMouseButtonEvent(0, true);
        ImGui::NewFrame();
        ImGui::EndFrame();
        ASSERT_TRUE(harness.viewports.UpdateAfterRender().IsOk());

        duct::platform::Event release;
        release.type = duct::platform::EventType::MouseButtonUp;
        release.windowId = harness.window->Id();
        release.data.mouseButton.button = 1;
        release.data.mouseButton.position = {.desktop = {-77.0F, 1088.0F}, .hasDesktop = true};
        ASSERT_TRUE(harness.viewports.ProcessEvent(release).IsOk());
        ASSERT_TRUE(harness.input.ProcessEvent(release).IsOk());
        ASSERT_TRUE(
            ImGuiViewportPointerStateAccess::ApplySampledPointerState(
                harness.viewports, harness.input, *harness.window, std::nullopt, hoveredWindow)
                .IsOk());
        ImGui::NewFrame();
        EXPECT_TRUE(ImGui::IsMouseReleased(0));
        EXPECT_FLOAT_EQ(io.MousePos.x, -77.0F);
        EXPECT_FLOAT_EQ(io.MousePos.y, 1088.0F);
        EXPECT_EQ(io.MouseHoveredViewport, hoveredWindow ? auxiliary.ID : 0U);
        ImGui::EndFrame();
        ASSERT_TRUE(harness.viewports.UpdateAfterRender().IsOk());
    }
    platformIo.Platform_DestroyWindow(&auxiliary);
}

TEST(ImGuiViewportBackend, PhysicalPointerSnapshotOverridesCapturedAuxiliaryEventTarget) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    auto pointer = harness.platform->GetGlobalPointerPosition();
    ASSERT_TRUE(pointer.IsOk()) << pointer.GetError().Message();
    const auto physicalPosition = pointer.Unwrap();
    ASSERT_TRUE(harness.window
                    ->SetPosition({.x = static_cast<std::int32_t>(physicalPosition.x) - 100,
                                   .y = static_cast<std::int32_t>(physicalPosition.y) - 100})
                    .IsOk());
    ASSERT_TRUE(harness.window->SetAlwaysOnTop(true).IsOk());
    ASSERT_TRUE(harness.window->Activate().IsOk());

    auto physicalHover = harness.platform->GetPointerFocusWindowId();
    ASSERT_TRUE(physicalHover.IsOk()) << physicalHover.GetError().Message();
    if (!physicalHover.Unwrap().has_value() || *physicalHover.Unwrap() != harness.window->Id()) {
        GTEST_SKIP() << "The native window manager did not place the main test window under the "
                        "physical pointer";
    }

    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    ConfigureAuxiliaryViewport(auxiliary, 0xE8E8U);
    platformIo.Platform_CreateWindow(&auxiliary);
    ASSERT_NE(auxiliary.PlatformHandle, nullptr);
    const auto* auxiliaryWindow = static_cast<const Window*>(auxiliary.PlatformHandle);

    duct::platform::Event capturedMove;
    capturedMove.type = duct::platform::EventType::MouseMove;
    capturedMove.windowId = auxiliaryWindow->Id();
    constexpr duct::platform::DesktopLogicalPosition kCapturedEventPosition{
        .x = 1'000'000.0F,
        .y = -1'000'000.0F,
    };
    capturedMove.data.mouseMove.position.desktop = kCapturedEventPosition;
    capturedMove.data.mouseMove.position.hasDesktop = true;
    ASSERT_TRUE(harness.viewports.ProcessEvent(capturedMove).IsOk());
    ASSERT_TRUE(harness.input.ProcessEvent(capturedMove).IsOk());

    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(640.0F, 480.0F);
    io.DeltaTime = 1.0F / 60.0F;
    io.ConfigInputTrickleEventQueue = false;
    io.Fonts->AddFontDefault();
    unsigned char* pixels = nullptr;
    int width = 0;
    int height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

    ASSERT_TRUE(harness.viewports.UpdatePointerState(harness.input, *harness.window).IsOk());
    ImGui::NewFrame();
    EXPECT_NE(io.MousePos.x, kCapturedEventPosition.x);
    EXPECT_NE(io.MousePos.y, kCapturedEventPosition.y);
    EXPECT_NE(io.MouseHoveredViewport, auxiliary.ID);
    ImGui::EndFrame();

    platformIo.Platform_DestroyWindow(&auxiliary);
}

TEST(ImGuiViewportBackend, StaleAuxiliaryButtonDownDefersCaptureWithoutFailingClosed) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    ConfigureAuxiliaryViewport(auxiliary, 0xE9E9U);
    platformIo.Platform_CreateWindow(&auxiliary);
    ASSERT_NE(auxiliary.PlatformHandle, nullptr);
    const auto* auxiliaryWindow = static_cast<const Window*>(auxiliary.PlatformHandle);

    duct::platform::Event staleButtonDown{};
    staleButtonDown.type = duct::platform::EventType::MouseButtonDown;
    staleButtonDown.windowId = auxiliaryWindow->Id();
    staleButtonDown.data.mouseButton.button = 1;
    EXPECT_TRUE(harness.viewports.ProcessPointerEvent(staleButtonDown).IsOk());
    EXPECT_TRUE(ImGuiViewportPointerStateAccess::HasPointerInput(harness.viewports));

    duct::platform::Event buttonUp = staleButtonDown;
    buttonUp.type = duct::platform::EventType::MouseButtonUp;
    EXPECT_TRUE(harness.viewports.ProcessPointerEvent(buttonUp).IsOk());
    EXPECT_FALSE(ImGuiViewportPointerStateAccess::HasPointerInput(harness.viewports));

    platformIo.Platform_DestroyWindow(&auxiliary);
}

TEST(ImGuiViewportBackend, ResizeFailureQueuesTypedFaultAndClosesOnlyAuxiliary) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    auxiliary.ID = 0x51E0U;
    auxiliary.Pos = ImVec2(100.0F, 120.0F);
    auxiliary.Size = ImVec2(360.0F, 240.0F);
    auxiliary.ParentViewportId = ImGui::GetMainViewport()->ID;
    platformIo.Platform_CreateWindow(&auxiliary);
    platformIo.Renderer_CreateWindow(&auxiliary);
    ASSERT_NE(auxiliary.PlatformUserData, nullptr);
    ASSERT_NE(auxiliary.RendererUserData, nullptr);

    harness.device.SetFailNextPresentationTargetResize(true);
    platformIo.Renderer_SetWindowSize(&auxiliary, ImVec2(480.0F, 300.0F));
    EXPECT_TRUE(auxiliary.PlatformRequestClose);
    EXPECT_FALSE(harness.platform->ShouldQuit());

    auto faults = harness.viewports.TakeFaults();
    ASSERT_TRUE(faults.IsOk());
    ASSERT_EQ(faults.Unwrap().size(), 1U);
    EXPECT_EQ(faults.Unwrap().front().stage, duct::imgui_backend::SupplementalFaultStage::Resize);
    EXPECT_TRUE(faults.Unwrap().front().windowId.has_value());
    EXPECT_TRUE(faults.Unwrap().front().presentationTarget.has_value());

    platformIo.Renderer_DestroyWindow(&auxiliary);
    platformIo.Platform_DestroyWindow(&auxiliary);
}

TEST(ImGuiViewportBackend, RendererResizeNotifiesPresentationTargetExtentInFramebufferPixels) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }

    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    ConfigureAuxiliaryViewport(auxiliary, 0x1A71U);
    platformIo.Platform_CreateWindow(&auxiliary);
    platformIo.Renderer_CreateWindow(&auxiliary);
    platformIo.Platform_ShowWindow(&auxiliary);
    auto targets = harness.viewports.CollectPresentationTargets();
    ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
    ASSERT_EQ(targets.Unwrap().size(), 1U);
    const auto target = targets.Unwrap().front();

    // Renderer_SetWindowSize receives ImGui logical units; the swapchain extent is framebuffer
    // pixels, so the notification must apply the viewport framebuffer scale.
    auxiliary.FramebufferScale = ImVec2(1.5F, 2.0F);
    platformIo.Renderer_SetWindowSize(&auxiliary, ImVec2(320.0F, 160.0F));

    auto info = harness.device.GetPresentationTargetInfo(target);
    ASSERT_TRUE(info.IsOk()) << info.GetError().Message();
    EXPECT_EQ(info.Unwrap().width, 480U);
    EXPECT_EQ(info.Unwrap().height, 320U);

    platformIo.Renderer_DestroyWindow(&auxiliary);
    platformIo.Platform_DestroyWindow(&auxiliary);
}

TEST(ImGuiViewportBackend, TargetCreateFailureRollsBackHiddenAuxiliaryAndQueuesTypedFault) {
    RequiredHarness harness;
    auto initialized = harness.Initialize(PointerRoutingPolicy::CrossWindowDrag);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "No display server: " << initialized.GetError().Message();
    }
    auto required = harness.InitializeViewports();
    if (required.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << required.GetError().Message();
    }
    harness.device.SetFailNextCreatePresentationTarget(true);

    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    ImGuiViewport auxiliary;
    auxiliary.ID = 0xFA17U;
    auxiliary.Pos = ImVec2(120.0F, 140.0F);
    auxiliary.Size = ImVec2(320.0F, 220.0F);
    auxiliary.ParentViewportId = ImGui::GetMainViewport()->ID;
    platformIo.Platform_CreateWindow(&auxiliary);
    ASSERT_NE(auxiliary.PlatformUserData, nullptr);
    platformIo.Renderer_CreateWindow(&auxiliary);
    EXPECT_EQ(auxiliary.RendererUserData, nullptr);
    EXPECT_TRUE(auxiliary.PlatformRequestClose);

    auto faults = harness.viewports.TakeFaults();
    ASSERT_TRUE(faults.IsOk());
    ASSERT_EQ(faults.Unwrap().size(), 1U);
    EXPECT_EQ(faults.Unwrap().front().stage,
              duct::imgui_backend::SupplementalFaultStage::PresentationTargetCreate);
    EXPECT_EQ(faults.Unwrap().front().failure.Code(), duct::ErrorCode::BackendFailure);

    platformIo.Renderer_DestroyWindow(&auxiliary);
    platformIo.Platform_DestroyWindow(&auxiliary);
    EXPECT_EQ(auxiliary.PlatformUserData, nullptr);
}

namespace {

class ImGuiBackendInputTest : public ::testing::Test {
  protected:
    void SetUp() override {
        auto created = Platform::Create({.appName = "Ordered backend input",
                                         .pointerRouting = PointerRoutingPolicy::CrossWindowDrag});
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        platform.emplace(std::move(created).Unwrap());
        auto made =
            platform->CreateWindow({.title = "Ordered backend input",
                                    .width = 640,
                                    .height = 480,
                                    .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly});
        ASSERT_TRUE(made.IsOk()) << made.GetError().Message();
        window.emplace(std::move(made).Unwrap());
        device.SetBackend(duct::rhi::Backend::D3D12);
        device.SetPrimaryPresentationTarget(640, 480, duct::rhi::Format::B8G8R8A8_UNorm,
                                            window->Id());
        ImGuiBackendDesc desc;
        desc.device = &device;
        desc.shaderDir = DUCT_SHADER_DIR;
        desc.framesInFlight = 3;
        desc.colorFormat = duct::rhi::Format::B8G8R8A8_UNorm;
        desc.multiViewportPolicy = MultiViewportPolicy::Required;
        desc.platform = &*platform;
        desc.primaryWindow = &*window;
        desc.primaryPresentationTarget = device.PrimaryPresentationTarget();
        desc.supplementalWindowSurfaceIntent = WindowSurfaceIntent::NativeHandleOnly;
        auto initialized = backend.Initialize(desc);
        // Only the known window-system capability rejection is an environment skip. Other
        // initialization failures must still fail this fixture.
        if (initialized.IsErr() && initialized.GetError().Code() == duct::ErrorCode::InvalidData &&
            initialized.GetError().Message() == "Required ImGui multi-viewport capability set is "
                                                "incomplete for this window system") {
            GTEST_SKIP() << initialized.GetError().Message();
        }
        ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
        ImGui::GetIO().IniFilename = nullptr;
    }
    void Begin() {
        auto begun = backend.BeginFrame(*window, 1.0F / 60.0F);
        ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
        token = begun.Unwrap();
    }
    void Finish() {
        auto ended = backend.EndFrame(*window, token);
        ASSERT_TRUE(ended.IsOk()) << ended.GetError().Message();
        const auto info = device.GetPresentationTargetInfo(device.PrimaryPresentationTarget());
        ASSERT_TRUE(info.IsOk());
        const duct::rhi::AcquiredPresentationTarget acquired{
            .target = device.PrimaryPresentationTarget(), .info = info.Unwrap()};
        duct::frame_graph::Graph graph;
        const auto built = backend.BuildMultiViewportFrameGraph(
            graph, std::span{&acquired, 1U},
            {.frameSlot = 0, .framesInFlight = 3, .frameSerial = serial}, serial, ended.Unwrap(),
            {});
        ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
        ASSERT_TRUE(graph.Compile().IsOk());
        duct::tests::rendering::MockCommandList commands;
        ASSERT_TRUE(graph.Execute(device, commands, {}).IsOk());
        backend.NotifyRenderFrameRetired(serial++);
    }
    auto Button(bool down) const -> duct::platform::Event {
        duct::platform::Event event;
        event.type = down ? duct::platform::EventType::MouseButtonDown
                          : duct::platform::EventType::MouseButtonUp;
        event.windowId = window->Id();
        event.data.mouseButton.button = 1;
        event.data.mouseButton.position = {.desktop = {120, 130}, .hasDesktop = true};
        return event;
    }
    std::optional<Platform> platform;
    std::optional<Window> window;
    MockDevice device;
    duct::imgui_backend::ImGuiBackend backend;
    duct::ui_runtime::HostFrameToken token;
    std::uint64_t serial = 1;
};

TEST_F(ImGuiBackendInputTest, FrameFailureCancelsHeldAndQueuedInput) {
    for (const bool queueRelease : {false, true}) {
        SCOPED_TRACE(queueRelease);
        for (int failure = 0; failure < 3; ++failure) {
            SCOPED_TRACE(failure);
            ASSERT_TRUE(backend.ProcessEvent(Button(true)).IsOk());
            Begin();
            ASSERT_TRUE(ImGui::GetIO().MouseDown[0]);
            ASSERT_TRUE(ImGuiViewportPointerStateAccess::HasPointerInput(backend));
            if (queueRelease) {
                ASSERT_TRUE(backend.ProcessEvent(Button(false)).IsOk());
            }
            if (failure == 0) {
                ASSERT_TRUE(backend.AbortFrame(token).IsOk());
            } else if (failure == 1) {
                auto ended = backend.EndFrame(*window, token);
                ASSERT_TRUE(ended.IsOk());
                ASSERT_TRUE(backend.DiscardFinalizedFrame(ended.Unwrap()).IsOk());
            } else {
                Finish();
                auto failed = backend.BeginFrame(*window, 0.0F);
                EXPECT_TRUE(failed.IsErr());
            }
            EXPECT_FALSE(ImGui::GetIO().MouseDown[0]);
            EXPECT_FALSE(ImGuiViewportPointerStateAccess::HasPointerInput(backend));
            Begin();
            EXPECT_FALSE(ImGui::GetIO().MouseDown[0]);
            EXPECT_TRUE(backend.ProcessedInputEvents().empty());
            Finish();
        }
    }
}

TEST_F(ImGuiBackendInputTest, BusyInputDoesNotDelayPointerOwnershipOrCursorMaintenance) {
    // Observe the cursor selected by SDL, independent of the desktop's current pointer focus.
    ASSERT_TRUE(window->SetCursorShape(duct::platform::CursorShape::ResizeEW).IsOk());
    const auto resizeCursor = SDL_GetCursor();
    ASSERT_TRUE(window->SetCursorShape(duct::platform::CursorShape::Arrow).IsOk());
    const auto arrowCursor = SDL_GetCursor();
    ASSERT_NE(resizeCursor, arrowCursor);
    ASSERT_TRUE(backend.ProcessEvent(Button(true)).IsOk());
    // Raw pointer ownership exists before any UI batch is allowed to run.
    EXPECT_TRUE(ImGuiViewportPointerStateAccess::HasPointerInput(backend));
    for (int frame = 0; frame < 12; ++frame) {
        duct::platform::Event move;
        move.type = duct::platform::EventType::MouseMove;
        move.windowId = window->Id();
        move.data.mouseMove.position = {.desktop = {120.0F + frame, 130}, .hasDesktop = true};
        ASSERT_TRUE(backend.ProcessEvent(move).IsOk());
        const bool resize = frame % 2 == 0;
        ImGui::SetMouseCursor(resize ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_Arrow);
        Begin();
        EXPECT_EQ(SDL_GetCursor(), resize ? resizeCursor : arrowCursor);
        EXPECT_TRUE(ImGuiViewportPointerStateAccess::HasPointerInput(backend));
        Finish();
    }
    ASSERT_TRUE(backend.ProcessEvent(Button(false)).IsOk());
    EXPECT_FALSE(ImGuiViewportPointerStateAccess::HasPointerInput(backend));
    ASSERT_TRUE(backend.CancelInput().IsOk());
}

TEST_F(ImGuiBackendInputTest, QueuedReleaseOutsideDoesNotReportItsCaptureSourceAsHovered) {
    ASSERT_TRUE(window->Hide().IsOk());
    const auto hover = platform->GetPointerFocusWindowId();
    ASSERT_TRUE(hover.IsOk()) << hover.GetError().Message();
    ASSERT_FALSE(hover.Unwrap().has_value());
    ASSERT_TRUE(backend.ProcessEvent(Button(true)).IsOk());
    ASSERT_TRUE(backend.ProcessEvent(Button(false)).IsOk());
    Begin();
    EXPECT_TRUE(ImGui::GetIO().MouseDown[0]);
    Finish();
    Begin();
    EXPECT_TRUE(ImGui::IsMouseReleased(0));
    EXPECT_EQ(ImGui::GetIO().MouseHoveredViewport, 0U);
    EXPECT_FLOAT_EQ(ImGui::GetIO().MousePos.x, 120.0F);
    EXPECT_FLOAT_EQ(ImGui::GetIO().MousePos.y, 130.0F);
    Finish();
}

TEST_F(ImGuiBackendInputTest, OccludedPointerDoesNotHoverNativeItems) {
    ASSERT_TRUE(window->Hide().IsOk());
    const auto origin = ImGui::GetMainViewport()->Pos;
    for (int frame = 0; frame < 3; ++frame) {
        duct::platform::Event move;
        move.type = duct::platform::EventType::MouseMove;
        move.windowId = window->Id();
        move.data.mouseMove.position = {.desktop = {origin.x + 100.0F, origin.y + 100.0F},
                                        .hasDesktop = true};
        ASSERT_TRUE(backend.ProcessEvent(move).IsOk());
        Begin();
        EXPECT_EQ(ImGui::GetIO().MouseHoveredViewport, 0U);
        const auto target = DrawPointerTarget(origin);
        if (frame > 0) {
            EXPECT_FALSE(target.hovered);
        }
        EXPECT_FLOAT_EQ(ImGui::GetIO().MousePos.x, origin.x + 100.0F);
        EXPECT_FLOAT_EQ(ImGui::GetIO().MousePos.y, origin.y + 100.0F);
        Finish();
    }
}

TEST_F(ImGuiBackendInputTest, OrdinaryClicksHaveNoUnconditionalIdleFrames) {
    for (int click = 0; click < 3; ++click) {
        ASSERT_TRUE(backend.ProcessEvent(Button(true)).IsOk());
        ASSERT_TRUE(backend.ProcessEvent(Button(false)).IsOk());
    }
    for (int frame = 0; frame < 6; ++frame) {
        Begin();
        ASSERT_EQ(backend.ProcessedInputEvents().size(), 1U);
        EXPECT_EQ(ImGui::GetIO().MouseDown[0], frame % 2 == 0);
        Finish();
    }
}

TEST_F(ImGuiBackendInputTest, ClosingUnrelatedFloatingHostKeepsHeldPrimaryInputAndItsRelease) {
    ImGuiViewport auxiliary;
    ConfigureAuxiliaryViewport(auxiliary, 0xA79BU);
    auxiliary.Flags |= ImGuiViewportFlags_NoAutoMerge | ImGuiViewportFlags_NoDecoration;
    auto& platformIo = ImGui::GetPlatformIO();
    platformIo.Platform_CreateWindow(&auxiliary);
    ASSERT_NE(auxiliary.PlatformHandle, nullptr);
    auto* other = static_cast<Window*>(auxiliary.PlatformHandle);
    ASSERT_TRUE(backend.ProcessEvent(Button(true)).IsOk());
    Begin();
    Finish();
    ASSERT_TRUE(backend.ProcessEvent(Button(false)).IsOk());
    duct::platform::Event close;
    close.type = duct::platform::EventType::WindowClose;
    close.windowId = other->Id();
    ASSERT_TRUE(backend.ProcessEvent(close).IsOk());
    EXPECT_TRUE(ImGui::GetIO().MouseDown[0]);
    Begin();
    ASSERT_EQ(backend.ProcessedInputEvents().size(), 1U);
    EXPECT_FALSE(ImGui::GetIO().MouseDown[0]);
    Finish();
    platformIo.Platform_DestroyWindow(&auxiliary);
}

} // namespace

TEST(ImGuiViewportBackend, RequiredFrameGraphConsumesFinalizedPacketInOnePreparedBatch) {
    auto platformResult = Platform::Create(InitDesc{
        .appName = "ImGui Required FrameGraph Test",
        .pointerRouting = PointerRoutingPolicy::CrossWindowDrag,
    });
    if (platformResult.IsErr()) {
        GTEST_SKIP() << "No display server: " << platformResult.GetError().Message();
    }
    Platform platform = std::move(platformResult).Unwrap();
    auto windowResult = platform.CreateWindow(WindowDesc{
        .title = "ImGui Required FrameGraph Main",
        .width = 640,
        .height = 480,
        .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly,
    });
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    Window window = std::move(windowResult).Unwrap();

    MockDevice device;
    device.SetBackend(duct::rhi::Backend::D3D12);
    device.SetPrimaryPresentationTarget(640, 480, duct::rhi::Format::B8G8R8A8_UNorm, window.Id());
    duct::imgui_backend::ImGuiBackend backend;
    ImGuiBackendDesc desc{};
    desc.device = &device;
    desc.shaderDir = DUCT_SHADER_DIR;
    desc.colorFormat = duct::rhi::Format::B8G8R8A8_UNorm;
    desc.framesInFlight = 2;
    desc.multiViewportPolicy = MultiViewportPolicy::Required;
    desc.platform = &platform;
    desc.primaryWindow = &window;
    desc.primaryPresentationTarget = device.PrimaryPresentationTarget();
    desc.supplementalWindowSurfaceIntent = WindowSurfaceIntent::NativeHandleOnly;
    auto initialized = backend.Initialize(desc);
    if (initialized.IsErr()) {
        GTEST_SKIP() << "Window system lacks required multi-window capabilities: "
                     << initialized.GetError().Message();
    }

    auto abortedFrame = backend.BeginFrame(window, 1.0F / 60.0F);
    ASSERT_TRUE(abortedFrame.IsOk()) << abortedFrame.GetError().Message();
    ImGui::Begin("Required Aborted Frame");
    ImGui::TextUnformatted("A semantic failure may abort this frame.");
    ImGui::End();
    ASSERT_TRUE(backend.AbortFrame(abortedFrame.Unwrap()).IsOk());

    auto frame = backend.BeginFrame(window, 1.0F / 60.0F);
    ASSERT_TRUE(frame.IsOk()) << frame.GetError().Message();
    ImGui::Begin("Required FrameGraph Packet");
    ImGui::TextUnformatted("One device, one command list, multiple presentation targets.");
    ImGui::End();
    ImGui::GetBackgroundDrawList(ImGui::GetMainViewport())
        ->AddRectFilled(ImVec2(5.0F, 5.0F), ImVec2(120.0F, 80.0F), IM_COL32_WHITE);
    auto finalized = backend.EndFrame(window, frame.Unwrap());
    ASSERT_TRUE(finalized.IsOk()) << finalized.GetError().Message();

    auto targetInfo = device.GetPresentationTargetInfo(device.PrimaryPresentationTarget());
    ASSERT_TRUE(targetInfo.IsOk());
    const duct::rhi::AcquiredPresentationTarget acquired{
        .target = device.PrimaryPresentationTarget(),
        .info = targetInfo.Unwrap(),
    };
    duct::frame_graph::Graph graph;
    const std::size_t writesBefore = device.GetWriteBufferCount();
    auto built =
        backend.BuildMultiViewportFrameGraph(graph, std::span{&acquired, 1U},
                                             duct::rhi::FrameResourceContext{
                                                 .frameSlot = 0,
                                                 .framesInFlight = 2,
                                                 .frameSerial = 41,
                                             },
                                             /*renderFrameSerial=*/1, finalized.Unwrap(),
                                             duct::rhi::ClearColor{0.01F, 0.02F, 0.03F, 1.0F});
    ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
    EXPECT_EQ(device.GetWriteBufferCount() - writesBefore, 2U);
    EXPECT_TRUE(backend
                    .BuildMultiViewportFrameGraph(graph, std::span{&acquired, 1U},
                                                  duct::rhi::FrameResourceContext{
                                                      .frameSlot = 0,
                                                      .framesInFlight = 2,
                                                      .frameSerial = 41,
                                                  },
                                                  /*renderFrameSerial=*/1, finalized.Unwrap(),
                                                  duct::rhi::ClearColor{})
                    .IsErr());

    ASSERT_TRUE(graph.Compile().IsOk());
    duct::tests::rendering::MockCommandList commandList;
    ASSERT_TRUE(graph.Execute(device, commandList, duct::frame_graph::Physicalization{}).IsOk());
    backend.NotifyRenderFrameRetired(1);
    backend.Shutdown();
}
