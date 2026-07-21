#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/ui/imgui_backend/imgui_backend.h"
#include "engine/ui/imgui_backend/imgui_context.h"
#include "engine/ui/imgui_backend/imgui_platform_input.h"
#include "engine/ui/imgui_backend/imgui_viewport_backend.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <imgui.h>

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
using duct::imgui_backend::ImGuiViewportBackend;
using duct::imgui_backend::MultiViewportPolicy;
using duct::platform::Platform;
using duct::platform::PlatformInitDesc;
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
        auto platformResult = Platform::Create(PlatformInitDesc{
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

    [[nodiscard]] auto InitializeViewports() -> duct::Result<void> {
        ImGuiBackendDesc desc{};
        desc.device = &device;
        desc.colorFormat = duct::rhi::Format::B8G8R8A8_UNorm;
        desc.multiViewportPolicy = MultiViewportPolicy::Required;
        desc.platform = &platform.value();
        desc.primaryWindow = &window.value();
        desc.primaryPresentationTarget = device.PrimaryPresentationTarget();
        desc.supplementalWindowSurfaceIntent = WindowSurfaceIntent::NativeHandleOnly;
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

} // namespace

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

TEST(ImGuiViewportBackend, AuxiliaryWindowStaysHiddenUntilItsFirstPresentedOutcome) {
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
    ASSERT_EQ(targets.Unwrap().size(), 1U);
    const auto target = targets.Unwrap().front();

    platformIo.Platform_ShowWindow(&auxiliary);
    auto stillHidden = auxiliaryWindow->IsVisible();
    ASSERT_TRUE(stillHidden.IsOk()) << stillHidden.GetError().Message();
    EXPECT_FALSE(stillHidden.Unwrap());

    const duct::rhi::PresentationTargetSubmitOutcome notPresented =
        duct::rhi::NotPresentedTarget{
            .target = target,
            .reason = duct::rhi::NotPresentedReason::Occluded,
        };
    const duct::imgui_backend::SupplementalPresentationFrameReportView notPresentedReport{
        .progress = duct::rhi::GpuProgressValue{1},
        .outcomes = std::span{&notPresented, 1U},
        .submitted = true,
    };
    ASSERT_TRUE(harness.viewports.ProcessFrameReport(notPresentedReport).IsOk());
    stillHidden = auxiliaryWindow->IsVisible();
    ASSERT_TRUE(stillHidden.IsOk()) << stillHidden.GetError().Message();
    EXPECT_FALSE(stillHidden.Unwrap());

    const duct::rhi::PresentationTargetSubmitOutcome outcome = duct::rhi::PresentedTarget{
        .target = target,
        .width = 400,
        .height = 260,
    };
    const duct::imgui_backend::SupplementalPresentationFrameReportView report{
        .progress = duct::rhi::GpuProgressValue{2},
        .outcomes = std::span{&outcome, 1U},
        .submitted = true,
    };
    ASSERT_TRUE(harness.viewports.ProcessFrameReport(report).IsOk());
    auto visible = auxiliaryWindow->IsVisible();
    ASSERT_TRUE(visible.IsOk()) << visible.GetError().Message();
    EXPECT_TRUE(visible.Unwrap());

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
    EXPECT_EQ(faults.Unwrap().front().stage,
              duct::imgui_backend::SupplementalPresentationFaultStage::Resize);
    EXPECT_TRUE(faults.Unwrap().front().windowId.has_value());
    EXPECT_TRUE(faults.Unwrap().front().presentationTarget.has_value());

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
              duct::imgui_backend::SupplementalPresentationFaultStage::PresentationTargetCreate);
    EXPECT_EQ(faults.Unwrap().front().failure.Code(), duct::ErrorCode::BackendFailure);

    platformIo.Renderer_DestroyWindow(&auxiliary);
    platformIo.Platform_DestroyWindow(&auxiliary);
    EXPECT_EQ(auxiliary.PlatformUserData, nullptr);
}

TEST(ImGuiViewportBackend, RequiredFrameGraphConsumesFinalizedPacketInOnePreparedBatch) {
    auto platformResult = Platform::Create(PlatformInitDesc{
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
    duct::frame_graph::FrameGraph graph;
    const std::size_t writesBefore = device.GetWriteBufferCount();
    auto built = backend.BuildMultiViewportFrameGraph(
        graph, std::span{&acquired, 1U},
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
    ASSERT_TRUE(
        graph.Execute(device, commandList, duct::frame_graph::FrameGraphPhysicalization{}).IsOk());
    backend.NotifyRenderFrameRetired(1);
    backend.Shutdown();
}
