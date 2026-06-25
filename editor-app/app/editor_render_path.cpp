#include "editor_render_path.h"

#include "editor_host.h"
#include "editor_imgui_frame_scope.h"

#include "engine/application/engine_context.h"
#include "engine/application/scene_preview_render_path.h"
#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/platform/window.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/editor_texture_id.h"
#include "engine/ui/imgui_backend/imgui_backend.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"

#include <imgui.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {
constexpr log::Category kLogCategory{"EditorRenderPath"};

[[nodiscard]] auto ValidateEditorRenderContext(const app::EngineContext& context) -> Result<void> {
    if (!context.window) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing Window");
    }
    auto renderDeviceResult = app::ValidateRenderDeviceContext(context);
    if (renderDeviceResult.IsErr()) {
        return renderDeviceResult;
    }
    if (!context.vfs || !context.assetRegistry || !context.resourceRegistry) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EngineContext is missing resource services");
    }
    if (!context.world || !context.sceneWorld || !context.computeWorldTransforms) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing scene services");
    }
    if (!context.jobSystem) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing JobSystem");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveFontAsset(io::VFS& vfs, std::string_view virtualPath)
    -> Result<std::filesystem::path> {
    auto resolved = vfs.Resolve(virtualPath);
    if (resolved.IsErr()) {
        return Result<std::filesystem::path>::Err(resolved.GetError(),
                                                  "EditorRenderPath font asset: " +
                                                      std::string(resolved.GetMessage()));
    }
    return Result<std::filesystem::path>::Ok(resolved.Unwrap());
}

[[nodiscard]] auto BuildGraphiteFontAssets(io::VFS& vfs, float dpiScale)
    -> Result<std::vector<imgui_backend::ImGuiFontAssetDesc>> {
    if (dpiScale <= 0.0F) {
        return Result<std::vector<imgui_backend::ImGuiFontAssetDesc>>::Err(
            ErrorCode::InvalidData, "EditorRenderPath font dpiScale must be positive");
    }

    auto interRegular = ResolveFontAsset(vfs, "/engine/ui/fonts/Inter-Regular.ttf");
    if (interRegular.IsErr()) {
        return Result<std::vector<imgui_backend::ImGuiFontAssetDesc>>::Err(
            interRegular.GetError(), std::string(interRegular.GetMessage()));
    }
    auto interMedium = ResolveFontAsset(vfs, "/engine/ui/fonts/Inter-Medium.ttf");
    if (interMedium.IsErr()) {
        return Result<std::vector<imgui_backend::ImGuiFontAssetDesc>>::Err(
            interMedium.GetError(), std::string(interMedium.GetMessage()));
    }
    auto interSemiBold = ResolveFontAsset(vfs, "/engine/ui/fonts/Inter-SemiBold.ttf");
    if (interSemiBold.IsErr()) {
        return Result<std::vector<imgui_backend::ImGuiFontAssetDesc>>::Err(
            interSemiBold.GetError(), std::string(interSemiBold.GetMessage()));
    }
    auto jetBrainsMono = ResolveFontAsset(vfs, "/engine/ui/fonts/JetBrainsMono-Regular.ttf");
    if (jetBrainsMono.IsErr()) {
        return Result<std::vector<imgui_backend::ImGuiFontAssetDesc>>::Err(
            jetBrainsMono.GetError(), std::string(jetBrainsMono.GetMessage()));
    }

    std::vector<imgui_backend::ImGuiFontAssetDesc> fonts;
    fonts.reserve(5);
    fonts.push_back(imgui_backend::ImGuiFontAssetDesc{
        .family = "Inter",
        .style = "SemiBold",
        .path = interSemiBold.Unwrap(),
        .sizePx = 18.0F * dpiScale,
    });
    fonts.push_back(imgui_backend::ImGuiFontAssetDesc{
        .family = "Inter",
        .style = "Medium",
        .path = interMedium.Unwrap(),
        .sizePx = 15.0F * dpiScale,
    });
    fonts.push_back(imgui_backend::ImGuiFontAssetDesc{
        .family = "Inter",
        .style = "Regular",
        .path = interRegular.Unwrap(),
        .sizePx = 14.0F * dpiScale,
    });
    fonts.push_back(imgui_backend::ImGuiFontAssetDesc{
        .family = "Inter",
        .style = "Regular",
        .path = interRegular.Unwrap(),
        .sizePx = 12.0F * dpiScale,
    });
    fonts.push_back(imgui_backend::ImGuiFontAssetDesc{
        .family = "JetBrains Mono",
        .style = "Regular",
        .path = jetBrainsMono.Unwrap(),
        .sizePx = 13.0F * dpiScale,
    });
    return Result<std::vector<imgui_backend::ImGuiFontAssetDesc>>::Ok(std::move(fonts));
}

class EditorHostFrameScope {
  public:
    EditorHostFrameScope(EditorHost& host, app::EngineContext& engine) noexcept
        : host_(host), engine_(engine) {}

    EditorHostFrameScope(const EditorHostFrameScope&) = delete;
    auto operator=(const EditorHostFrameScope&) -> EditorHostFrameScope& = delete;

    ~EditorHostFrameScope() {
        if (!active_) {
            return;
        }
        auto endResult = host_.EndEditorFrame(engine_);
        if (endResult.IsErr()) {
            const std::string message{endResult.GetMessage()};
            DUCT_LOG_WARN(kLogCategory, "EditorHost frame auto-close failed after early return: %s",
                          message.c_str());
        }
    }

    [[nodiscard]] auto End() -> Result<void> {
        active_ = false;
        return host_.EndEditorFrame(engine_);
    }

  private:
    EditorHost& host_;
    app::EngineContext& engine_;
    bool active_ = true;
};

} // namespace

// ── Impl ────────────────────────────────────────────────────────────────────

struct EditorRenderPath::Impl {
    std::string shaderDir;

    std::unique_ptr<app::ScenePreviewRenderPath> scene;
    std::unique_ptr<imgui_backend::ImGuiBackend> imgui;

    bool imguiInitialized = false;
    float fontDpiScale = 1.0F;
    std::chrono::steady_clock::time_point lastTime{};
    bool haveLastTime = false;

    // E3 — Viewport panel: the offscreen ViewportColor (tonemapped LDR) is
    // registered with the ImGui backend as a stable UiTextureId and drawn via
    // ImGui::Image. The panel's content size drives the offscreen render
    // resolution through ScenePreviewRenderPath::SetViewportRenderSize.
    rhi::SamplerHandle viewportSampler{};
    imgui_backend::UiTextureId viewportTextureId{};
    bool viewportTextureRegistered = false;
    imgui_backend::ImGuiIconAtlasInfo iconAtlasInfo{};

    std::unique_ptr<EditorHost> host;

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
            return Result<void>::Err(frameCtxResult.GetError(),
                                     "EditorRenderPath ImGui init: " +
                                         std::string(frameCtxResult.GetMessage()));
        }
        const auto frameCtx = frameCtxResult.Unwrap();

        auto swapchainResult = engine.rhiDevice->GetSwapchain();
        if (swapchainResult.IsErr()) {
            return Result<void>::Err(swapchainResult.GetError(),
                                     "EditorRenderPath ImGui init: " +
                                         std::string(swapchainResult.GetMessage()));
        }
        const auto& swapchain = swapchainResult.Unwrap().get();

        auto dpiScale = engine.window->GetDisplayScale();
        if (dpiScale.IsErr()) {
            return Result<void>::Err(dpiScale.GetError(), "EditorRenderPath dpi scale: " +
                                                              std::string(dpiScale.GetMessage()));
        }
        auto fontAssets = BuildGraphiteFontAssets(*engine.vfs, dpiScale.Unwrap());
        if (fontAssets.IsErr()) {
            return Result<void>::Err(fontAssets.GetError(), std::string(fontAssets.GetMessage()));
        }

        imgui_backend::ImGuiBackendDesc desc;
        desc.device = engine.rhiDevice;
        desc.shaderDir = shaderDir;
        auto iconPath = engine.vfs->Resolve(ui_runtime::kGeneratedEditorIconAtlasVirtualPath);
        if (iconPath.IsErr()) {
            return Result<void>::Err(iconPath.GetError(), "EditorRenderPath icon atlas: " +
                                                              std::string(iconPath.GetMessage()));
        }
        desc.iconAtlasPath = iconPath.Unwrap().string();
        desc.fontAssets = std::move(fontAssets).Unwrap();
        desc.colorFormat = swapchain.GetFormat();
        desc.framesInFlight = frameCtx.framesInFlight;

        auto initResult = imgui->Initialize(desc);
        if (initResult.IsErr()) {
            return initResult;
        }
        auto iconInfoResult = imgui->GetIconAtlasInfo();
        if (iconInfoResult.IsErr()) {
            imgui->Shutdown();
            return Result<void>::Err(iconInfoResult.GetError(),
                                     "EditorRenderPath icon atlas info: " +
                                         std::string(iconInfoResult.GetMessage()));
        }
        iconAtlasInfo = iconInfoResult.Unwrap();

        // Create the sampler used to display the ViewportColor texture. Linear
        // filtering with clamp-to-edge is the standard choice for a fullscreen
        // blit of an offscreen color target into an ImGui::Image.
        rhi::SamplerDesc samplerDesc;
        samplerDesc.minFilter = rhi::FilterMode::Linear;
        samplerDesc.magFilter = rhi::FilterMode::Linear;
        samplerDesc.mipFilter = rhi::FilterMode::Nearest;
        samplerDesc.addressU = rhi::AddressMode::ClampToEdge;
        samplerDesc.addressV = rhi::AddressMode::ClampToEdge;
        samplerDesc.addressW = rhi::AddressMode::ClampToEdge;
        samplerDesc.debugName = "editor_viewport_sampler";
        auto samplerResult = engine.rhiDevice->CreateSampler(samplerDesc);
        if (samplerResult.IsErr()) {
            imgui->Shutdown();
            return Result<void>::Err(samplerResult.GetError(),
                                     "EditorRenderPath viewport sampler: " +
                                         std::string(samplerResult.GetMessage()));
        }
        viewportSampler = samplerResult.Unwrap();
        imguiInitialized = true;
        fontDpiScale = dpiScale.Unwrap();

        DUCT_LOG_INFO(kLogCategory, "Editor ImGui backend initialized (%u frames in flight)",
                      frameCtx.framesInFlight);

        return Result<void>::Ok();
    }

    // Register the ViewportColor texture as a stable UiTextureId the first time it
    // becomes valid (after the scene path's first Tick has created it). The id is
    // stable across resizes; the descriptor is refreshed per frame slot in
    // BuildFrameGraph via UpdateTexture, which is in-flight safe.
    [[nodiscard]] auto EnsureViewportTextureRegistered() -> Result<void> {
        if (viewportTextureRegistered) {
            return Result<void>::Ok();
        }
        const rhi::TextureHandle viewportColor = scene->GetViewportColor();
        if (!viewportColor.IsValid()) {
            // Not yet created (no frame rendered). Not an error — try next frame.
            return Result<void>::Ok();
        }
        auto idResult = imgui->RegisterTexture(viewportColor, viewportSampler);
        if (idResult.IsErr()) {
            return Result<void>::Err(idResult.GetError(),
                                     "EditorRenderPath viewport texture register: " +
                                         std::string(idResult.GetMessage()));
        }
        viewportTextureId = idResult.Unwrap();
        viewportTextureRegistered = true;
        return Result<void>::Ok();
    }
};

// ── Lifecycle ────────────────────────────────────────────────────────────────

EditorRenderPath::EditorRenderPath() noexcept = default;
EditorRenderPath::~EditorRenderPath() = default;

// ── Factory ──────────────────────────────────────────────────────────────────

auto EditorRenderPath::Create(app::EngineContext& context, const std::string& shaderDir)
    -> Result<std::unique_ptr<EditorRenderPath>> {
    auto validateResult = ValidateEditorRenderContext(context);
    if (validateResult.IsErr()) {
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            validateResult.GetError(), std::string(validateResult.GetMessage()));
    }

    app::ScenePreviewCreateOptions sceneOptions;
    sceneOptions.output = app::SceneViewportOutput::ViewportTexture;
    sceneOptions.bootstrapSampleScene = false;
    sceneOptions.cameraSource = app::ScenePreviewCameraSource::ExternalSceneCameraView;
    auto sceneResult = app::ScenePreviewRenderPath::Create(context, shaderDir, sceneOptions);
    if (sceneResult.IsErr()) {
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            sceneResult.GetError(),
            "EditorRenderPath scene: " + std::string(sceneResult.GetMessage()));
    }

    auto path = std::make_unique<EditorRenderPath>();
    path->impl_ = std::make_unique<Impl>();
    path->impl_->shaderDir = shaderDir;
    path->impl_->scene = std::move(sceneResult).Unwrap();
    path->impl_->imgui = std::make_unique<imgui_backend::ImGuiBackend>();
    path->impl_->host = std::make_unique<EditorHost>();

    auto hostResult = path->impl_->host->Initialize(context, EditorHostDesc{});
    if (hostResult.IsErr()) {
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            hostResult.GetError(),
            "EditorRenderPath host: " + std::string(hostResult.GetMessage()));
    }

    DUCT_LOG_INFO(kLogCategory, "Editor render path created");
    return Result<std::unique_ptr<EditorRenderPath>>::Ok(std::move(path));
}

// ── IRenderPath interface ────────────────────────────────────────────────────

auto EditorRenderPath::Name() const noexcept -> std::string_view {
    return "editor";
}

auto EditorRenderPath::Tick(app::EngineContext& engine) -> Result<void> {
    if (engine.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorRenderPath Tick: scene missing");
    }

    // 1. Lazily initialise ImGui (requires a live frame for framesInFlight).
    //    Uses the per-frame EngineContext — never a cached pointer (the Create()
    //    context is a local that no longer exists by the first frame).
    auto initResult = impl_->EnsureImGuiInitialized(engine);
    if (initResult.IsErr()) {
        return initResult;
    }

    // Load editor-owned dock layout after the ImGui backend has created the
    // context and before the first frame creates shell/panel windows.
    auto layoutResult = impl_->host->LoadLayoutIfNeeded();
    if (layoutResult.IsErr()) {
        return layoutResult;
    }

    // Compute deltaSeconds once with a steady clock. Used for both the fly-camera
    // movement integration (EditorHost) and the ImGui frame (requires > 0).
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

    // 2. Begin the ImGui frame before EditorHost consumes capture state or input.
    auto beginResult = impl_->imgui->BeginFrame(*engine.window, dt);
    if (beginResult.IsErr()) {
        return beginResult;
    }
    EditorImGuiFrameScope imguiFrame{*impl_->imgui, *engine.window, kLogCategory,
                                     "EditorRenderPath"};

    impl_->host->SetInputCaptureState(EditorInputCaptureState{
        .imguiInitialized = impl_->imguiInitialized,
        .wantCaptureMouse = impl_->imgui->WantCaptureMouse(),
        .wantCaptureKeyboard = impl_->imgui->WantCaptureKeyboard(),
    });

    auto dpiScale = engine.window->GetDisplayScale();
    if (dpiScale.IsErr()) {
        return Result<void>::Err(dpiScale.GetError(), "EditorRenderPath dpi scale: " +
                                                          std::string(dpiScale.GetMessage()));
    }
    if (std::abs(dpiScale.Unwrap() - impl_->fontDpiScale) > 0.01F) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorRenderPath dpi scale changed after ImGui font atlas initialization");
    }

    EditorFrameDesc frameDesc;
    frameDesc.scenePreview = impl_->scene.get();
    frameDesc.fontResolver = &impl_->imgui->GetFontResolver();
    frameDesc.iconAtlas = ui_runtime::UiIconAtlasDesc{
        .textureId = impl_->iconAtlasInfo.textureId.Pack(),
        .width = impl_->iconAtlasInfo.width,
        .height = impl_->iconAtlasInfo.height,
    };
    frameDesc.iconManifest = ui_runtime::GeneratedEditorIconManifest();
    frameDesc.input = engine.input; // game-loop owned per-frame snapshot
    frameDesc.deltaSeconds = dt;
    frameDesc.dpiScale = impl_->fontDpiScale;
    auto hostBegin = impl_->host->BeginEditorFrame(engine, frameDesc);
    if (hostBegin.IsErr()) {
        return hostBegin;
    }
    EditorHostFrameScope hostFrame{*impl_->host, engine};

    // 3. Tick the inner scene path after EditorHost submits the editor camera
    // view, so the preview path never invents a hidden default camera.
    auto sceneResult = impl_->scene->Tick(engine);
    if (sceneResult.IsErr()) {
        return sceneResult;
    }

    // 4. Register the ViewportColor texture once it exists (after the scene's
    //    first Tick created it).
    auto regResult = impl_->EnsureViewportTextureRegistered();
    if (regResult.IsErr()) {
        return regResult;
    }

    // 5. Build editor UI through EditorHost. The render path only converts the
    // backend texture id at the app/backend boundary.
    EditorDrawContext drawContext;
    drawContext.scenePreview = impl_->scene.get();
    if (impl_->viewportTextureRegistered) {
        drawContext.viewportTexture =
            editor_framework::EditorTextureId{impl_->viewportTextureId.Pack()};
        drawContext.viewportTextureAvailable = true;
    }
    auto drawResult = impl_->host->Draw(engine, drawContext);
    if (drawResult.IsErr()) {
        return drawResult;
    }

    auto hostEnd = hostFrame.End();
    if (hostEnd.IsErr()) {
        return hostEnd;
    }

    // 6. End the ImGui frame (calls ImGui::Render internally).
    auto endResult = imguiFrame.End();
    if (endResult.IsErr()) {
        return endResult;
    }

    return Result<void>::Ok();
}

auto EditorRenderPath::BuildFrameGraph(app::RenderPathFrameContext& context) -> Result<void> {
    // Let the inner scene path add its two passes first:
    //   pass 1 — scene geometry  → SceneColor HDR
    //   pass 2 — tonemap         → ViewportColor LDR (finalState ShaderRead)
    auto sceneResult = impl_->scene->BuildFrameGraph(context);
    if (sceneResult.IsErr()) {
        return sceneResult;
    }
    const auto viewportColorResource = impl_->scene->GetViewportColorFrameGraphResource();
    if (viewportColorResource == frame_graph::kInvalidResourceHandle) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorRenderPath: scene viewport frame graph resource missing");
    }
    auto& builder = context.frameGraph.GetBuilder();
    const auto backbuffer = builder.ImportBackbuffer("swapchain");

    // Add pass 3 — clear the swapchain and record ImGui draw data into it.
    // frameSlot is queried inside the execute callback because that is the
    // correct time (the callback runs in the same frame as the BeginFrame that
    // advanced the slot, but after the graph has been built).
    auto passResult = builder.BeginPass(
        "editor_swapchain", frame_graph::PassType::Graphics,
        [this](frame_graph::ExecuteContext& ctx) -> Result<void> {
            // Query swapchain dimensions and format.
            auto swapchainResult = ctx.device.GetSwapchain();
            if (swapchainResult.IsErr()) {
                return Result<void>::Err(swapchainResult.GetError(),
                                         "Editor swapchain pass: " +
                                             std::string(swapchainResult.GetMessage()));
            }
            const auto& swapchain = swapchainResult.Unwrap().get();

            // Query the current frame slot for per-slot descriptor indexing.
            auto frameCtxResult = ctx.device.GetFrameResourceContext();
            if (frameCtxResult.IsErr()) {
                return Result<void>::Err(frameCtxResult.GetError(),
                                         "Editor swapchain pass: " +
                                             std::string(frameCtxResult.GetMessage()));
            }
            const std::uint32_t frameSlot = frameCtxResult.Unwrap().frameSlot;

            // Refresh the Viewport texture's descriptor for this frame slot. The
            // ViewportColor handle may have been recreated this frame (panel
            // resize), so point the stable UiTextureId at the current handle.
            // UpdateTexture only writes the current (safe) slot and lazily
            // refreshes the others, so an in-flight command list is never
            // disturbed. Skipped until the texture has been registered.
            if (impl_->viewportTextureRegistered) {
                auto updateResult = impl_->imgui->UpdateTexture(impl_->viewportTextureId,
                                                                impl_->scene->GetViewportColor(),
                                                                impl_->viewportSampler, frameSlot);
                if (updateResult.IsErr()) {
                    return Result<void>::Err(updateResult.GetError(),
                                             "Editor viewport texture update: " +
                                                 std::string(updateResult.GetMessage()));
                }
            }

            // Build a swapchain RenderingInfo: clear to black, finalState Present.
            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind =
                rhi::RenderingAttachmentTargetKind::Swapchain;
            renderingInfo.colorAttachment.format = swapchain.GetFormat();
            renderingInfo.colorAttachment.clearColor = {0.0F, 0.0F, 0.0F, 1.0F};
            renderingInfo.colorAttachment.loadOp = rhi::LoadOp::Clear;
            renderingInfo.colorAttachment.storeOp = rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState = rhi::ResourceState::Present;
            renderingInfo.renderWidth = swapchain.GetWidth();
            renderingInfo.renderHeight = swapchain.GetHeight();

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
        });
    if (passResult.IsErr()) {
        return passResult;
    }

    auto viewportRead = builder.Read(viewportColorResource, rhi::ResourceState::ShaderRead);
    if (viewportRead.IsErr()) {
        return viewportRead;
    }
    return builder.SetColorAttachment(backbuffer, rhi::LoadOp::Clear, rhi::StoreOp::Store);
}

void EditorRenderPath::OnFramebufferResized(app::EngineContext& engine, std::uint32_t width,
                                            std::uint32_t height) {
    impl_->scene->OnFramebufferResized(engine, width, height);
    // ImGui display size is updated automatically inside BeginFrame() via window
    // metrics queried from the platform::Window, so nothing else is needed here.
}

void EditorRenderPath::Shutdown(app::EngineContext& engine) {
    // Tear down in reverse construction order.
    if (impl_->host) {
        impl_->host->Shutdown(engine);
    }
    if (impl_->imgui && impl_->imguiInitialized) {
        impl_->imgui->Shutdown();
    }
    if (engine.rhiDevice != nullptr && impl_->viewportSampler.IsValid()) {
        engine.rhiDevice->DestroySampler(impl_->viewportSampler);
        impl_->viewportSampler.Reset();
    }
    if (impl_->scene) {
        impl_->scene->Shutdown(engine);
    }
    impl_->imgui.reset();
    impl_->host.reset();
    impl_->scene.reset();
    impl_->imguiInitialized = false;
    impl_->fontDpiScale = 1.0F;

    DUCT_LOG_INFO(kLogCategory, "Editor render path destroyed");
}

auto EditorRenderPath::HandleEvent(app::EngineContext& engine, const platform::Event& event)
    -> Result<app::EventRouteResult> {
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

    impl_->host->SetInputCaptureState(EditorInputCaptureState{
        .imguiInitialized = impl_->imguiInitialized,
        .wantCaptureMouse = impl_->imgui->WantCaptureMouse(),
        .wantCaptureKeyboard = impl_->imgui->WantCaptureKeyboard(),
    });
    return impl_->host->HandleEvent(engine, event);
}

} // namespace duct::editor
