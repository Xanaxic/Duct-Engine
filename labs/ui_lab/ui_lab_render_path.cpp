#include "labs/ui_lab/ui_lab_render_path.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/platform/window.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_frame_stats.h"
#include "engine/ui/dgui/dgui_visual_budget.h"
#include "engine/ui/imgui_backend/imgui_backend.h"
#include "engine/ui/imgui_backend/imgui_font_assets.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_runtime.h"
#include "labs/ui_lab/ui_lab_app_state.h"
#include "labs/ui_lab/windows/button_gallery_window.h"
#include "labs/ui_lab/windows/dgui_foundation_window.h"
#include "labs/ui_lab/windows/dgui_quality_matrix_window.h"
#include "labs/ui_lab/windows/diagnostics_window.h"
#include "labs/ui_lab/windows/dialog_feedback_matrix_window.h"
#include "labs/ui_lab/windows/icon_gallery_window.h"
#include "labs/ui_lab/windows/panel_shell_matrix_window.h"
#include "labs/ui_lab/windows/theme_gallery_window.h"
#include "labs/ui_lab/windows/toolbar_gallery_window.h"
#include "labs/ui_lab/windows/ui_lab_control_window.h"
#include "labs/ui_lab/windows/viewport_chrome_matrix_window.h"
#include "labs/ui_lab/workspace/ui_lab_workspace.h"

#include <imgui.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::ui_lab {

namespace {

constexpr log::Category kLogCategory{"UiLab"};
constexpr std::uint32_t kUiLabFramesInFlight = 2;
constexpr std::uint32_t kDguiFoundationMaxUiTextures =
    static_cast<std::uint32_t>(dgui::kDguiFoundationGalleryBudget.maxUiTextures);

[[nodiscard]] auto ValidateUiLabContext(const app::EngineContext& context) -> Result<void> {
    if (context.window == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "UiLab requires a Window");
    }
    return app::ValidateRenderDeviceContext(context);
}

[[nodiscard]] auto ResolveOptionalUiAsset(io::VFS& vfs, std::string_view virtualPath,
                                          std::string& diagnostics)
    -> std::optional<std::filesystem::path> {
    auto resolved = vfs.Resolve(virtualPath);
    if (resolved.IsOk()) {
        return resolved.Unwrap();
    }
    const std::string message = "UiLab optional UI asset: " + std::string(resolved.GetMessage());
    if (diagnostics.empty()) {
        diagnostics = message;
    }
    DUCT_LOG_WARN(kLogCategory, "%s", message.c_str());
    return std::nullopt;
}

class ImGuiFrameScope {
  public:
    ImGuiFrameScope(imgui_backend::ImGuiBackend& imgui, platform::Window& window) noexcept
        : imgui_(imgui), window_(window) {}

    ImGuiFrameScope(const ImGuiFrameScope&) = delete;
    auto operator=(const ImGuiFrameScope&) -> ImGuiFrameScope& = delete;

    ~ImGuiFrameScope() {
        if (!active_) {
            return;
        }
        if (auto result = imgui_.EndFrame(window_); result.IsErr()) {
            DUCT_LOG_WARN(kLogCategory, "UiLab ImGui frame auto-close failed: %s",
                          std::string(result.GetMessage()).c_str());
        }
    }

    [[nodiscard]] auto End() -> Result<void> {
        active_ = false;
        return imgui_.EndFrame(window_);
    }

  private:
    imgui_backend::ImGuiBackend& imgui_;
    platform::Window& window_;
    bool active_ = true;
};

} // namespace

struct UiLabRenderPath::Impl {
    std::string shaderDir;
    imgui_backend::ImGuiBackend imgui;
    bool imguiInitialized = false;
    ui_runtime::EditorUiRuntime uiRuntime;
    UiLabAppState state;
    std::chrono::steady_clock::time_point lastTime{};
    bool haveLastTime = false;

    [[nodiscard]] auto EnsureInitialized(app::EngineContext& engine) -> Result<void> {
        if (imguiInitialized) {
            return Result<void>::Ok();
        }

        auto swapchainResult = engine.rhiDevice->GetSwapchain();
        if (swapchainResult.IsErr()) {
            return Result<void>::Err(swapchainResult.GetError(),
                                     "UiLab ImGui init: " +
                                         std::string(swapchainResult.GetMessage()));
        }

        imgui_backend::ImGuiBackendDesc desc;
        desc.device = engine.rhiDevice;
        desc.shaderDir = shaderDir;
        desc.textureBudget.maxTextures = kDguiFoundationMaxUiTextures;
        if (engine.vfs == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData, "UiLab requires VFS for UI assets");
        }
        auto dpiScale = engine.window->GetDisplayScale();
        if (dpiScale.IsErr()) {
            return Result<void>::Err(dpiScale.GetError(),
                                     "UiLab dpi scale: " + std::string(dpiScale.GetMessage()));
        }
        auto fontAssets =
            imgui_backend::BuildDuctGraphiteFontAssets(*engine.vfs, dpiScale.Unwrap());
        if (fontAssets.IsErr()) {
            return Result<void>::Err(fontAssets.GetError(), std::string(fontAssets.GetMessage()));
        }
        auto iconPath = engine.vfs->Resolve(ui_runtime::kGeneratedEditorIconAtlasVirtualPath);
        if (iconPath.IsErr()) {
            return Result<void>::Err(iconPath.GetError(),
                                     "UiLab icon atlas: " + std::string(iconPath.GetMessage()));
        }
        desc.iconAtlasPath = iconPath.Unwrap().string();
        auto noisePath = ResolveOptionalUiAsset(
            *engine.vfs, "/engine/ui/effects/duct_noise_atlas.png", state.diagnostics.dgui);
        if (noisePath.has_value()) {
            desc.noiseAtlasPath = noisePath->string();
        }
        auto shadowPath = ResolveOptionalUiAsset(
            *engine.vfs, "/engine/ui/effects/duct_shadow_atlas.png", state.diagnostics.dgui);
        if (shadowPath.has_value()) {
            desc.shadowAtlasPath = shadowPath->string();
        }
        desc.fontAssets = std::move(fontAssets).Unwrap();
        desc.colorFormat = swapchainResult.Unwrap().get().GetFormat();
        desc.framesInFlight = kUiLabFramesInFlight;

        auto initResult = imgui.Initialize(desc);
        if (initResult.IsErr()) {
            return initResult;
        }

        auto iconAtlas = imgui.GetIconAtlasInfo();
        if (iconAtlas.IsErr()) {
            imgui.Shutdown();
            return Result<void>::Err(iconAtlas.GetError(), "UiLab icon atlas info: " +
                                                               std::string(iconAtlas.GetMessage()));
        }

        std::vector<ui_runtime::UiEffectTextureDesc> effectTextures;
        auto noiseAtlas = imgui.GetNoiseAtlasInfo();
        if (noiseAtlas.IsOk()) {
            const auto info = noiseAtlas.Unwrap();
            effectTextures.push_back(ui_runtime::UiEffectTextureDesc{
                .role = ui_runtime::UiTextureRole::NoiseAtlas,
                .textureId = info.textureId.Pack(),
                .width = info.width,
                .height = info.height,
            });
        } else if (!desc.noiseAtlasPath.empty() && state.diagnostics.dgui.empty()) {
            state.diagnostics.dgui =
                "UiLab noise atlas info: " + std::string(noiseAtlas.GetMessage());
        }
        auto shadowAtlas = imgui.GetShadowAtlasInfo();
        if (shadowAtlas.IsOk()) {
            const auto info = shadowAtlas.Unwrap();
            effectTextures.push_back(ui_runtime::UiEffectTextureDesc{
                .role = ui_runtime::UiTextureRole::ShadowAtlas,
                .textureId = info.textureId.Pack(),
                .width = info.width,
                .height = info.height,
            });
        } else if (!desc.shadowAtlasPath.empty() && state.diagnostics.dgui.empty()) {
            state.diagnostics.dgui =
                "UiLab shadow atlas info: " + std::string(shadowAtlas.GetMessage());
        }

        ui_runtime::EditorUiRuntimeDesc runtimeDesc{
            .fontResolver = &imgui.GetFontResolver(),
            .iconAtlas =
                ui_runtime::UiIconAtlasDesc{
                    .textureId = iconAtlas.Unwrap().textureId.Pack(),
                    .width = iconAtlas.Unwrap().width,
                    .height = iconAtlas.Unwrap().height,
                },
            .iconManifest = ui_runtime::GeneratedEditorIconManifest(),
            .effectTextures = effectTextures.data(),
            .effectTextureCount = effectTextures.size(),
            .dpiScale = dpiScale.Unwrap(),
        };
        runtimeDesc.texturePolicy.maxTextures = kDguiFoundationMaxUiTextures;
        auto runtimeResult = uiRuntime.Initialize(runtimeDesc);
        if (runtimeResult.IsErr()) {
            imgui.Shutdown();
            return Result<void>::Err(runtimeResult.GetError(),
                                     "UiLab UI runtime: " +
                                         std::string(runtimeResult.GetMessage()));
        }

        imguiInitialized = true;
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
    path->impl_->shaderDir = shaderDir;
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

    const auto now = std::chrono::steady_clock::now();
    float dt = 1.0F / 60.0F;
    if (impl_->haveLastTime) {
        dt = std::chrono::duration<float>(now - impl_->lastTime).count();
        if (dt <= 0.0F) {
            dt = 1.0F / 60.0F;
        }
    }
    impl_->lastTime = now;
    impl_->haveLastTime = true;

    auto beginResult = impl_->imgui.BeginFrame(*engine.window, dt);
    if (beginResult.IsErr()) {
        return beginResult;
    }
    ImGuiFrameScope frame{impl_->imgui, *engine.window};

    auto drawContext = impl_->uiRuntime.CreateDrawContext();
    if (drawContext.IsErr()) {
        return Result<void>::Err(drawContext.GetError(),
                                 "UiLab draw context: " + std::string(drawContext.GetMessage()));
    }
    const ui_runtime::UiDrawContext ui = drawContext.Unwrap();
    const bool layoutResetWasPending = impl_->state.resetWindowLayout;

    ClearUiLabFrameDiagnostics(impl_->state);
    auto dguiContext = dgui::BeginDguiFrame(ui);
    const dgui::DguiContext* dgui = nullptr;
    if (dguiContext.IsOk()) {
        dgui = &dguiContext.Unwrap();
    } else {
        impl_->state.diagnostics.dgui = "DGUI frame: " + std::string(dguiContext.GetMessage());
    }

    DrawUiLabControlWindow(impl_->state);
    impl_->state.workspace.diagnostic.clear();
    if (auto launcher = DrawUiLabProjectLauncherPage(impl_->state, ui, dgui); launcher.IsErr()) {
        impl_->state.diagnostics.workspace =
            "Project Launcher page: " + std::string(launcher.GetMessage());
    }
    if (auto editor = DrawUiLabEditorWorkspacePage(impl_->state, ui, dgui); editor.IsErr()) {
        impl_->state.diagnostics.workspace =
            "Editor Workspace page: " + std::string(editor.GetMessage());
    }
    if (auto chrome = DrawUiLabWindowChromePage(impl_->state, ui, dgui); chrome.IsErr()) {
        impl_->state.diagnostics.workspace =
            "Window Chrome page: " + std::string(chrome.GetMessage());
    }
    ResetUiLabCertificationRecords(impl_->state);
    DrawDguiFoundationWindow(impl_->state, dgui);
    DrawIconGalleryWindow(impl_->state, ui);
    DrawButtonGalleryWindow(impl_->state, ui, dgui);
    DrawToolbarGalleryWindow(impl_->state, ui);
    DrawPanelShellMatrixWindow(impl_->state, ui, dgui);
    DrawViewportChromeMatrixWindow(impl_->state, ui, dgui);
    DrawDialogFeedbackMatrixWindow(impl_->state, dgui);
    DrawDguiQualityMatrixWindow(impl_->state, dgui);
    DrawThemeGalleryWindow(impl_->state, ui);
    DrawDiagnosticsWindow(impl_->state, ui);
    if (layoutResetWasPending) {
        impl_->state.resetWindowLayout = false;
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
    if (context.renderFrameResource->framesInFlight != kUiLabFramesInFlight) {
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

            auto renderResult = impl_->imgui.Render(ctx.commandList, renderFrameSlot);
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
    if (impl_->imguiInitialized) {
        impl_->imgui.Shutdown();
        impl_->imguiInitialized = false;
    }
    DUCT_LOG_INFO(kLogCategory, "UI Lab render path shut down");
}

auto UiLabRenderPath::HandleEvent(app::EngineContext&, const platform::Event& event)
    -> Result<app::EventRouteResult> {
    using ET = platform::EventType;
    using ER = app::EventRouteResult;

    if (!impl_->imguiInitialized) {
        return Result<ER>::Ok(ER::PassThrough);
    }

    auto processResult = impl_->imgui.ProcessEvent(event);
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

    if (impl_->imgui.WantCaptureMouse() || impl_->imgui.WantCaptureKeyboard()) {
        return Result<ER>::Ok(ER::Consumed);
    }
    return Result<ER>::Ok(ER::PassThrough);
}

} // namespace duct::ui_lab
