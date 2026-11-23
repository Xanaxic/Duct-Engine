#pragma once

#include "editor-app/app/product/editor_resource_lease.h"
#include "editor-app/app/workbench/document/editor_dirty_document_state.h"
#include "editor-app/app/workbench/document/editor_scene_document_controller.h"

#include "engine/application/render_path.h"
#include "engine/core/error/result.h"
#include "engine/platform/native_dialog.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace duct::app {
struct EngineContext;
} // namespace duct::app

namespace duct::editor_framework {
class DocumentRegistry;
struct EditContext;
} // namespace duct::editor_framework

namespace duct::platform {
class Window;
struct NativeFileDialogDesc;
} // namespace duct::platform

namespace duct::resource {
class AssetRegistry;
class Registry;
} // namespace duct::resource

namespace duct::scene {
class Serializer;
class World;
} // namespace duct::scene

namespace duct::editor {

struct ProjectSession;
struct SceneBinding;
class ProjectAssets;
class SceneDocument;
class SceneEditCoordinator;

struct DocumentControllerDesc {
    editor_framework::DocumentRegistry* documents = nullptr;
    editor_framework::EditContext* editContext = nullptr;
    const scene::Serializer* serializer = nullptr;
    SceneBinding* binding = nullptr;
    const ProjectSession* projectSession = nullptr;
    SceneEditCoordinator* sceneEdit = nullptr;
    ProjectAssets* projectAssets = nullptr;
    resource::Registry* resources = nullptr;
    const resource::AssetRegistry* assets = nullptr;
    std::optional<scene_renderer::RenderSceneEnvironmentFallback> lightingEnvironmentFallback;
};

class DocumentController {
  public:
    [[nodiscard]] auto Initialize(DocumentControllerDesc desc) -> Result<void>;

    void SetFrameSerial(std::uint64_t frameSerial) noexcept;

    [[nodiscard]] auto SaveSceneAsWithDialog(platform::Window* ownerWindow,
                                             scene::World* sceneWorldOverride = nullptr)
        -> Result<SaveSceneDocumentStatus>;

    [[nodiscard]] auto SaveSceneNow(platform::Window* ownerWindow,
                                    scene::World* sceneWorldOverride = nullptr)
        -> Result<SaveSceneDocumentStatus>;

    [[nodiscard]] auto OpenSceneWithDialog(platform::Window* ownerWindow,
                                           OpenSceneDirtyPolicy dirtyPolicy,
                                           scene::World* sceneWorldOverride = nullptr)
        -> Result<OpenSceneDocumentStatus>;

    [[nodiscard]] auto RequestOpenScene(platform::Window* ownerWindow) -> Result<void>;

    [[nodiscard]] auto RequestClose(CloseRequestSource source) -> app::CloseDecision;

    // Best-effort shutdown path: the OS does not wait for interactive confirmation, so save what
    // can be saved without a dialog and otherwise let the process exit. Returns Defer only while an
    // asynchronous save is still in flight. This deliberately bypasses the interactive dirty-close
    // workflow (CloseRequestSource, PendingCloseState); that workflow is for user-initiated closes.
    [[nodiscard]] auto RequestOperatingSystemShutdown(app::EngineContext& engine)
        -> app::CloseDecision;

    [[nodiscard]] auto CompletePendingClose(app::EngineContext& engine, PendingCloseAction action)
        -> Result<void>;

    [[nodiscard]] auto CompletePendingDirtyDecision(app::EngineContext& engine,
                                                    DirtyDecisionAction action) -> Result<void>;
    [[nodiscard]] auto AdvancePendingNativeDialog(app::EngineContext& engine) -> Result<void>;

    [[nodiscard]] auto PendingClose() const noexcept -> const std::optional<PendingCloseState>&;

    [[nodiscard]] auto PendingDocumentAction() const noexcept
        -> const std::optional<PendingDocumentActionState>&;

    [[nodiscard]] auto HasPendingNativeDialog() const noexcept -> bool;
    [[nodiscard]] auto HasUnsavedDocument() const noexcept -> bool;
    [[nodiscard]] auto CanSaveSceneNow() const noexcept -> bool;
    [[nodiscard]] auto SyncBindingFromActiveDocument(scene::World* sceneWorldOverride = nullptr)
        -> Result<void>;

    // Load the document's scene resources and mount its referenced surface lightmap.
    // A single missing asset is logged and skipped. Replaces the previous scene lease only
    // after the new references are held. The caller passes the scene world; registries must
    // already be bound.
    void AcquireSceneResources(scene::World& world);
    void RefreshSceneLightmap(scene::World& world, std::string_view currentRevision);
    void SetLightingEnvironmentFallback(
        std::optional<scene_renderer::RenderSceneEnvironmentFallback> fallback) noexcept;
    [[nodiscard]] auto LightingEnvironmentFallback() const noexcept
        -> std::optional<scene_renderer::RenderSceneEnvironmentFallback>;

  private:
    enum class PendingNativeDialogKind : std::uint8_t {
        SaveSceneAs,
        OpenScene,
    };

    enum class PendingNativeDialogContinuation : std::uint8_t {
        None,
        CloseAfterSave,
        OpenSceneAfterSave,
    };

    struct PendingNativeDialogState {
        PendingNativeDialogKind kind = PendingNativeDialogKind::SaveSceneAs;
        platform::NativeDialogOperation operation;
        OpenSceneDirtyPolicy openPolicy = OpenSceneDirtyPolicy::RequireClean;
        PendingNativeDialogContinuation continuation = PendingNativeDialogContinuation::None;
        std::uint64_t requestedAtFrame = 0;
    };

    [[nodiscard]] auto Validate() const -> Result<void>;
    [[nodiscard]] auto ResolveSceneWorld(scene::World* sceneWorldOverride) const -> scene::World*;
    [[nodiscard]] auto MakeSceneDocumentController(scene::World* sceneWorldOverride = nullptr)
        -> SceneDocumentController;
    [[nodiscard]] auto ActiveSceneDocumentForDialog() const -> Result<SceneDocument*>;
    [[nodiscard]] auto BuildSaveSceneDialogDesc(platform::Window& ownerWindow)
        -> Result<platform::NativeFileDialogDesc>;
    [[nodiscard]] auto BuildOpenSceneDialogDesc(platform::Window& ownerWindow)
        -> Result<platform::NativeFileDialogDesc>;
    [[nodiscard]] auto BeginSaveSceneAsDialog(platform::Window* ownerWindow,
                                              PendingNativeDialogContinuation continuation)
        -> Result<void>;
    [[nodiscard]] auto BeginOpenSceneDialog(platform::Window* ownerWindow,
                                            OpenSceneDirtyPolicy dirtyPolicy) -> Result<void>;
    [[nodiscard]] auto CompletePendingDocumentAction(platform::Window* ownerWindow,
                                                     DirtyDecisionAction action) -> Result<void>;
    [[nodiscard]] auto RequestApplicationQuit(app::EngineContext& engine, const char* operation)
        -> Result<void>;

    void RecordPendingCloseError(std::string message);
    void RecordPendingDocumentActionError(std::string message);
    void ReportLightmapFailure(scene::World& world, core::AssetId asset, const Error& error);

    struct LightmapFailure {
        core::AssetId asset;
        ErrorCode code;
        std::string message;
        auto operator==(const LightmapFailure&) const -> bool = default;
    };

    DocumentControllerDesc desc_{};
    std::uint64_t frameSerial_ = 0;
    std::optional<PendingCloseState> pendingClose_;
    std::optional<PendingDocumentActionState> pendingDocumentAction_;
    std::optional<PendingNativeDialogState> pendingNativeDialog_;
    std::optional<CloseRequestSource> closeDeferredByNativeDialog_;
    std::optional<LightmapFailure> lightmapFailure_;
    ResourceLease sceneResources_;
};

} // namespace duct::editor
