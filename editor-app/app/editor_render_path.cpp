#include "editor_render_path.h"

#include "editor_project_paths.h"
#include "editor_scene_binding.h"
#include "editor_viewport_camera.h"

#include "engine/application/engine_context.h"
#include "engine/application/scene_preview_render_path.h"
#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_framework/viewport_panel.h"
#include "engine/ui/editor_panels/hierarchy_panel.h"
#include "engine/ui/editor_panels/inspector_panel.h"
#include "engine/ui/editor_panels/property_writeback.h"
#include "engine/ui/imgui_backend/imgui_backend.h"

#include <imgui.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace duct::editor {

namespace {
constexpr log::Category kLogCategory{"EditorRenderPath"};

// Event::KeyData::mods currently carries SDL3 SDL_KMOD_* bits through the
// platform layer. Keep the constants named here until platform grows a first-
// class modifier enum; shortcuts must not depend on unnamed bit literals.
enum : std::uint16_t {
    kSdlKmodLCtrl = 0x0040,
    kSdlKmodRCtrl = 0x0080,
};

[[nodiscard]] auto HasCtrlModifier(std::uint16_t mods) noexcept -> bool {
    return (mods & (kSdlKmodLCtrl | kSdlKmodRCtrl)) != 0;
}

[[nodiscard]] auto IsUndoShortcut(const platform::Event& event) noexcept -> bool {
    return event.type == platform::EventType::KeyDown &&
           static_cast<platform::KeyCode>(event.data.key.key) == platform::KeyCode::Z &&
           HasCtrlModifier(event.data.key.mods);
}

[[nodiscard]] auto IsRedoShortcut(const platform::Event& event) noexcept -> bool {
    return event.type == platform::EventType::KeyDown &&
           static_cast<platform::KeyCode>(event.data.key.key) == platform::KeyCode::Y &&
           HasCtrlModifier(event.data.key.mods);
}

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
        auto endResult = imgui_.EndFrame(window_);
        if (endResult.IsErr()) {
            const std::string message{endResult.GetMessage()};
            DUCT_LOG_WARN(kLogCategory,
                          "Editor ImGui frame auto-close failed after early return: %s",
                          message.c_str());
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

// ── Impl ────────────────────────────────────────────────────────────────────

struct EditorRenderPath::Impl {
    std::string shaderDir;

    std::unique_ptr<app::ScenePreviewRenderPath> scene;
    std::unique_ptr<imgui_backend::ImGuiBackend> imgui;

    bool imguiInitialized = false;
    std::chrono::steady_clock::time_point lastTime{};
    bool haveLastTime = false;

    // E3 — Viewport panel: the offscreen ViewportColor (tonemapped LDR) is
    // registered with the ImGui backend as a stable UiTextureId and drawn via
    // ImGui::Image. The panel's content size drives the offscreen render
    // resolution through ScenePreviewRenderPath::SetViewportRenderSize.
    editor_framework::ViewportPanel viewportPanel{};
    rhi::SamplerHandle viewportSampler{};
    imgui_backend::UiTextureId viewportTextureId{};
    bool viewportTextureRegistered = false;

    // E4/B — Hierarchy + writeable Inspector. The reflection context owns the
    // TypeRegistry plus read-only/mutable component registries and is built once
    // at Create().
    std::optional<editor_framework::EditorReflectionContext> reflection;
    HierarchyPanel hierarchyPanel{};
    InspectorPanel inspectorPanel{};
    editor_framework::EditContext editContext{};

    // Batch B scene persistence state. Save behavior lives on EditorRenderPath
    // because it needs the per-frame EngineContext's sceneWorld pointer.
    std::optional<scene::SceneSerializer> sceneSerializer;
    EditorSceneBinding binding;
    EditorViewportCameraState viewportCamera;
    std::optional<EditorViewportSize> lastValidCameraSize;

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

        imgui_backend::ImGuiBackendDesc desc;
        desc.device = engine.rhiDevice;
        desc.shaderDir = shaderDir;
        desc.colorFormat = swapchain.GetFormat();
        desc.framesInFlight = frameCtx.framesInFlight;

        auto initResult = imgui->Initialize(desc);
        if (initResult.IsErr()) {
            return initResult;
        }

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

    [[nodiscard]] auto SubmitSceneCameraView() -> Result<void> {
        if (!lastValidCameraSize.has_value()) {
            // The first real panel size is only known after ImGui has drawn the
            // viewport once. Before then, submit an explicit inactive view so
            // the preview path never invents a default aspect ratio.
            return scene->SetExternalCameraView(scene::SceneCameraView{});
        }

        auto view = BuildEditorSceneCameraView(viewportCamera, lastValidCameraSize->width,
                                               lastValidCameraSize->height);
        if (view.IsErr()) {
            return Result<void>::Err(view.GetError(), std::string(view.GetMessage()));
        }
        return scene->SetExternalCameraView(view.Unwrap());
    }

    [[nodiscard]] auto ApplyObservedViewportSize() -> Result<void> {
        const std::uint32_t panelW = viewportPanel.ContentWidth();
        const std::uint32_t panelH = viewportPanel.ContentHeight();
        if (panelW == 0 || panelH == 0) {
            return Result<void>::Ok();
        }

        lastValidCameraSize = EditorViewportSize{.width = panelW, .height = panelH};
        return scene->SetViewportRenderSize(panelW, panelH);
    }
};

auto EditorRenderPath::SaveSceneNow(app::EngineContext& engine) -> Result<void> {
    if (engine.sceneWorld == nullptr || !impl_->sceneSerializer.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SaveSceneNow: scene or serializer unavailable");
    }
    if (!CanSaveEditorScene(engine, impl_->binding)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SaveSceneNow: project scene save target unavailable");
    }

    auto scenePath = ResolveEditorDefaultSceneSavePath(engine);
    if (scenePath.IsErr()) {
        return Result<void>::Err(scenePath.GetError(), std::string(scenePath.GetMessage()));
    }

    auto bytes = impl_->sceneSerializer->Save(*engine.sceneWorld);
    if (bytes.IsErr()) {
        return Result<void>::Err(bytes.GetError(),
                                 "SaveSceneNow serialize: " + std::string(bytes.GetMessage()));
    }

    const auto& data = bytes.Unwrap();
    if (auto wrote = WriteBinaryFile(scenePath.Unwrap(), data); wrote.IsErr()) {
        return Result<void>::Err(wrote.GetError(),
                                 "SaveSceneNow: " + std::string(wrote.GetMessage()));
    }

    impl_->binding.requiresInitialSave = false;
    impl_->editContext.commandStack.MarkSavePoint();
    DUCT_LOG_INFO(kLogCategory, "Scene saved to %s (%zu bytes)",
                  scenePath.Unwrap().string().c_str(), data.size());
    return Result<void>::Ok();
}

auto EditorRenderPath::UndoSceneEdit(app::EngineContext& engine) -> Result<void> {
    if (engine.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "UndoSceneEdit: scene unavailable");
    }
    return impl_->editContext.commandStack.Undo(*engine.sceneWorld);
}

auto EditorRenderPath::RedoSceneEdit(app::EngineContext& engine) -> Result<void> {
    if (engine.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "RedoSceneEdit: scene unavailable");
    }
    return impl_->editContext.commandStack.Redo(*engine.sceneWorld);
}

void EditorRenderPath::DrawMainMenuBar(app::EngineContext& engine) {
    if (!ImGui::BeginMainMenuBar()) {
        return;
    }

    if (ImGui::BeginMenu("File")) {
        // Save remains project-default-scene only in v0; E2 binds edit commands
        // but does not add a project/file shortcut model for Ctrl+S.
        const bool sceneHasUnsavedChanges =
            impl_->binding.requiresInitialSave || impl_->editContext.commandStack.IsDirty();
        const bool canSave = sceneHasUnsavedChanges && CanSaveEditorScene(engine, impl_->binding);
        if (ImGui::MenuItem("Save", "Ctrl+S", false, canSave)) {
            if (auto saved = SaveSceneNow(engine); saved.IsErr()) {
                DUCT_LOG_ERROR(kLogCategory, "Save failed: %s",
                               std::string(saved.GetMessage()).c_str());
            }
        }
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Edit")) {
        if (ImGui::MenuItem("Undo", "Ctrl+Z", false, impl_->editContext.commandStack.CanUndo())) {
            if (auto undone = UndoSceneEdit(engine); undone.IsErr()) {
                DUCT_LOG_ERROR(kLogCategory, "Undo failed: %s",
                               std::string(undone.GetMessage()).c_str());
            }
        }
        if (ImGui::MenuItem("Redo", "Ctrl+Y", false, impl_->editContext.commandStack.CanRedo())) {
            if (auto redone = RedoSceneEdit(engine); redone.IsErr()) {
                DUCT_LOG_ERROR(kLogCategory, "Redo failed: %s",
                               std::string(redone.GetMessage()).c_str());
            }
        }
        ImGui::EndMenu();
    }

    ImGui::EndMainMenuBar();
}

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

    // Build the editor reflection context once (TypeRegistry + read-only and
    // mutable component registries, with Transform + CameraComponent registered).
    auto reflectionResult = editor_framework::EditorReflectionContext::Create();
    if (reflectionResult.IsErr()) {
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            reflectionResult.GetError(),
            "EditorRenderPath reflection: " + std::string(reflectionResult.GetMessage()));
    }
    path->impl_->reflection.emplace(std::move(reflectionResult).Unwrap());
    path->impl_->sceneSerializer.emplace(path->impl_->reflection->Types());

    auto openResult =
        OpenEditorStartupScene(context, *path->impl_->sceneSerializer, path->impl_->binding);
    if (openResult.IsErr()) {
        return Result<std::unique_ptr<EditorRenderPath>>::Err(
            openResult.GetError(),
            "EditorRenderPath open scene: " + std::string(openResult.GetMessage()));
    }
    path->impl_->editContext.sceneWorld = context.sceneWorld;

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
    impl_->editContext.sceneWorld = engine.sceneWorld;

    // 1. Submit the editor camera view before ticking the scene path. The
    // preview path consumes this per frame, so stale editor camera state cannot
    // become a hidden fallback.
    auto cameraResult = impl_->SubmitSceneCameraView();
    if (cameraResult.IsErr()) {
        return cameraResult;
    }

    // 2. Tick the inner scene path.
    auto sceneResult = impl_->scene->Tick(engine);
    if (sceneResult.IsErr()) {
        return sceneResult;
    }

    // 3. Lazily initialise ImGui (requires a live frame for framesInFlight).
    //    Uses the per-frame EngineContext — never a cached pointer (the Create()
    //    context is a local that no longer exists by the first frame).
    auto initResult = impl_->EnsureImGuiInitialized(engine);
    if (initResult.IsErr()) {
        return initResult;
    }

    // 4. Compute deltaSeconds with a steady clock.  ImGuiBackend requires > 0.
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

    // 5. Begin the ImGui frame.
    auto beginResult = impl_->imgui->BeginFrame(*engine.window, dt);
    if (beginResult.IsErr()) {
        return beginResult;
    }
    ImGuiFrameScope imguiFrame{*impl_->imgui, *engine.window};

    // 6. Register the ViewportColor texture once it exists (after the scene's
    //    first Tick created it).
    auto regResult = impl_->EnsureViewportTextureRegistered();
    if (regResult.IsErr()) {
        return regResult;
    }

    // 7. Build the UI: a dockspace hosting the Viewport panel. The panel shows
    //    the tonemapped offscreen scene; its content size drives the offscreen
    //    render resolution so the scene renders at panel resolution, not the
    //    swapchain's.
    ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport());
    if (impl_->viewportTextureRegistered) {
        auto drawResult = impl_->viewportPanel.Draw(impl_->viewportTextureId);
        if (drawResult.IsErr()) {
            return drawResult;
        }

        auto sizeResult = impl_->ApplyObservedViewportSize();
        if (sizeResult.IsErr()) {
            return sizeResult;
        }
    }

    // 7b. Hierarchy + writeable Inspector over the live SceneWorld.
    if (impl_->reflection.has_value()) {
        auto hierResult = impl_->hierarchyPanel.Draw(impl_->editContext);
        if (hierResult.IsErr()) {
            return hierResult;
        }
        auto inspResult = impl_->inspectorPanel.Draw(impl_->editContext, *impl_->reflection);
        if (inspResult.IsErr()) {
            return inspResult;
        }
    } else {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorRenderPath Tick: reflection context missing");
    }

    DrawMainMenuBar(engine);

    // 8. End the ImGui frame (calls ImGui::Render internally).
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
    impl_->scene.reset();
    impl_->imguiInitialized = false;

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

    // Input routing priority (11-editor.md):
    //   [0]   ImGui/backend — consumes when WantCapture* is true
    //   [100] Viewport route — pointer inside the Viewport panel (v0 placeholder)
    //   [200] Global input/gameplay — everything else passes through
    switch (event.type) {
    case ET::MouseMove:
    case ET::MouseButtonDown:
    case ET::MouseButtonUp:
    case ET::MouseWheel:
        if (impl_->imgui->WantCaptureMouse()) {
            return Result<ER>::Ok(ER::Consumed);
        }
        // [100] Viewport route: when ImGui isn't capturing and the pointer is
        // over the Viewport image, this is a "scene interaction" event. v0 has
        // no camera/picking yet, so we pass it through to global input rather
        // than consuming it — but this is the single, explicit hook point where
        // editor camera/picking will attach (it must not be a post-tick patch).
        if (impl_->viewportPanel.MouseInside()) {
            // Intentionally PassThrough in v0 (no viewport consumer yet).
            return Result<ER>::Ok(ER::PassThrough);
        }
        return Result<ER>::Ok(ER::PassThrough);

    case ET::KeyDown:
    case ET::KeyUp:
    case ET::TextInput:
        // [0] ImGui keyboard capture (true while a text field like an Inspector
        // input is focused) consumes keys, so global shortcuts and the default
        // Esc-to-quit do not fire while typing.
        if (impl_->imgui->WantCaptureKeyboard()) {
            return Result<ER>::Ok(ER::Consumed);
        }
        if (IsUndoShortcut(event)) {
            if (!impl_->editContext.commandStack.CanUndo()) {
                return Result<ER>::Ok(ER::Consumed);
            }
            if (auto undone = UndoSceneEdit(engine); undone.IsErr()) {
                return Result<ER>::Err(undone.GetError(), std::string(undone.GetMessage()));
            }
            return Result<ER>::Ok(ER::Consumed);
        }
        if (IsRedoShortcut(event)) {
            if (!impl_->editContext.commandStack.CanRedo()) {
                return Result<ER>::Ok(ER::Consumed);
            }
            if (auto redone = RedoSceneEdit(engine); redone.IsErr()) {
                return Result<ER>::Err(redone.GetError(), std::string(redone.GetMessage()));
            }
            return Result<ER>::Ok(ER::Consumed);
        }
        return Result<ER>::Ok(ER::PassThrough);

    default:
        return Result<ER>::Ok(ER::PassThrough);
    }
}

} // namespace duct::editor
