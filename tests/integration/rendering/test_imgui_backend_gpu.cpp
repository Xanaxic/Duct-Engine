// Integration GPU smoke: ImGuiBackend real Vulkan window/device/swapchain path.
//
// Scope: initialize the public ImGuiBackend facade with the default E7 descriptor
// budget (3: font + viewport + icon atlas), register one extra generated UI
// texture without an icon atlas path (font + extra = 2), update that same
// UiTextureHandle for the current frame slot, draw a simple ImGui frame, and
// submit/present.  This is a no-crash / Result-Ok smoke only; it does not assert
// pixel output or require a larger custom texture budget.

#include "editor-app/app/render/editor_product_ui_host.h"
#include "engine/core/error/result.h"

#include "engine/application/engine_context.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/imgui_backend/imgui_backend.h"

#include "tests/shared/rendering/gpu_test_helpers.h"
#include "tests/shared/rendering/swapchain_clear_frame.h"

#include <gtest/gtest.h>
#include <imgui.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>

#include <filesystem>

#ifndef DUCT_SHADER_DIR
#define DUCT_SHADER_DIR "../../../../shaders"
#endif

#ifndef DUCT_REPO_ROOT
#define DUCT_REPO_ROOT "../../../.."
#endif

namespace {

template <typename T> void PrintResultError(std::string_view step, const duct::Result<T>& result) {
    std::printf("[FAIL] %.*s: ErrorCode=%u message=%.*s\n", static_cast<int>(step.size()),
                step.data(), static_cast<unsigned>(result.GetError().Code()),
                static_cast<int>(result.GetError().Message().size()),
                result.GetError().Message().data());
}

void PrintResultError(std::string_view step, const duct::Result<void>& result) {
    std::printf("[FAIL] %.*s: ErrorCode=%u message=%.*s\n", static_cast<int>(step.size()),
                step.data(), static_cast<unsigned>(result.GetError().Code()),
                static_cast<int>(result.GetError().Message().size()),
                result.GetError().Message().data());
}

struct UploadedTexture {
    duct::rhi::TextureHandle texture{};
    duct::rhi::SamplerHandle sampler{};
};

void DestroyUploadedTexture(duct::rhi::RHIDevice& device, UploadedTexture& uploaded) {
    if (uploaded.sampler.IsValid()) {
        device.DestroySampler(uploaded.sampler);
        uploaded.sampler.Reset();
    }
    if (uploaded.texture.IsValid()) {
        device.DestroyTexture(uploaded.texture);
        uploaded.texture.Reset();
    }
}

struct LogScope {
    ~LogScope() {
        if (active) {
            (void)duct::log::Shutdown();
        }
    }

    bool active = false;
};

struct UploadedTextureOwner {
    explicit UploadedTextureOwner(duct::rhi::RHIDevice& owner) : device(&owner) {}

    ~UploadedTextureOwner() {
        if (device != nullptr) {
            DestroyUploadedTexture(*device, uploaded);
        }
    }

    UploadedTextureOwner(const UploadedTextureOwner&) = delete;
    auto operator=(const UploadedTextureOwner&) -> UploadedTextureOwner& = delete;

    duct::rhi::RHIDevice* device = nullptr;
    UploadedTexture uploaded{};
};

struct ActiveFrameGuard {
    explicit ActiveFrameGuard(duct::rhi::RHIDevice& owner) : device(&owner) {}

    ~ActiveFrameGuard() {
        if (active && device != nullptr) {
            device->AbortFrame();
        }
    }

    ActiveFrameGuard(const ActiveFrameGuard&) = delete;
    auto operator=(const ActiveFrameGuard&) -> ActiveFrameGuard& = delete;

    void Disarm() noexcept { active = false; }

    duct::rhi::RHIDevice* device = nullptr;
    bool active = true;
};

auto CreateUploadedTexture(duct::rhi::RHIDevice& device, duct::gpu_runtime::GpuRuntime& gpuRuntime,
                           const char* debugName, std::span<const std::byte> pixels)
    -> duct::Result<UploadedTexture> {
    constexpr std::uint32_t kWidth = 2;
    constexpr std::uint32_t kHeight = 2;

    duct::rhi::TextureDesc textureDesc{};
    textureDesc.width = kWidth;
    textureDesc.height = kHeight;
    textureDesc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    textureDesc.dimension = duct::rhi::TextureDimension::Texture2D;
    textureDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    textureDesc.debugName = debugName;

    auto textureResult = device.CreateTexture(textureDesc);
    if (textureResult.IsErr()) {
        return duct::Result<UploadedTexture>::Err(std::move(textureResult).TakeError());
    }
    const duct::rhi::TextureHandle texture = textureResult.Unwrap();

    duct::gpu_runtime::GpuTextureUploadRequest upload{};
    upload.dst = texture;
    upload.width = kWidth;
    upload.height = kHeight;
    upload.format = duct::rhi::Format::R8G8B8A8_UNorm;
    upload.data = pixels;
    auto uploadResult = gpuRuntime.UploadTexture2D(upload);
    if (uploadResult.IsErr()) {
        device.DestroyTexture(texture);
        return duct::Result<UploadedTexture>::Err(std::move(uploadResult).TakeError());
    }
    auto consumeResult = gpuRuntime.ConsumeUpload(uploadResult.Unwrap());
    if (consumeResult.IsErr()) {
        device.DestroyTexture(texture);
        return duct::Result<UploadedTexture>::Err(std::move(consumeResult).TakeError());
    }

    duct::rhi::SamplerDesc samplerDesc{};
    samplerDesc.minFilter = duct::rhi::FilterMode::Nearest;
    samplerDesc.magFilter = duct::rhi::FilterMode::Nearest;
    samplerDesc.mipFilter = duct::rhi::FilterMode::Nearest;
    samplerDesc.addressU = duct::rhi::AddressMode::ClampToEdge;
    samplerDesc.addressV = duct::rhi::AddressMode::ClampToEdge;
    samplerDesc.addressW = duct::rhi::AddressMode::ClampToEdge;
    samplerDesc.debugName = "ImguiGpuSmokeSampler";

    auto samplerResult = device.CreateSampler(samplerDesc);
    if (samplerResult.IsErr()) {
        device.DestroyTexture(texture);
        return duct::Result<UploadedTexture>::Err(std::move(samplerResult).TakeError());
    }

    return duct::Result<UploadedTexture>::Ok(UploadedTexture{texture, samplerResult.Unwrap()});
}

auto MakeHostEngineContext(duct::tests::rendering::GpuWindowTestContext& gpu, duct::io::VFS& vfs)
    -> duct::app::EngineContext {
    return duct::app::EngineContext{
        .window = &*gpu.window,
        .rhiDevice = gpu.device.get(),
        .vfs = &vfs,
        .gpuRuntime = gpu.gpuRuntime.get(),
    };
}

void DrawEmptyHostWindow(duct::editor::EditorUiFrameSession& session) {
    auto frame = session.ActiveDguiFrame();
    ASSERT_TRUE(frame.IsOk()) << frame.GetError().Message();
    auto window = duct::dgui::DguiWindowScope::Begin(
        frame.Unwrap().get(),
        duct::dgui::DguiWindowDesc{.stableId = "host.gpu.test", .title = "Host GPU Test"});
    ASSERT_TRUE(window.IsOk()) << window.GetError().Message();
    ASSERT_TRUE(std::move(window).Unwrap().End().IsOk());
}

void DrawHostWindowWithTexture(duct::editor::EditorUiFrameSession& session,
                               duct::ui_runtime::UiTextureHandle texture) {
    auto frame = session.ActiveDguiFrame();
    ASSERT_TRUE(frame.IsOk()) << frame.GetError().Message();
    auto window = duct::dgui::DguiWindowScope::Begin(
        frame.Unwrap().get(), duct::dgui::DguiWindowDesc{.stableId = "host.gpu.texture.test",
                                                         .title = "Host GPU Texture Test"});
    ASSERT_TRUE(window.IsOk()) << window.GetError().Message();
    auto canvas = duct::dgui::DguiCanvas::Create(frame.Unwrap().get());
    ASSERT_TRUE(canvas.IsOk()) << canvas.GetError().Message();
    ASSERT_TRUE(canvas.Unwrap()
                    .AddImage(texture, duct::dgui::DguiVec2{8.0F, 8.0F},
                              duct::dgui::DguiVec2{40.0F, 40.0F}, duct::dgui::DguiUvRect{},
                              0xFFFFFFFFU)
                    .IsOk());
    ASSERT_TRUE(std::move(window).Unwrap().End().IsOk());
}

} // namespace

TEST(ImGuiBackendGpuIntegration, DrawsOneFrameWithRegisteredTexture) {
    duct::tests::rendering::InstallGpuTestCrashHandler();
    std::printf("[INFO] test_imgui_backend_gpu starting.\n");

    LogScope logScope;
    auto logInit = duct::log::Init();
    ASSERT_TRUE(logInit.IsOk()) << logInit.GetError().Message();
    logScope.active = true;
    duct::log::SetLevel(duct::log::Level::Info);

    duct::tests::rendering::GpuWindowTestContextDesc contextDesc{};
    contextDesc.appName = "Duct Test - ImGui Backend GPU";
    contextDesc.probeAppName = "Duct Test - ImGui Backend GPU Probe";
    contextDesc.windowTitle = "ImGui Backend GPU Test";
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext(contextDesc);
    if (setup.status == duct::tests::rendering::GpuWindowSetupStatus::Skip) {
        std::printf("[SKIP] %s: %s\n", setup.step, setup.message.c_str());
        GTEST_SKIP() << setup.step << ": " << setup.message;
    }
    if (setup.status != duct::tests::rendering::GpuWindowSetupStatus::Ready) {
        FAIL() << setup.step << ": " << setup.message;
    }

    auto& device = *setup.context.device;
    auto& window = *setup.context.window;
    auto& gpuRuntime = *setup.context.gpuRuntime;

    auto swapchainResult = device.GetSwapchain();
    ASSERT_TRUE(swapchainResult.IsOk()) << swapchainResult.GetError().Message();
    const auto& swapchain = swapchainResult.Unwrap().get();
    const duct::rhi::Format swapchainFormat = swapchain.GetFormat();
    const std::uint32_t frameWidth = swapchain.GetWidth();
    const std::uint32_t frameHeight = swapchain.GetHeight();

    auto probeBegin = device.BeginFrame();
    if (probeBegin.IsErr()) {
        PrintResultError("BeginFrame probe", probeBegin);
        GTEST_SKIP() << "BeginFrame failed during frame-context probe.";
    }
    ActiveFrameGuard probeFrame{device};
    auto probeFrameContext = device.GetFrameResourceContext();
    if (probeFrameContext.IsErr()) {
        PrintResultError("GetFrameResourceContext probe", probeFrameContext);
        FAIL() << "GetFrameResourceContext failed during probe.";
    }
    const std::uint32_t framesInFlight = probeFrameContext.Unwrap().framesInFlight;
    device.AbortFrame();
    probeFrame.Disarm();
    ASSERT_GT(framesInFlight, 0u);

    UploadedTextureOwner textureA{device};
    UploadedTextureOwner textureB{device};
    duct::imgui_backend::ImGuiBackend backend;
    duct::imgui_backend::ImGuiBackendDesc backendDesc{};
    backendDesc.device = &device;
    backendDesc.shaderDir = DUCT_SHADER_DIR;
    backendDesc.colorFormat = swapchainFormat;
    backendDesc.framesInFlight = framesInFlight;
    auto backendInit = backend.Initialize(backendDesc);
    ASSERT_TRUE(backendInit.IsOk()) << backendInit.GetError().Message();

    constexpr std::array<std::byte, 16> kTextureA{
        std::byte{255}, std::byte{0},   std::byte{0},   std::byte{255},
        std::byte{0},   std::byte{255}, std::byte{0},   std::byte{255},
        std::byte{0},   std::byte{0},   std::byte{255}, std::byte{255},
        std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255},
    };
    constexpr std::array<std::byte, 16> kTextureB{
        std::byte{255}, std::byte{255}, std::byte{0},   std::byte{255},
        std::byte{0},   std::byte{255}, std::byte{255}, std::byte{255},
        std::byte{255}, std::byte{0},   std::byte{255}, std::byte{255},
        std::byte{32},  std::byte{32},  std::byte{32},  std::byte{255},
    };

    auto textureAResult =
        CreateUploadedTexture(device, gpuRuntime, "ImguiGpuSmokeTextureA", kTextureA);
    if (textureAResult.IsErr()) {
        FAIL() << textureAResult.GetError().Message();
    }
    textureA.uploaded = textureAResult.Unwrap();

    auto textureBResult =
        CreateUploadedTexture(device, gpuRuntime, "ImguiGpuSmokeTextureB", kTextureB);
    if (textureBResult.IsErr()) {
        FAIL() << textureBResult.GetError().Message();
    }
    textureB.uploaded = textureBResult.Unwrap();

    auto uiTextureResult =
        backend.RegisterTexture(textureA.uploaded.texture, textureA.uploaded.sampler);
    if (uiTextureResult.IsErr()) {
        FAIL() << uiTextureResult.GetError().Message();
    }
    const duct::ui_runtime::UiTextureHandle uiTexture = uiTextureResult.Unwrap();

    auto beginFrame = device.BeginFrame();
    if (beginFrame.IsErr()) {
        PrintResultError("BeginFrame", beginFrame);
        GTEST_SKIP() << "BeginFrame failed; window may be minimized.";
    }
    ActiveFrameGuard activeFrame{device};

    auto frameContext = device.GetFrameResourceContext();
    if (frameContext.IsErr()) {
        PrintResultError("GetFrameResourceContext", frameContext);
        FAIL() << "GetFrameResourceContext failed.";
    }
    if (frameContext.Unwrap().framesInFlight != framesInFlight) {
        FAIL() << "Frame resource context changed framesInFlight.";
    }
    const std::uint32_t frameSlot = frameContext.Unwrap().frameSlot;

    auto updateTexture = backend.UpdateTexture(uiTexture, textureB.uploaded.texture,
                                               textureB.uploaded.sampler, frameSlot);
    if (updateTexture.IsErr()) {
        PrintResultError("ImGuiBackend::UpdateTexture", updateTexture);
        FAIL() << "ImGui texture update failed.";
    }

    auto imguiBegin = backend.BeginFrame(window, 1.0F / 60.0F);
    if (imguiBegin.IsErr()) {
        PrintResultError("ImGuiBackend::BeginFrame", imguiBegin);
        FAIL() << "ImGui backend BeginFrame failed.";
    }

    ImGui::SetNextWindowPos(ImVec2(24.0F, 24.0F), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(260.0F, 150.0F), ImGuiCond_Always);
    ImGui::Begin("GPU Smoke", nullptr,
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);
    ImGui::TextUnformatted("ImGui backend GPU smoke");
    ImGui::Image(static_cast<ImTextureID>(uiTexture.Pack()), ImVec2(32.0F, 32.0F));
    ImGui::End();

    auto imguiEnd = backend.EndFrame(window, imguiBegin.Unwrap());
    if (imguiEnd.IsErr()) {
        PrintResultError("ImGuiBackend::EndFrame", imguiEnd);
        FAIL() << "ImGui backend EndFrame failed.";
    }
    const auto finalizedFrame = imguiEnd.Unwrap();

    auto cmdListResult = device.BeginCommandList();
    if (cmdListResult.IsErr()) {
        PrintResultError("BeginCommandList", cmdListResult);
        FAIL() << "BeginCommandList failed.";
    }
    auto* cmdList = cmdListResult.Unwrap();
    auto commandBegin = cmdList->Begin();
    if (commandBegin.IsErr()) {
        PrintResultError("RHICommandList::Begin", commandBegin);
        FAIL() << "Command list begin failed.";
    }

    duct::frame_graph::FrameGraph graph;
    auto passResult = graph.GetBuilder().BeginPass(
        "imgui_backend_gpu_smoke", duct::frame_graph::PassType::Graphics,
        [&](duct::frame_graph::ExecuteContext& ctx) -> duct::Result<void> {
            duct::rhi::RenderingInfo renderingInfo{};
            renderingInfo.colorAttachment.format = swapchainFormat;
            renderingInfo.colorAttachment.clearColor = {0.02F, 0.02F, 0.025F, 1.0F};
            renderingInfo.colorAttachment.finalState = duct::rhi::ResourceState::Present;
            renderingInfo.renderWidth = frameWidth;
            renderingInfo.renderHeight = frameHeight;

            auto renderBegin = ctx.commandList.BeginRendering(renderingInfo);
            if (renderBegin.IsErr()) {
                return renderBegin;
            }
            auto renderResult =
                backend.Render(ctx.commandList, frameSlot, finalizedFrame, /*renderFrameSerial=*/1);
            auto renderEnd = ctx.commandList.EndRendering();
            if (renderResult.IsErr()) {
                return renderResult;
            }
            return renderEnd;
        });
    if (passResult.IsErr()) {
        PrintResultError("FrameGraph::BeginPass", passResult);
        FAIL() << "FrameGraph BeginPass failed.";
    }
    auto compile = graph.Compile();
    if (compile.IsErr()) {
        PrintResultError("FrameGraph::Compile", compile);
        FAIL() << "FrameGraph compile failed.";
    }
    auto execute = graph.Execute(device, *cmdList, {});
    if (execute.IsErr()) {
        PrintResultError("FrameGraph::Execute", execute);
        FAIL() << "FrameGraph execute failed.";
    }
    auto commandEnd = cmdList->End();
    if (commandEnd.IsErr()) {
        PrintResultError("RHICommandList::End", commandEnd);
        FAIL() << "Command list end failed.";
    }
    activeFrame.Disarm();
    auto submit =
        duct::tests::rendering::ConsumeSubmitAndPresentOutcome(device.SubmitAndPresent(*cmdList));
    if (submit.IsErr()) {
        PrintResultError("SubmitAndPresent", submit);
        FAIL() << "SubmitAndPresent failed.";
    }

    device.WaitIdle();

    std::printf("[OK] ImGui backend GPU smoke rendered one frame with a registered texture.\n");
}

TEST(EditorProductUiHostGpuIntegration, ExercisesFrameDpiRebuildAndShutdownLifecycle) {
    duct::tests::rendering::InstallGpuTestCrashHandler();
    duct::tests::rendering::GpuWindowTestContextDesc contextDesc{};
    contextDesc.appName = "Duct Test - Product UI Host GPU";
    contextDesc.probeAppName = "Duct Test - Product UI Host GPU Probe";
    contextDesc.windowTitle = "Product UI Host GPU Test";
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext(contextDesc);
    if (setup.status == duct::tests::rendering::GpuWindowSetupStatus::Skip) {
        GTEST_SKIP() << setup.step << ": " << setup.message;
    }
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready)
        << setup.step << ": " << setup.message;

    duct::io::VFS vfs;
    ASSERT_TRUE(
        vfs.Mount({"/engine", std::filesystem::path{DUCT_REPO_ROOT} / "resources/engine", 0})
            .IsOk());
    auto engine = MakeHostEngineContext(setup.context, vfs);
    auto& device = *setup.context.device;
    auto& window = *setup.context.window;
    UploadedTextureOwner hostTexture{device};

    duct::editor::EditorProductUiHost host;
    auto initialized = host.Initialize(engine, duct::editor::EditorProductUiHostDesc{
                                                   .shaderDir = DUCT_SHADER_DIR,
                                                   .framesInFlight = contextDesc.maxFramesInFlight,
                                                   .ownerName = "ProductUiHostGpuTest",
                                               });
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    ASSERT_TRUE(host.HasLiveGeneration());

    constexpr std::array<std::byte, 16> kHostTexturePixels{
        std::byte{255}, std::byte{128}, std::byte{0},   std::byte{255},
        std::byte{0},   std::byte{128}, std::byte{255}, std::byte{255},
        std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255},
        std::byte{32},  std::byte{32},  std::byte{32},  std::byte{255},
    };
    auto hostTextureResult = CreateUploadedTexture(
        device, *setup.context.gpuRuntime, "ProductUiHostGenerationTexture", kHostTexturePixels);
    ASSERT_TRUE(hostTextureResult.IsOk()) << hostTextureResult.GetError().Message();
    hostTexture.uploaded = hostTextureResult.Unwrap();
    auto oldTextureHandle =
        host.RegisterTexture(hostTexture.uploaded.texture, hostTexture.uploaded.sampler);
    ASSERT_TRUE(oldTextureHandle.IsOk()) << oldTextureHandle.GetError().Message();

    auto framebufferSize = window.GetFramebufferSize();
    ASSERT_TRUE(framebufferSize.IsOk()) << framebufferSize.GetError().Message();
    const auto [resizeWidth, resizeHeight] = framebufferSize.Unwrap();
    ASSERT_GT(resizeWidth, 0U);
    ASSERT_GT(resizeHeight, 0U);
    auto invalidReadyResize = host.HandleFramebufferResized(0, resizeHeight);
    ASSERT_TRUE(invalidReadyResize.IsErr());
    EXPECT_EQ(invalidReadyResize.GetError().Code(), duct::ErrorCode::InvalidData);
    ASSERT_TRUE(host.HandleFramebufferResized(resizeWidth, resizeHeight).IsOk());

    auto abortedSession = host.BeginFrame(window, 1.0F / 60.0F);
    ASSERT_TRUE(abortedSession.IsOk()) << abortedSession.GetError().Message();
    ASSERT_TRUE(host.HandleFramebufferResized(resizeWidth, resizeHeight).IsOk());
    DrawEmptyHostWindow(abortedSession.Unwrap());
    ASSERT_TRUE(host.AbortFrame(std::move(abortedSession).Unwrap()).IsOk());

    auto discardedSession = host.BeginFrame(window, 1.0F / 60.0F);
    ASSERT_TRUE(discardedSession.IsOk()) << discardedSession.GetError().Message();
    DrawEmptyHostWindow(discardedSession.Unwrap());
    ASSERT_TRUE(host.FinalizeFrame(std::move(discardedSession).Unwrap()).IsOk());
    ASSERT_TRUE(host.DiscardFinalizedFrame().IsOk());

    auto dpiScale = window.GetDisplayScale();
    ASSERT_TRUE(dpiScale.IsOk()) << dpiScale.GetError().Message();
    ASSERT_TRUE(host.RequestDpiRebuild(dpiScale.Unwrap()).IsOk());
    auto frozenResize = host.HandleFramebufferResized(0, 0);
    ASSERT_TRUE(frozenResize.IsOk()) << frozenResize.GetError().Message();
    EXPECT_EQ(host.State(), duct::editor::EditorUiHostState::RebuildPending);
    auto missingDevice = engine;
    missingDevice.rhiDevice = nullptr;
    auto rejectedDestroy = host.RebuildAfterDrain(missingDevice, dpiScale.Unwrap());
    ASSERT_TRUE(rejectedDestroy.IsErr());
    EXPECT_EQ(host.State(), duct::editor::EditorUiHostState::RebuildPending);
    EXPECT_TRUE(host.HasLiveGeneration());
    ASSERT_TRUE(host.RebuildAfterDrain(engine, dpiScale.Unwrap()).IsOk());
    auto staleUpdate = host.UpdateTextureForCurrentFrame(
        oldTextureHandle.Unwrap(), hostTexture.uploaded.texture, hostTexture.uploaded.sampler, 0);
    ASSERT_TRUE(staleUpdate.IsErr());
    EXPECT_EQ(staleUpdate.GetError().Code(), duct::ErrorCode::InvalidData);
    auto staleUnregister = host.RequestUnregisterTexture(oldTextureHandle.Unwrap());
    ASSERT_TRUE(staleUnregister.IsErr());
    EXPECT_EQ(staleUnregister.GetError().Code(), duct::ErrorCode::InvalidData);
    auto currentTextureHandle =
        host.RegisterTexture(hostTexture.uploaded.texture, hostTexture.uploaded.sampler);
    ASSERT_TRUE(currentTextureHandle.IsOk()) << currentTextureHandle.GetError().Message();
    EXPECT_NE(currentTextureHandle.Unwrap().generation, oldTextureHandle.Unwrap().generation);

    auto renderedSession = host.BeginFrame(window, 1.0F / 60.0F);
    ASSERT_TRUE(renderedSession.IsOk()) << renderedSession.GetError().Message();
    DrawHostWindowWithTexture(renderedSession.Unwrap(), currentTextureHandle.Unwrap());
    ASSERT_TRUE(host.FinalizeFrame(std::move(renderedSession).Unwrap()).IsOk());

    ASSERT_TRUE(device.BeginFrame().IsOk());
    ActiveFrameGuard activeFrame{device};
    auto frameContext = device.GetFrameResourceContext();
    ASSERT_TRUE(frameContext.IsOk()) << frameContext.GetError().Message();
    auto commandList = device.BeginCommandList();
    ASSERT_TRUE(commandList.IsOk()) << commandList.GetError().Message();
    ASSERT_TRUE(commandList.Unwrap()->Begin().IsOk());
    auto swapchain = device.GetSwapchain();
    ASSERT_TRUE(swapchain.IsOk()) << swapchain.GetError().Message();
    duct::rhi::RenderingInfo renderingInfo{};
    renderingInfo.colorAttachment.format = swapchain.Unwrap().get().GetFormat();
    renderingInfo.colorAttachment.finalState = duct::rhi::ResourceState::Present;
    renderingInfo.renderWidth = swapchain.Unwrap().get().GetWidth();
    renderingInfo.renderHeight = swapchain.Unwrap().get().GetHeight();
    ASSERT_TRUE(commandList.Unwrap()->BeginRendering(renderingInfo).IsOk());
    ASSERT_TRUE(host.RenderFinalizedFrame(*commandList.Unwrap(), frameContext.Unwrap().frameSlot,
                                          duct::render::RenderFrameSerial{1})
                    .IsOk());
    ASSERT_TRUE(commandList.Unwrap()->EndRendering().IsOk());
    ASSERT_TRUE(commandList.Unwrap()->End().IsOk());
    activeFrame.Disarm();
    ASSERT_TRUE(duct::tests::rendering::ConsumeSubmitAndPresentOutcome(
                    device.SubmitAndPresent(*commandList.Unwrap()))
                    .IsOk());
    device.WaitIdle();
    host.OnFrameSlotRetired(duct::render::RenderFrameSlot{frameContext.Unwrap().frameSlot},
                            duct::render::RenderFrameSerial{1});

    ASSERT_TRUE(host.ShutdownAfterDrain(engine).IsOk());
    EXPECT_EQ(host.State(), duct::editor::EditorUiHostState::Destroyed);
    EXPECT_FALSE(host.HasLiveGeneration());
    auto destroyedResize = host.HandleFramebufferResized(0, 0);
    ASSERT_TRUE(destroyedResize.IsOk()) << destroyedResize.GetError().Message();
}

TEST(EditorProductUiHostGpuIntegration, RenderFailureKeepsGenerationUntilExplicitShutdown) {
    duct::tests::rendering::GpuWindowTestContextDesc contextDesc{};
    contextDesc.appName = "Duct Test - Product UI Host Failure";
    contextDesc.probeAppName = "Duct Test - Product UI Host Failure Probe";
    contextDesc.windowTitle = "Product UI Host Failure Test";
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext(contextDesc);
    if (setup.status == duct::tests::rendering::GpuWindowSetupStatus::Skip) {
        GTEST_SKIP() << setup.step << ": " << setup.message;
    }
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready)
        << setup.step << ": " << setup.message;

    duct::io::VFS vfs;
    ASSERT_TRUE(
        vfs.Mount({"/engine", std::filesystem::path{DUCT_REPO_ROOT} / "resources/engine", 0})
            .IsOk());
    auto engine = MakeHostEngineContext(setup.context, vfs);
    auto& device = *setup.context.device;
    auto& window = *setup.context.window;
    duct::editor::EditorProductUiHost host;
    ASSERT_TRUE(host.Initialize(engine,
                                duct::editor::EditorProductUiHostDesc{
                                    .shaderDir = DUCT_SHADER_DIR,
                                    .framesInFlight = contextDesc.maxFramesInFlight,
                                    .ownerName = "ProductUiHostFailureTest",
                                })
                    .IsOk());

    auto session = host.BeginFrame(window, 1.0F / 60.0F);
    ASSERT_TRUE(session.IsOk()) << session.GetError().Message();
    DrawEmptyHostWindow(session.Unwrap());
    ASSERT_TRUE(host.FinalizeFrame(std::move(session).Unwrap()).IsOk());
    ASSERT_TRUE(device.BeginFrame().IsOk());
    ActiveFrameGuard activeFrame{device};
    auto commandList = device.BeginCommandList();
    ASSERT_TRUE(commandList.IsOk()) << commandList.GetError().Message();
    ASSERT_TRUE(commandList.Unwrap()->Begin().IsOk());

    auto failed =
        host.RenderFinalizedFrame(*commandList.Unwrap(), 999, duct::render::RenderFrameSerial{1});
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(host.State(), duct::editor::EditorUiHostState::Failed);
    EXPECT_TRUE(host.HasLiveGeneration());
    EXPECT_FALSE(host.HasFinalizedFrame());

    auto framebufferSize = window.GetFramebufferSize();
    ASSERT_TRUE(framebufferSize.IsOk()) << framebufferSize.GetError().Message();
    auto failedResize = host.HandleFramebufferResized(framebufferSize.Unwrap().first,
                                                      framebufferSize.Unwrap().second);
    ASSERT_TRUE(failedResize.IsErr());
    EXPECT_EQ(failedResize.GetError().Code(), duct::ErrorCode::InvalidState);

    device.AbortFrame();
    activeFrame.Disarm();
    device.WaitIdle();
    ASSERT_TRUE(host.ShutdownAfterDrain(engine).IsOk());
    EXPECT_FALSE(host.HasLiveGeneration());
}
