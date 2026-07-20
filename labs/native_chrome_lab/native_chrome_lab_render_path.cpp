#include "labs/native_chrome_lab/native_chrome_lab_render_path.h"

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
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_framework/editor_settings.h"
#include "engine/ui/editor_widgets/duct_window_chrome.h"
#include "engine/ui/imgui_backend/imgui_backend.h"
#include "engine/ui/imgui_backend/imgui_font_assets.h"

#include <imgui.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace duct::native_chrome_lab {

namespace {

constexpr log::Category kLogCategory{"NativeChromeLab"};
constexpr std::uint32_t kFramesInFlight = 2;

[[nodiscard]] auto ValidateContext(const app::EngineContext& context) -> Result<void> {
    if (context.window == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "NativeChromeLab requires a Window",
                                 duct::ErrorSubsystem::Editor);
    }
    return app::ValidateRenderDeviceContext(context);
}

class ImGuiFrameScope {
  public:
    ImGuiFrameScope(imgui_backend::ImGuiBackend& imgui, platform::Window& window,
                    ui_runtime::UiHostFrameToken token) noexcept
        : imgui_(imgui), window_(window), token_(token) {}

    ImGuiFrameScope(const ImGuiFrameScope&) = delete;
    auto operator=(const ImGuiFrameScope&) -> ImGuiFrameScope& = delete;

    ~ImGuiFrameScope() {
        if (!active_) {
            return;
        }
        if (auto result = imgui_.EndFrame(window_, token_); result.IsErr()) {
            DUCT_LOG_WARN(kLogCategory, "NativeChromeLab ImGui frame auto-close failed: %s",
                          std::string(result.GetError().Message()).c_str());
        }
    }

    [[nodiscard]] auto End() -> Result<imgui_backend::UiBackendFinalizedFrameToken> {
        active_ = false;
        return imgui_.EndFrame(window_, token_);
    }

  private:
    imgui_backend::ImGuiBackend& imgui_;
    platform::Window& window_;
    ui_runtime::UiHostFrameToken token_{};
    bool active_ = true;
};

[[nodiscard]] auto BoolText(bool value) noexcept -> const char* {
    return value ? "yes" : "no";
}

void DrawCapabilities(const platform::WindowChromeCapabilities& capabilities) {
    ImGui::SeparatorText("Window Capabilities");
    ImGui::Text("native decorated: %s", BoolText(capabilities.nativeDecorated));
    ImGui::Text("custom editor chrome: %s", BoolText(capabilities.customEditorChrome));
    ImGui::Text("native handle: %s", BoolText(capabilities.nativeHandleAvailable));
    ImGui::Text("style preserved: %s", BoolText(capabilities.stylePreserved));
    ImGui::Text("DWM frame extension: %s", BoolText(capabilities.dwmFrameExtension));
    ImGui::Text("snap layout hit-test: %s", BoolText(capabilities.snapLayoutHitTest));
    ImGui::Text("system menu: %s", BoolText(capabilities.systemMenu));
    ImGui::Text("DPI-aware metrics: %s", BoolText(capabilities.dpiAwareMetrics));
    ImGui::Text("client chrome hit-test: %s", BoolText(capabilities.clientChromeHitTest));
    ImGui::Text("maximize action owner: %s",
                capabilities.maximizeButtonActionOwner ==
                        platform::WindowMaximizeButtonActionOwner::Client
                    ? "client"
                    : "platform");
    ImGui::Text("SDL video driver: %s",
                capabilities.videoDriver.empty() ? "unknown" : capabilities.videoDriver.c_str());
    ImGui::Text("DPI: %u", capabilities.dpi);
    if (!capabilities.diagnostic.empty()) {
        ImGui::TextWrapped("diagnostic: %s", capabilities.diagnostic.c_str());
    }
}

} // namespace

struct NativeChromeLabRenderPath::Impl {
    NativeChromeLabOptions options{};
    std::string shaderDir;
    imgui_backend::ImGuiBackend imgui;
    bool imguiInitialized = false;
    editor::EditorChromeController chromeController{};
    std::chrono::steady_clock::time_point lastTime{};
    bool haveLastTime = false;
    bool dirty = false;
    bool closePending = false;
    bool customFrameSubmitted = false;
    std::optional<imgui_backend::UiBackendFinalizedFrameToken> uiFinalizedFrame;
    float dpiScale = 1.0F;
    platform::WindowChromeCapabilities capabilities{};
    std::string diagnostic;
    std::array<bool, 9> checklist{};

    [[nodiscard]] auto EnsureInitialized(app::EngineContext& engine) -> Result<void> {
        if (imguiInitialized) {
            return Result<void>::Ok();
        }

        if (engine.vfs == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "NativeChromeLab requires VFS for UI fonts",
                                     duct::ErrorSubsystem::Editor);
        }
        auto swapchainResult = engine.rhiDevice->GetSwapchain();
        if (swapchainResult.IsErr()) {
            return duct::PropagateError(std::move(swapchainResult).TakeError(),
                                        "NativeChromeLab swapchain");
        }
        auto scaleResult = engine.window->GetDisplayScale();
        if (scaleResult.IsErr()) {
            return duct::PropagateError(std::move(scaleResult).TakeError(),
                                        "NativeChromeLab dpi scale");
        }
        dpiScale = scaleResult.Unwrap();

        auto fontAssets = imgui_backend::BuildDuctGraphiteFontAssets(*engine.vfs, dpiScale);
        if (fontAssets.IsErr()) {
            return Result<void>::Err(std::move(fontAssets).TakeError());
        }

        imgui_backend::ImGuiBackendDesc desc;
        desc.device = engine.rhiDevice;
        desc.shaderDir = shaderDir;
        desc.fontAssets = std::move(fontAssets).Unwrap();
        desc.colorFormat = swapchainResult.Unwrap().get().GetFormat();
        desc.framesInFlight = kFramesInFlight;

        auto initResult = imgui.Initialize(desc);
        if (initResult.IsErr()) {
            return initResult;
        }

        editor_framework::EditorWindowSettings settings{};
        settings.chromeMode = ToWindowChromeMode(options.mode);
        auto chromeInit = chromeController.Initialize(*engine.window, settings);
        if (chromeInit.IsErr()) {
            imgui.Shutdown();
            return duct::PropagateError(std::move(chromeInit).TakeError(),
                                        "NativeChromeLab chrome init");
        }

        dirty = options.startDirty;
        imguiInitialized = true;
        DUCT_LOG_INFO(kLogCategory, "Native Chrome Lab initialized in %.*s mode",
                      static_cast<int>(ToString(options.mode).size()),
                      ToString(options.mode).data());
        return Result<void>::Ok();
    }

    [[nodiscard]] auto RefreshWindowDiagnostics(platform::Window& window) -> Result<void> {
        auto scaleResult = window.GetDisplayScale();
        if (scaleResult.IsErr()) {
            return duct::PropagateError(std::move(scaleResult).TakeError(),
                                        "NativeChromeLab dpi scale");
        }
        dpiScale = scaleResult.Unwrap();

        auto capabilitiesResult = window.GetChromeCapabilities();
        if (capabilitiesResult.IsErr()) {
            return duct::PropagateError(std::move(capabilitiesResult).TakeError(),
                                        "NativeChromeLab chrome capabilities");
        }
        capabilities = std::move(capabilitiesResult).Unwrap();
        return Result<void>::Ok();
    }

    [[nodiscard]] auto SubmitCustomChromeHitTest(platform::Window& window) -> Result<void> {
        auto logicalSize = window.GetLogicalSize();
        if (logicalSize.IsErr()) {
            return duct::PropagateError(std::move(logicalSize).TakeError(),
                                        "NativeChromeLab logical size");
        }
        const auto [width, height] = logicalSize.Unwrap();
        if (width == 0 || height == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "NativeChromeLab requires a non-zero window size",
                                     duct::ErrorSubsystem::Editor);
        }
        const auto& tokens = chromeController.LayoutTokens();
        auto strip = editor_widgets::DuctWindowChromeButtonStrip(
            editor_widgets::DuctWindowChromeButtonStripDesc{.logicalWidth = width,
                                                            .titleBarHeight = tokens.titleBarHeight,
                                                            .buttonWidth = tokens.buttonWidth});
        if (strip.IsErr()) {
            return duct::PropagateError(std::move(strip).TakeError(),
                                        "NativeChromeLab chrome strip");
        }
        auto provider = chromeController.BuildHitTestProvider(width, strip.Unwrap());
        if (provider.IsErr()) {
            return duct::PropagateError(std::move(provider).TakeError(),
                                        "NativeChromeLab chrome hit test");
        }
        return chromeController.SubmitHitTestProvider(window, std::move(provider).Unwrap());
    }

    void DrawCloseGuard(app::EngineContext& engine) {
        if (!closePending) {
            return;
        }

        ImGui::OpenPopup("Dirty Close Guard");
        if (ImGui::BeginPopupModal("Dirty Close Guard", nullptr,
                                   ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("The lab window has unsaved mock changes.");
            ImGui::TextUnformatted("Choose how the real close route should proceed.");

            if (ImGui::Button("Save and Close")) {
                dirty = false;
                closePending = false;
                if (engine.applicationControl != nullptr) {
                    engine.applicationControl->RequestQuit();
                }
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Discard and Close")) {
                dirty = false;
                closePending = false;
                if (engine.applicationControl != nullptr) {
                    engine.applicationControl->RequestQuit();
                }
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) {
                closePending = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }

    void Draw(app::EngineContext& engine) {
        ImGui::SetNextWindowPos(ImVec2{36.0F, 56.0F}, ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2{620.0F, 640.0F}, ImGuiCond_FirstUseEver);
        if (!ImGui::Begin("Native Chrome Lab")) {
            ImGui::End();
            return;
        }

        ImGui::SeparatorText("Runtime");
        ImGui::Text("mode: %.*s", static_cast<int>(ToString(options.mode).size()),
                    ToString(options.mode).data());
        ImGui::Text("controller initialized: %s", BoolText(chromeController.IsInitialized()));
        ImGui::Text("active chrome mode: %s",
                    chromeController.ChromeMode() == platform::WindowChromeMode::CustomEditorChrome
                        ? "custom"
                        : "native");
        ImGui::Text("custom frame submitted: %s", BoolText(customFrameSubmitted));
        ImGui::Text("dirty close guard: %s", dirty ? "dirty" : "clean");
        ImGui::Text("DPI scale: %.2f", dpiScale);
        if (options.dpiWarning) {
            ImGui::TextWrapped(
                "DPI warning mode: move this window across displays and verify the lab reports "
                "scale changes without silently rebuilding the font atlas.");
        }
        if (!diagnostic.empty()) {
            ImGui::TextWrapped("diagnostic: %s", diagnostic.c_str());
        }

        ImGui::SeparatorText("Window Commands");
        if (ImGui::Button("Minimize")) {
            if (auto result = chromeController.Minimize(*engine.window); result.IsErr()) {
                diagnostic = "Minimize: " + std::string(result.GetError().Message());
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Maximize / Restore")) {
            if (auto result = chromeController.MaximizeOrRestore(*engine.window); result.IsErr()) {
                diagnostic = "Maximize / Restore: " + std::string(result.GetError().Message());
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Request Close")) {
            if (auto result = chromeController.RequestClose(*engine.window); result.IsErr()) {
                diagnostic = "Request Close: " + std::string(result.GetError().Message());
            }
        }
        if (ImGui::Button(dirty ? "Mark Clean" : "Mark Dirty")) {
            dirty = !dirty;
        }

        DrawCapabilities(capabilities);

        ImGui::SeparatorText("Manual Checklist");
        const char* checklistLabels[] = {
            "native window object is real",
            "EditorChromeController initialized",
            "NativeDecorated mode runs",
            "CustomEditorChrome mode runs",
            "caption drag works in custom mode",
            "edge/corner resize works in custom mode",
            "minimize/maximize/restore buttons dispatch",
            "close request enters dirty guard when dirty",
            "DPI scale read is visible",
        };
        for (std::size_t i = 0; i < checklist.size(); ++i) {
            ImGui::Checkbox(checklistLabels[i], &checklist[i]);
        }

        ImGui::End();
        DrawCloseGuard(engine);
    }
};

auto ToWindowChromeMode(NativeChromeLabMode mode) noexcept -> platform::WindowChromeMode {
    switch (mode) {
    case NativeChromeLabMode::Native:
        return platform::WindowChromeMode::NativeDecorated;
    case NativeChromeLabMode::Custom:
        return platform::WindowChromeMode::CustomEditorChrome;
    }
    return platform::WindowChromeMode::NativeDecorated;
}

auto ToString(NativeChromeLabMode mode) noexcept -> std::string_view {
    switch (mode) {
    case NativeChromeLabMode::Native:
        return "native";
    case NativeChromeLabMode::Custom:
        return "custom";
    }
    return "unknown";
}

NativeChromeLabRenderPath::NativeChromeLabRenderPath() noexcept = default;
NativeChromeLabRenderPath::~NativeChromeLabRenderPath() = default;

auto NativeChromeLabRenderPath::Create(app::EngineContext& context, const std::string& shaderDir,
                                       const NativeChromeLabOptions& options)
    -> Result<std::unique_ptr<NativeChromeLabRenderPath>> {
    auto validateResult = ValidateContext(context);
    if (validateResult.IsErr()) {
        return Result<std::unique_ptr<NativeChromeLabRenderPath>>::Err(
            std::move(validateResult).TakeError());
    }

    auto path = std::make_unique<NativeChromeLabRenderPath>();
    path->impl_ = std::make_unique<Impl>();
    path->impl_->shaderDir = shaderDir;
    path->impl_->options = options;
    path->impl_->dirty = options.startDirty;
    return Result<std::unique_ptr<NativeChromeLabRenderPath>>::Ok(std::move(path));
}

auto NativeChromeLabRenderPath::Name() const noexcept -> std::string_view {
    return "native_chrome_lab";
}

auto NativeChromeLabRenderPath::Tick(app::EngineContext& engine) -> Result<void> {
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
        return Result<void>::Err(std::move(beginResult).TakeError());
    }
    ImGuiFrameScope frame{impl_->imgui, *engine.window, beginResult.Unwrap()};

    impl_->diagnostic.clear();
    impl_->customFrameSubmitted = false;
    if (auto diagnostics = impl_->RefreshWindowDiagnostics(*engine.window); diagnostics.IsErr()) {
        impl_->diagnostic = std::string(diagnostics.GetError().Message());
    }
    if (impl_->options.mode == NativeChromeLabMode::Custom) {
        auto submitResult = impl_->SubmitCustomChromeHitTest(*engine.window);
        if (submitResult.IsErr()) {
            impl_->diagnostic =
                "Submit custom chrome frame: " + std::string(submitResult.GetError().Message());
        } else {
            impl_->customFrameSubmitted = true;
        }
    }

    impl_->Draw(engine);

    auto endResult = frame.End();
    if (endResult.IsErr()) {
        return Result<void>::Err(std::move(endResult).TakeError());
    }
    impl_->uiFinalizedFrame = endResult.Unwrap();
    return Result<void>::Ok();
}

auto NativeChromeLabRenderPath::BuildFrameGraph(app::RenderPathFrameContext& context)
    -> Result<void> {
    auto& builder = context.frameGraph.GetBuilder();
    if (context.engine.rhiDevice == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "NativeChromeLab requires an RHI device",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!context.renderFrameResource.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "NativeChromeLab requires a render frame resource context",
                                 duct::ErrorSubsystem::Editor);
    }
    if (context.renderFrameResource->framesInFlight != kFramesInFlight) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "NativeChromeLab render frame resource framesInFlight does not match ImGui backend",
            duct::ErrorSubsystem::Editor);
    }
    auto swapchainResult = context.engine.rhiDevice->GetSwapchain();
    if (swapchainResult.IsErr()) {
        return duct::PropagateError(std::move(swapchainResult).TakeError(),
                                    "NativeChromeLab swapchain declaration failed");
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
    const std::uint64_t renderFrameSerial = context.renderFrameResource->frameSerial;
    if (!impl_->uiFinalizedFrame.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "NativeChromeLab requires a finalized ImGui frame",
                                 duct::ErrorSubsystem::Editor);
    }
    const auto finalizedFrame = *impl_->uiFinalizedFrame;

    auto passResult = builder.BeginPass(
        "native_chrome_lab_swapchain", frame_graph::PassType::Graphics,
        [this, renderFrameSlot, renderFrameSerial,
         finalizedFrame](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto swapchainResult = ctx.device.GetSwapchain();
            if (swapchainResult.IsErr()) {
                return duct::PropagateError(std::move(swapchainResult).TakeError(),
                                            "NativeChromeLab swapchain pass");
            }
            const auto& swapchain = swapchainResult.Unwrap().get();

            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind =
                rhi::RenderingAttachmentTargetKind::Swapchain;
            renderingInfo.colorAttachment.format = swapchain.GetFormat();
            renderingInfo.colorAttachment.clearColor = {0.015F, 0.017F, 0.020F, 1.0F};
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

            auto renderResult = impl_->imgui.Render(ctx.commandList, renderFrameSlot,
                                                    finalizedFrame, renderFrameSerial);
            if (renderResult.IsErr()) {
                (void)ctx.commandList.EndRendering();
                impl_->uiFinalizedFrame.reset();
                return renderResult;
            }
            auto endRendering = ctx.commandList.EndRendering();
            impl_->uiFinalizedFrame.reset();
            return endRendering;
        });
    if (passResult.IsErr()) {
        return passResult;
    }
    return builder.SetColorAttachment(backbuffer, rhi::LoadOp::Clear, rhi::StoreOp::Store);
}

void NativeChromeLabRenderPath::OnFramebufferResized(app::EngineContext&, std::uint32_t,
                                                     std::uint32_t) {}

void NativeChromeLabRenderPath::Shutdown(app::RenderPathShutdownContext) {
    if (impl_->imguiInitialized) {
        impl_->imgui.Shutdown();
        impl_->imguiInitialized = false;
    }
    impl_->uiFinalizedFrame.reset();
    DUCT_LOG_INFO(kLogCategory, "Native Chrome Lab render path shut down");
}

auto NativeChromeLabRenderPath::HandleEvent(app::EngineContext&, const platform::Event& event)
    -> Result<app::EventRouteResult> {
    using ET = platform::EventType;
    using ER = app::EventRouteResult;

    if (!impl_->imguiInitialized) {
        return Result<ER>::Ok(ER::PassThrough);
    }

    auto processResult = impl_->imgui.ProcessEvent(event);
    if (processResult.IsErr()) {
        return Result<ER>::Err(std::move(processResult).TakeError());
    }

    switch (event.type) {
    case ET::Quit:
    case ET::WindowClose:
    case ET::WindowFramebufferResize:
        return Result<ER>::Ok(ER::PassThrough);
    default:
        break;
    }

    auto captureState = impl_->imgui.InputCaptureState();
    if (captureState.IsErr()) {
        return Result<ER>::Err(std::move(captureState).TakeError());
    }
    if (captureState.Unwrap().wantCaptureMouse || captureState.Unwrap().wantCaptureKeyboard) {
        return Result<ER>::Ok(ER::Consumed);
    }
    return Result<ER>::Ok(ER::PassThrough);
}

auto NativeChromeLabRenderPath::OnCloseRequested(app::EngineContext&)
    -> Result<app::CloseDecision> {
    if (!impl_->dirty) {
        return Result<app::CloseDecision>::Ok(app::CloseDecision::Proceed);
    }
    impl_->closePending = true;
    return Result<app::CloseDecision>::Ok(app::CloseDecision::Defer);
}

} // namespace duct::native_chrome_lab
