#include "labs/ui/dgui_lab/dgui_lab_render_path.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_frame_stats.h"
#include "labs/ui/dgui_lab/dgui_lab_app_state.h"
#include "labs/ui/dgui_lab/runtime/dgui_lab_router.h"
#include "labs/ui/dgui_lab/runtime/dgui_lab_runtime_host.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace duct::dgui_lab {

namespace {

constexpr log::Category kLogCategory{"DguiLab"};

[[nodiscard]] auto ValidateDguiLabContext(const app::EngineContext& context) -> Result<void> {
    if (context.window == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "DguiLab requires a Window");
    }
    return app::ValidateRenderDeviceContext(context);
}

class DguiLabFrameScope {
  public:
    DguiLabFrameScope(DguiLabRuntimeHost& runtime, app::EngineContext& engine) noexcept
        : runtime_(runtime), engine_(engine) {}

    DguiLabFrameScope(const DguiLabFrameScope&) = delete;
    auto operator=(const DguiLabFrameScope&) -> DguiLabFrameScope& = delete;

    ~DguiLabFrameScope() {
        if (!active_) {
            return;
        }
        if (auto result = runtime_.EndFrame(engine_); result.IsErr()) {
            DUCT_LOG_WARN(kLogCategory, "DguiLab ImGui frame auto-close failed: %s",
                          std::string(result.GetMessage()).c_str());
        }
    }

    [[nodiscard]] auto End() -> Result<void> {
        active_ = false;
        return runtime_.EndFrame(engine_);
    }

  private:
    DguiLabRuntimeHost& runtime_;
    app::EngineContext& engine_;
    bool active_ = true;
};

} // namespace

struct DguiLabRenderPath::Impl {
    DguiLabRuntimeHost runtime;
    DguiLabRouter router;
    DguiLabAppState state;

    [[nodiscard]] auto EnsureInitialized(app::EngineContext& engine) -> Result<void> {
        auto initResult = runtime.EnsureInitialized(engine, state.diagnostics);
        if (initResult.IsErr()) {
            return initResult;
        }

        DUCT_LOG_INFO(kLogCategory, "DGUI Lab render path initialized");
        return Result<void>::Ok();
    }
};

DguiLabRenderPath::DguiLabRenderPath() noexcept = default;
DguiLabRenderPath::~DguiLabRenderPath() = default;

auto DguiLabRenderPath::Create(app::EngineContext& context, const std::string& shaderDir)
    -> Result<std::unique_ptr<DguiLabRenderPath>> {
    auto validateResult = ValidateDguiLabContext(context);
    if (validateResult.IsErr()) {
        return Result<std::unique_ptr<DguiLabRenderPath>>::Err(
            validateResult.GetError(), std::string(validateResult.GetMessage()));
    }

    auto path = std::make_unique<DguiLabRenderPath>();
    path->impl_ = std::make_unique<Impl>();
    path->impl_->runtime.SetShaderDir(shaderDir);
    return Result<std::unique_ptr<DguiLabRenderPath>>::Ok(std::move(path));
}

auto DguiLabRenderPath::Name() const noexcept -> std::string_view {
    return "dgui_lab";
}

auto DguiLabRenderPath::Tick(app::EngineContext& engine) -> Result<void> {
    auto initResult = impl_->EnsureInitialized(engine);
    if (initResult.IsErr()) {
        return initResult;
    }

    auto beginResult = impl_->runtime.BeginFrame(engine);
    if (beginResult.IsErr()) {
        return beginResult;
    }
    DguiLabFrameScope frame{impl_->runtime, engine};

    auto drawContext = impl_->runtime.CreateDrawContext();
    if (drawContext.IsErr()) {
        return Result<void>::Err(drawContext.GetError(),
                                 "DguiLab draw context: " + std::string(drawContext.GetMessage()));
    }
    const ui_runtime::UiDrawContext ui = drawContext.Unwrap();

    ClearDguiLabFrameDiagnostics(impl_->state);
    auto dguiContext = dgui::BeginDguiFrame(ui);
    const dgui::DguiContext* dgui = nullptr;
    if (dguiContext.IsOk()) {
        dgui = &dguiContext.Unwrap();
    } else {
        impl_->state.diagnostics.dgui = "DGUI frame: " + std::string(dguiContext.GetMessage());
    }

    auto routeResult = impl_->router.Draw(impl_->state, ui, dgui);
    if (routeResult.IsErr()) {
        return routeResult;
    }

    auto endResult = frame.End();
    if (endResult.IsErr()) {
        return endResult;
    }

    auto stats = dgui::CollectDguiFrameStats();
    if (stats.IsOk()) {
        impl_->state.previousDguiFrameStats = stats.Unwrap();
        impl_->state.diagnostics.dguiFrameStats.clear();
    } else {
        impl_->state.diagnostics.dguiFrameStats =
            "DGUI frame stats: " + std::string(stats.GetMessage());
    }

    return Result<void>::Ok();
}

auto DguiLabRenderPath::BuildFrameGraph(app::RenderPathFrameContext& context) -> Result<void> {
    auto& builder = context.frameGraph.GetBuilder();
    if (context.engine.rhiDevice == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "DguiLab requires an RHI device");
    }
    if (!context.renderFrameResource.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiLab requires a render frame resource context");
    }
    if (context.renderFrameResource->framesInFlight != DguiLabRuntimeHost::kFramesInFlight) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DguiLab render frame resource framesInFlight does not match ImGui backend setup");
    }
    auto swapchainResult = context.engine.rhiDevice->GetSwapchain();
    if (swapchainResult.IsErr()) {
        return Result<void>::Err(swapchainResult.GetError(),
                                 "DguiLab swapchain declaration failed: " +
                                     std::string(swapchainResult.GetMessage()));
    }
    const auto& swapchain = swapchainResult.Unwrap().get();
    const auto backbuffer = builder.ImportBackbuffer(
        "swapchain", frame_graph::FrameGraphTextureDesc{
                         .width = swapchain.GetWidth(),
                         .height = swapchain.GetHeight(),
                         .format = swapchain.GetFormat(),
                         .initialState = rhi::ResourceState::Present,
                         .debugName = "swapchain",
                         .importedOwnership = frame_graph::ImportedResourceOwnership::Swapchain,
                         .lifetime = frame_graph::FrameResourceLifetime::ImportedCurrentFrame,
                         .outputKind = frame_graph::FrameOutputKind::Swapchain,
                         .outputPolicy = frame_graph::FrameOutputPolicy::DirectPresent,
                         .frameSerial = context.renderFrameResource->frameSerial,
                         .frameSlot = context.renderFrameResource->frameSlot,
                     });
    const std::uint32_t renderFrameSlot = context.renderFrameResource->frameSlot;

    auto passResult = builder.BeginPass(
        "dgui_lab_swapchain", frame_graph::PassType::Graphics,
        [this, renderFrameSlot](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto swapchainResult = ctx.device.GetSwapchain();
            if (swapchainResult.IsErr()) {
                return Result<void>::Err(swapchainResult.GetError(),
                                         "DguiLab swapchain pass: " +
                                             std::string(swapchainResult.GetMessage()));
            }
            const auto& swapchain = swapchainResult.Unwrap().get();

            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind =
                rhi::RenderingAttachmentTargetKind::Swapchain;
            renderingInfo.colorAttachment.format = swapchain.GetFormat();
            renderingInfo.colorAttachment.clearColor = {0.0015F, 0.0018F, 0.0021F, 1.0F};
            renderingInfo.colorAttachment.loadOp = rhi::LoadOp::Clear;
            renderingInfo.colorAttachment.storeOp = rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState = rhi::ResourceState::Present;
            renderingInfo.renderWidth = swapchain.GetWidth();
            renderingInfo.renderHeight = swapchain.GetHeight();
            renderingInfo.transitionPolicy = rhi::RenderingTransitionPolicy::External;

            auto beginResult = ctx.commandList.BeginRendering(renderingInfo);
            if (beginResult.IsErr()) {
                return beginResult;
            }

            auto renderResult = impl_->runtime.Render(ctx.commandList, renderFrameSlot);
            if (renderResult.IsErr()) {
                (void)ctx.commandList.EndRendering();
                return renderResult;
            }

            return ctx.commandList.EndRendering();
        });
    if (passResult.IsErr()) {
        return passResult;
    }
    return builder.SetColorAttachment(backbuffer, rhi::LoadOp::Clear, rhi::StoreOp::Store);
}

void DguiLabRenderPath::OnFramebufferResized(app::EngineContext&, std::uint32_t, std::uint32_t) {}

void DguiLabRenderPath::Shutdown(app::EngineContext&) {
    impl_->runtime.Shutdown();
    DUCT_LOG_INFO(kLogCategory, "DGUI Lab render path shut down");
}

auto DguiLabRenderPath::HandleEvent(app::EngineContext&, const platform::Event& event)
    -> Result<app::EventRouteResult> {
    using ET = platform::EventType;
    using ER = app::EventRouteResult;

    if (!impl_->runtime.IsInitialized()) {
        return Result<ER>::Ok(ER::PassThrough);
    }

    auto processResult = impl_->runtime.ProcessEvent(event);
    if (processResult.IsErr()) {
        return Result<ER>::Err(processResult.GetError(), std::string(processResult.GetMessage()));
    }

    switch (event.type) {
    case ET::Quit:
    case ET::WindowClose:
    case ET::WindowFramebufferResize:
        return Result<ER>::Ok(ER::PassThrough);
    default:
        break;
    }

    if (impl_->runtime.WantCaptureMouse() || impl_->runtime.WantCaptureKeyboard()) {
        return Result<ER>::Ok(ER::Consumed);
    }
    return Result<ER>::Ok(ER::PassThrough);
}

} // namespace duct::dgui_lab
