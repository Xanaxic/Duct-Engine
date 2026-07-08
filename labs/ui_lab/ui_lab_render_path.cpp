#include "labs/ui_lab/ui_lab_render_path.h"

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
#include "engine/ui/imgui_theme/imgui_theme.h"
#include "labs/ui_lab/runtime/ui_lab_router.h"
#include "labs/ui_lab/runtime/ui_lab_runtime_host.h"
#include "labs/ui_lab/surfaces/editor_shell_lab_host.h"
#include "labs/ui_lab/ui_lab_app_state.h"
#include "labs/ui_lab/windows/widget_inspector_persist.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace duct::ui_lab {

namespace {

constexpr log::Category kLogCategory{"UiLab"};

[[nodiscard]] auto ValidateUiLabContext(const app::EngineContext& context) -> Result<void> {
    if (context.window == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "UiLab requires a Window");
    }
    return app::ValidateRenderDeviceContext(context);
}

class UiLabFrameScope {
  public:
    UiLabFrameScope(UiLabRuntimeHost& runtime, app::EngineContext& engine) noexcept
        : runtime_(runtime), engine_(engine) {}

    UiLabFrameScope(const UiLabFrameScope&) = delete;
    auto operator=(const UiLabFrameScope&) -> UiLabFrameScope& = delete;

    ~UiLabFrameScope() {
        if (!active_) {
            return;
        }
        if (auto result = runtime_.EndFrame(engine_); result.IsErr()) {
            DUCT_LOG_WARN(kLogCategory, "UiLab ImGui frame auto-close failed: %s",
                          std::string(result.GetMessage()).c_str());
        }
    }

    [[nodiscard]] auto End() -> Result<void> {
        active_ = false;
        return runtime_.EndFrame(engine_);
    }

  private:
    UiLabRuntimeHost& runtime_;
    app::EngineContext& engine_;
    bool active_ = true;
};

} // namespace

struct UiLabRenderPath::Impl {
    UiLabRuntimeHost runtime;
    UiLabRouter router;
    UiLabAppState state;

    [[nodiscard]] auto EnsureInitialized(app::EngineContext& engine) -> Result<void> {
        auto initResult = runtime.EnsureInitialized(engine, state.diagnostics);
        if (initResult.IsErr()) {
            return initResult;
        }

        if (state.editorShellHost != nullptr) {
            return Result<void>::Ok();
        }

        state.editorShellHost = std::make_unique<EditorShellLabHost>();
        state.editorShellHost->SetThemeStore(runtime.ThemeStore());
        auto hostInit = state.editorShellHost->Initialize();
        if (hostInit.IsErr()) {
            runtime.Shutdown();
            return Result<void>::Err(hostInit.GetError(), "UiLab EditorShellLabHost: " +
                                                              std::string(hostInit.GetMessage()));
        }

        // Seed the widget-inspector draft from the compiled theme source, then
        // overlay any persisted scratch draft. Missing file is not an error.
        if (auto seed = SeedWidgetInspectorDraft(state.inspector); seed.IsErr()) {
            return Result<void>::Err(seed.GetError(), "UiLab widget inspector seed: " +
                                                          std::string(seed.GetMessage()));
        }
        if (auto load = LoadWidgetInspectorDraft(state.inspector, WidgetInspectorDraftPath());
            load.IsErr()) {
            DUCT_LOG_WARN(kLogCategory, "UiLab widget draft load failed: %s",
                          std::string(load.GetMessage()).c_str());
        }
        state.inspector.initialized = true;

        DUCT_LOG_INFO(kLogCategory, "UI Lab render path initialized");
        return Result<void>::Ok();
    }
};

UiLabRenderPath::UiLabRenderPath() noexcept = default;
UiLabRenderPath::~UiLabRenderPath() = default;

auto UiLabRenderPath::Create(app::EngineContext& context, const std::string& shaderDir)
    -> Result<std::unique_ptr<UiLabRenderPath>> {
    auto validateResult = ValidateUiLabContext(context);
    if (validateResult.IsErr()) {
        return Result<std::unique_ptr<UiLabRenderPath>>::Err(
            validateResult.GetError(), std::string(validateResult.GetMessage()));
    }

    auto path = std::make_unique<UiLabRenderPath>();
    path->impl_ = std::make_unique<Impl>();
    path->impl_->runtime.SetShaderDir(shaderDir);
    return Result<std::unique_ptr<UiLabRenderPath>>::Ok(std::move(path));
}

auto UiLabRenderPath::Name() const noexcept -> std::string_view {
    return "ui_lab";
}

auto UiLabRenderPath::Tick(app::EngineContext& engine) -> Result<void> {
    auto initResult = impl_->EnsureInitialized(engine);
    if (initResult.IsErr()) {
        return initResult;
    }

    auto beginResult = impl_->runtime.BeginFrame(engine);
    if (beginResult.IsErr()) {
        return beginResult;
    }
    UiLabFrameScope frame{impl_->runtime, engine};

    // Reapply the widget-inspector theme at the top of the frame (ImGui context
    // is live, before BeginDguiFrame). Live preview applies the mutable draft;
    // when off, the compiled defaults are reapplied so the draft is bypassed
    // without being discarded. This drives the whole showcase — both DGUI
    // self-drawn widgets (via the theme store) and raw ImGui widgets (via
    // ApplyThemeToImGuiStyle inside ReapplyTheme). A 1-frame latency vs. the
    // inspector edit is intentional and imperceptible.
    if (impl_->state.inspector.initialized) {
        Result<void> reapply = Result<void>::Ok();
        if (impl_->state.inspector.livePreview) {
            reapply = impl_->runtime.ReapplyTheme(impl_->state.inspector.draftSource);
        } else if (auto defaults =
                       imgui_theme::MakeThemeSource(imgui_theme::EditorThemeId::DuctIndustrialGraphite);
                   defaults.IsOk()) {
            reapply = impl_->runtime.ReapplyTheme(defaults.Unwrap());
        }
        if (reapply.IsErr()) {
            impl_->state.diagnostics.theme =
                "Widget inspector reapply: " + std::string(reapply.GetMessage());
        }
    }

    auto drawContext = impl_->runtime.CreateDrawContext();
    if (drawContext.IsErr()) {
        return Result<void>::Err(drawContext.GetError(),
                                 "UiLab draw context: " + std::string(drawContext.GetMessage()));
    }
    const ui_runtime::UiDrawContext ui = drawContext.Unwrap();

    ClearUiLabFrameDiagnostics(impl_->state);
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

auto UiLabRenderPath::BuildFrameGraph(app::RenderPathFrameContext& context) -> Result<void> {
    auto& builder = context.frameGraph.GetBuilder();
    if (context.engine.rhiDevice == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "UiLab requires an RHI device");
    }
    if (!context.renderFrameResource.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UiLab requires a render frame resource context");
    }
    if (context.renderFrameResource->framesInFlight != UiLabRuntimeHost::kFramesInFlight) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "UiLab render frame resource framesInFlight does not match ImGui backend setup");
    }
    auto swapchainResult = context.engine.rhiDevice->GetSwapchain();
    if (swapchainResult.IsErr()) {
        return Result<void>::Err(swapchainResult.GetError(),
                                 "UiLab swapchain declaration failed: " +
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
        "ui_lab_swapchain", frame_graph::PassType::Graphics,
        [this, renderFrameSlot](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto swapchainResult = ctx.device.GetSwapchain();
            if (swapchainResult.IsErr()) {
                return Result<void>::Err(swapchainResult.GetError(),
                                         "UiLab swapchain pass: " +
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

void UiLabRenderPath::OnFramebufferResized(app::EngineContext&, std::uint32_t, std::uint32_t) {}

void UiLabRenderPath::Shutdown(app::EngineContext&) {
    // Backstop: persist the widget-inspector draft even if the last edit did not
    // trigger a debounced save (e.g. app closed mid-drag).
    if (impl_->state.inspector.initialized) {
        if (auto save = SaveWidgetInspectorDraft(impl_->state.inspector, WidgetInspectorDraftPath());
            save.IsErr()) {
            DUCT_LOG_WARN(kLogCategory, "UiLab widget draft shutdown-save failed: %s",
                          std::string(save.GetMessage()).c_str());
        }
    }
    impl_->runtime.Shutdown();
    DUCT_LOG_INFO(kLogCategory, "UI Lab render path shut down");
}

auto UiLabRenderPath::HandleEvent(app::EngineContext&, const platform::Event& event)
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

} // namespace duct::ui_lab
