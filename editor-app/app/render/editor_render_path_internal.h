#pragma once

#include "editor-app/app/product/editor_lighting_bake.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "editor_asset_thumbnails.h"
#include "editor_lighting_bake_trace.h"
#include "editor_render_path.h"
#include "engine/application/rhi_frame_retirement_waiter.h"
#include "engine/core/log/log.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_core/render_setup.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"
#include "engine/ui/ui_runtime/ui_user_scale.h"

#include <array>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace duct::render_overlays {
class WorldLinePass;
} // namespace duct::render_overlays

namespace duct::editor {

class ProductUiHost;
class UiFrameSession;
class Workbench;

namespace render_path_detail {

inline constexpr log::Category kLogCategory{"EditorRenderPath"};
inline constexpr render::OwnerThreadToken kEditorRenderOwner{1};

[[nodiscard]] auto EditorCompositeCapabilities() -> std::vector<render::Capability>;
[[nodiscard]] auto ResolvePresentationTargetInfo(app::EngineContext& engine)
    -> Result<rhi::PresentationTargetInfo>;
[[nodiscard]] auto BuildEditorCompositeOutputSet(const render_runtime::Instance* scene,
                                                 std::span<const render_runtime::ViewRequest> views,
                                                 const rhi::PresentationTargetInfo& targetInfo)
    -> Result<render::OutputSetDesc>;

} // namespace render_path_detail

struct EditorRenderPath::Impl {
    std::string shaderDir;

    // Destruction runs in reverse declaration order: the frame lifecycle must outlive every
    // borrower (scene, uiHost, workbench), and the retirement waiter must outlive the lifecycle
    // it serves. Keep both ahead of all borrowers.
    app::RhiFrameRetirementWaiter retirementWaiter;
    std::optional<render::FrameLifecycle> lifecycle;

    std::unique_ptr<render_runtime::Instance> scene;
    std::filesystem::path engineConfigPath;
    std::unique_ptr<ProductUiHost> uiHost;
    AssetThumbnails thumbnails;
    std::optional<shader::Library> thumbnailShaders;
    std::optional<render_runtime::ViewRequest> thumbnailView;
    std::optional<ui_runtime::UserScale> windowSizeScaleChoice;
    bool uiHostRetirementSubscriberRegistered = false;
    render::SetupDesc setupDesc;
    std::optional<render::FrameToken> activeToken;
    std::optional<app::FrameResourceContext> activeFrameResource;
    std::optional<render::FrameSnapshot> activeSnapshot;
    std::vector<render_runtime::CubeCaptureView> lightingCaptureViews;
    LightingBakeTrace lightingTrace;
    LightingPreview lightingPreview;
    IrradiancePreview irradiancePreview;
    render::FrameContext frameContext;
    render::FrameSerial activeSerial{};
    bool renderFramePreparationActive = false;
    std::optional<ViewportSize> fallbackViewportSize;
    std::shared_ptr<render_overlays::AnalyticGridPass> gridOverlay;
    std::shared_ptr<render_overlays::WorldLinePass> worldLines;
    std::shared_ptr<render_overlays::EditorSelectionOutlinePass> selectionOutline;

    std::chrono::steady_clock::time_point lastTime{};
    bool haveLastTime = false;
    std::chrono::steady_clock::time_point nextMemorySampleTime{};

    void SubmitMemorySampleIfDue(app::EngineContext& engine);

    // E3 — Viewport panel: the offscreen ViewportColor (tonemapped LDR) is
    // registered with the UI backend as a stable texture handle and drawn via
    // the DGUI viewport surface. The panel's observed content size is applied before the
    // scene preview pipeline begins the next frame.
    rhi::SamplerHandle viewportSampler{};
    std::array<ui_runtime::UiTextureHandle, kViewportSlotCount> viewportTextures{};
    bool sceneLoading = false;
    bool preparedSceneLoading = false;
    std::vector<render_runtime::ViewRequest> renderViews;
    std::unique_ptr<Workbench> workbench;
    rhi::ClearColor previewClearColor = ViewportController::BuildPreviewClearColor();
    render_runtime::EnvironmentOverride previewEnvironment =
        ViewportController::BuildPreviewEnvironmentOverride();
    std::uint64_t deviceGeneration = 0;
    std::optional<PreviewEnvironmentUse> preparedPreviewEnvironment;
    std::optional<Error> recoverableFrameFailure;
    std::optional<std::string> pendingUiFrameErrorBanner;
    bool uiFrameErrorBannerDrawnThisFrame = false;
    std::optional<float> pendingPrimaryDisplayScale;

    void RecordRecoverableUiFrameFailure(Error failure);

    [[nodiscard]] auto DrawUiFrameErrorPresentation(platform::Window& window,
                                                    UiFrameSession& session) -> Result<void>;

    // Lazily initialise the ImGui backend on the first Tick().
    // The frame slot is only needed later when updating per-frame descriptors.
    //
    // Takes the per-frame EngineContext by reference rather than caching one: the
    // EngineContext handed to Create() is a local in Application::Create() and is
    // gone by the time the first frame runs.  The game loop passes a fresh, valid
    // EngineContext into Tick() each frame, so we use that.
    [[nodiscard]] auto EnsureViewportSampler(app::EngineContext& engine) -> Result<void>;

    [[nodiscard]] auto EnsureProductUiHostInitialized(app::EngineContext& engine) -> Result<void>;

    [[nodiscard]] auto EnsureUiHostRetirementSubscription() -> Result<void>;

    [[nodiscard]] auto DrainUiFramesForTransition(app::EngineContext& engine) -> Result<void>;

    [[nodiscard]] auto PrepareUiTransitionsBeforeRenderFrame(app::EngineContext& engine)
        -> Result<void>;

    // Register the ViewportColor texture as a stable UiTextureId the first time it
    // becomes valid (after the scene path's first Tick has created it). The id is
    // stable across resizes; the descriptor is refreshed per frame slot in
    // BuildFrameGraph via UpdateTexture, which is in-flight safe.
    [[nodiscard]] auto EnsureViewportTexturesRegistered(std::size_t viewCount) -> Result<void>;

    [[nodiscard]] auto BeginSceneFrameAfterLayout(app::EngineContext& engine) -> Result<void>;
    void ClearActiveFrame() noexcept;
};

} // namespace duct::editor
