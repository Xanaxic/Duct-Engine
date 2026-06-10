#include "editor_render_path.h"

#include "engine/application/engine_context.h"
#include "engine/application/scene_preview_render_path.h"
#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/ui/imgui_backend/imgui_backend.h"

#include <imgui.h>

#include <chrono>
#include <memory>
#include <string>
#include <utility>

namespace duct::editor {

namespace {
constexpr log::Category kLogCategory{"EditorRenderPath"};
} // namespace

// ── Impl ────────────────────────────────────────────────────────────────────

struct EditorRenderPath::Impl {
    std::string shaderDir;

    std::unique_ptr<app::ScenePreviewRenderPath> scene;
    std::unique_ptr<imgui_backend::ImGuiBackend> imgui;

    bool imguiInitialized = false;
    std::chrono::steady_clock::time_point lastTime{};
    bool haveLastTime = false;

    // Lazily initialise the ImGui backend on the first Tick().
    // Requires a live frame (FrameResourceContext valid) to read framesInFlight.
    //
    // Takes the per-frame EngineContext by reference rather than caching one: the
    // EngineContext handed to Create() is a local in Application::Create() and is
    // gone by the time the first frame runs.  The game loop passes a fresh, valid
    // EngineContext into Tick() each frame, so we use that.
    [[nodiscard]] auto EnsureImGuiInitialized(app::EngineContext& engine) -> Result<void> {
        if (imguiInitialized) {
            return Result<void>::Ok();
        }

        auto frameCtxResult = engine.rhiDevice->GetFrameResourceContext();
        if (frameCtxResult.IsErr()) {
            return Result<void>::Err(
                frameCtxResult.GetError(),
                "EditorRenderPath ImGui init: " + std::string(frameCtxResult.GetMessage()));
        }
        const auto frameCtx = frameCtxResult.Unwrap();

        auto swapchainResult = engine.rhiDevice->GetSwapchain();
        if (swapchainResult.IsErr()) {
            return Result<void>::Err(
                swapchainResult.GetError(),
                "EditorRenderPath ImGui init: " + std::string(swapchainResult.GetMessage()));
        }
        const auto& swapchain = swapchainResult.Unwrap().get();

        imgui_backend::ImGuiBackendDesc desc;
        desc.device        = engine.rhiDevice;
        desc.shaderDir     = shaderDir;
        desc.colorFormat   = swapchain.GetFormat();
        desc.framesInFlight = frameCtx.framesInFlight;

        auto initResult = imgui->Initialize(desc);
        if (initResult.IsErr()) {
            return initResult;
        }

        imguiInitialized = true;
        DUCT_LOG_INFO(kLogCategory, "Editor ImGui backend initialized (%u frames in flight)",
                      frameCtx.framesInFlight);
        return Result<void>::Ok();
    }
};

// ── Lifecycle ────────────────────────────────────────────────────────────────

EditorRenderPath::EditorRenderPath() noexcept = default;
EditorRenderPath::~EditorRenderPath() = default;

// ── Factory ──────────────────────────────────────────────────────────────────

auto EditorRenderPath::Create(app::EngineContext& context, const std::string& shaderDir)
    -> Result<std::unique_ptr<EditorRenderPath>>
{
    auto validateResult = app::ValidateRenderingContext(context);
    if (validateResult.IsErr()) {
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            validateResult.GetError(), std::string(validateResult.GetMessage()));
    }

    auto sceneResult = app::ScenePreviewRenderPath::Create(
        context, shaderDir, app::SceneViewportOutput::ViewportTexture);
    if (sceneResult.IsErr()) {
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            sceneResult.GetError(),
            "EditorRenderPath scene: " + std::string(sceneResult.GetMessage()));
    }

    auto path = std::make_unique<EditorRenderPath>();
    path->impl_ = std::make_unique<Impl>();
    path->impl_->shaderDir = shaderDir;
    path->impl_->scene     = std::move(sceneResult).Unwrap();
    path->impl_->imgui     = std::make_unique<imgui_backend::ImGuiBackend>();

    DUCT_LOG_INFO(kLogCategory, "Editor render path created");
    return Result<std::unique_ptr<EditorRenderPath>>::Ok(std::move(path));
}

// ── IRenderPath interface ────────────────────────────────────────────────────

auto EditorRenderPath::Name() const noexcept -> std::string_view {
    return "editor";
}

auto EditorRenderPath::Tick(app::EngineContext& engine) -> Result<void> {
    // 1. Tick the inner scene path.
    auto sceneResult = impl_->scene->Tick(engine);
    if (sceneResult.IsErr()) {
        return sceneResult;
    }

    // 2. Lazily initialise ImGui (requires a live frame for framesInFlight).
    //    Uses the per-frame EngineContext — never a cached pointer (the Create()
    //    context is a local that no longer exists by the first frame).
    auto initResult = impl_->EnsureImGuiInitialized(engine);
    if (initResult.IsErr()) {
        return initResult;
    }

    // 3. Compute deltaSeconds with a steady clock.  ImGuiBackend requires > 0.
    const auto now = std::chrono::steady_clock::now();
    float dt = 1.0F / 60.0F;
    if (impl_->haveLastTime) {
        dt = std::chrono::duration<float>(now - impl_->lastTime).count();
        if (dt <= 0.0F) {
            dt = 1.0F / 60.0F;
        }
    }
    impl_->lastTime    = now;
    impl_->haveLastTime = true;

    // 4. Begin the ImGui frame.
    auto beginResult = impl_->imgui->BeginFrame(*engine.window, dt);
    if (beginResult.IsErr()) {
        return beginResult;
    }

    // 5. Build the UI.
    ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport());
    ImGui::ShowDemoWindow();

    // 6. End the ImGui frame (calls ImGui::Render internally).
    auto endResult = impl_->imgui->EndFrame(*engine.window);
    if (endResult.IsErr()) {
        return endResult;
    }

    return Result<void>::Ok();
}

auto EditorRenderPath::BuildFrameGraph(app::RenderPathFrameContext& context)
    -> Result<void>
{
    // Let the inner scene path add its two passes first:
    //   pass 1 — scene geometry  → SceneColor HDR
    //   pass 2 — tonemap         → ViewportColor LDR (finalState ShaderRead)
    auto sceneResult = impl_->scene->BuildFrameGraph(context);
    if (sceneResult.IsErr()) {
        return sceneResult;
    }

    // Add pass 3 — clear the swapchain and record ImGui draw data into it.
    // frameSlot is queried inside the execute callback because that is the
    // correct time (the callback runs in the same frame as the BeginFrame that
    // advanced the slot, but after the graph has been built).
    context.frameGraph.AddPass(frame_graph::PassDesc{
        .name    = "editor_swapchain",
        .type    = frame_graph::PassType::Graphics,
        .execute = [this](frame_graph::ExecuteContext& ctx) -> Result<void> {
            // Query swapchain dimensions and format.
            auto swapchainResult = ctx.device.GetSwapchain();
            if (swapchainResult.IsErr()) {
                return Result<void>::Err(
                    swapchainResult.GetError(),
                    "Editor swapchain pass: " + std::string(swapchainResult.GetMessage()));
            }
            const auto& swapchain = swapchainResult.Unwrap().get();

            // Query the current frame slot for per-slot descriptor indexing.
            auto frameCtxResult = ctx.device.GetFrameResourceContext();
            if (frameCtxResult.IsErr()) {
                return Result<void>::Err(
                    frameCtxResult.GetError(),
                    "Editor swapchain pass: " + std::string(frameCtxResult.GetMessage()));
            }
            const std::uint32_t frameSlot = frameCtxResult.Unwrap().frameSlot;

            // Build a swapchain RenderingInfo: clear to black, finalState Present.
            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind    = rhi::RenderingAttachmentTargetKind::Swapchain;
            renderingInfo.colorAttachment.format         = swapchain.GetFormat();
            renderingInfo.colorAttachment.clearColor     = {0.0F, 0.0F, 0.0F, 1.0F};
            renderingInfo.colorAttachment.loadOp         = rhi::LoadOp::Clear;
            renderingInfo.colorAttachment.storeOp        = rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState     = rhi::ResourceState::Present;
            renderingInfo.renderWidth                    = swapchain.GetWidth();
            renderingInfo.renderHeight                   = swapchain.GetHeight();

            auto beginResult = ctx.commandList.BeginRendering(renderingInfo);
            if (beginResult.IsErr()) {
                return beginResult;
            }

            auto renderResult = impl_->imgui->Render(ctx.commandList, frameSlot);
            if (renderResult.IsErr()) {
                // Close the rendering scope before propagating the error.
                (void)ctx.commandList.EndRendering();
                return renderResult;
            }

            return ctx.commandList.EndRendering();
        },
    });

    return Result<void>::Ok();
}

void EditorRenderPath::OnFramebufferResized(app::EngineContext& engine,
                                             std::uint32_t width,
                                             std::uint32_t height)
{
    impl_->scene->OnFramebufferResized(engine, width, height);
    // ImGui display size is updated automatically inside BeginFrame() via window
    // metrics queried from the platform::Window, so nothing else is needed here.
}

void EditorRenderPath::Shutdown(app::EngineContext& engine) {
    // Tear down in reverse construction order.
    if (impl_->imgui && impl_->imguiInitialized) {
        impl_->imgui->Shutdown();
    }
    if (impl_->scene) {
        impl_->scene->Shutdown(engine);
    }
    impl_->imgui.reset();
    impl_->scene.reset();
    impl_->imguiInitialized = false;

    DUCT_LOG_INFO(kLogCategory, "Editor render path destroyed");
}

auto EditorRenderPath::HandleEvent(app::EngineContext& /*engine*/,
                                    const platform::Event& event)
    -> Result<app::EventRouteResult>
{
    using ET = platform::EventType;
    using ER = app::EventRouteResult;

    // Cannot process events before ImGui is initialised.
    if (!impl_->imguiInitialized) {
        return Result<ER>::Ok(ER::PassThrough);
    }

    auto peResult = impl_->imgui->ProcessEvent(event);
    if (peResult.IsErr()) {
        return Result<ER>::Err(peResult.GetError(), std::string(peResult.GetMessage()));
    }

    // System events must never be consumed — the application loop must see them.
    switch (event.type) {
        case ET::Quit:
        case ET::WindowClose:
        case ET::WindowFramebufferResize:
            return Result<ER>::Ok(ER::PassThrough);
        default:
            break;
    }

    // Consume input events only when ImGui wants that category.
    switch (event.type) {
        case ET::MouseMove:
        case ET::MouseButtonDown:
        case ET::MouseButtonUp:
        case ET::MouseWheel:
            if (impl_->imgui->WantCaptureMouse()) {
                return Result<ER>::Ok(ER::Consumed);
            }
            return Result<ER>::Ok(ER::PassThrough);

        case ET::KeyDown:
        case ET::KeyUp:
        case ET::TextInput:
            if (impl_->imgui->WantCaptureKeyboard()) {
                return Result<ER>::Ok(ER::Consumed);
            }
            return Result<ER>::Ok(ER::PassThrough);

        default:
            return Result<ER>::Ok(ER::PassThrough);
    }
}

} // namespace duct::editor
