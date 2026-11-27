#pragma once

#include "editor_lighting_bake_inputs.h"
#include "editor_project_assets.h"
#include "engine/application/frame_timing.h"
#include "engine/rendering/render_runtime/hdr_cube_capture.h"

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

namespace duct::shader {
class Library;
}

namespace duct::jobs {
class JobSystem;
}

namespace duct::editor {
class SceneDocument;
class DocumentController;

enum class LightingBakePhase {
    Idle,
    Queued,
    Capturing,
    Filtering,
    Uploading,
    Complete,
    Cancelled,
    Failed
};
enum class LightingPreviewValidity { NotBaked, Current, Stale };

struct LightingBakeQuality {
    std::uint32_t cubeSize = 128;
    std::vector<std::uint32_t> sampleStages{16, 64, 256};
    // Zero selects the scene-authored quality; a positive value fixes the production budget.
    std::uint32_t lightmapPairs = 0;
};

enum class LightingBakeMode { Bake, IrradianceOnly, LightmapsOnly, RebuildAll, Preview };

enum class RayBakeBackendPreference { Auto, Hardware, Software };

struct LightingBakeRequest {
    scene::World* world = nullptr;
    SceneDocument* document = nullptr;
    // Checked before dereferencing document/world, including while a cancelled job retires.
    std::function<std::uint64_t()> documentGeneration;
    LightingBakeQuality quality{};
    std::optional<scene_renderer::RenderSceneEnvironmentFallback> environmentFallback;
    LightingBakeMode mode = LightingBakeMode::Bake;
    std::optional<RayBakeBackendPreference> rayBakeBackend;
};

using LightingPreview = std::shared_ptr<const std::vector<scene_renderer::RenderReflectionProbe>>;

enum class LightingProbeValidity { NotBaked, OutOfDate, Preview, NotSaved, Baked };
struct LightingProbeState {
    LightingProbeValidity validity = LightingProbeValidity::NotBaked;
    scene::ReflectionProbeInvalidReason invalid = scene::ReflectionProbeInvalidReason::None;
};
[[nodiscard]] auto FormatLightingProbeState(LightingProbeState state,
                                            std::string_view activity = {}) -> std::string;
[[nodiscard]] auto FormatLightingCount(std::uint64_t value) -> std::string;

struct LightingVolumeState {
    LightingProbeValidity validity = LightingProbeValidity::NotBaked;
    std::uint32_t invalidProbes = 0;
    std::uint32_t probeCount = 0;
    std::string activity;
};

enum class LightingBakeStage { Reflections, IrradiancePreview, IrradianceFinal, Lightmaps };
using IrradiancePreview = std::shared_ptr<const scene_renderer::RenderIrradianceVolume>;

struct LightingBakeStatus {
    LightingBakeStage stage = LightingBakeStage::Reflections;
    std::uint32_t completedProbes = 0, totalProbes = 0;
    LightingBakePhase phase = LightingBakePhase::Idle;
    LightingPreviewValidity preview = LightingPreviewValidity::NotBaked;
    std::uint32_t samples = 0;
    std::uint32_t targetSamples = 0;
    std::uint32_t activeSamples = 0;
    bool published = false;
    bool saving = false;
    std::string diagnostic;
    std::uint32_t worldClones = 0, raySceneBuilds = 0, maskAlphaUploads = 0;
    std::unordered_map<core::SceneEntityId, scene::ReflectionProbeInvalidReason,
                       core::SceneEntityIdHash>
        invalidProbes;
};

// Product-layer owner of reflection capture, refinement and whole-preview publication.
// Close before the document, renderer, assets and GPU runtime.
class LightingBake final {
  public:
    LightingBake(resource::Registry& resources, const resource::AssetRegistry& assets,
                 gpu_runtime::Runtime& gpu, render_runtime::Instance& renderer,
                 jobs::JobSystem& jobs, DocumentController* documentResources = nullptr);
    ~LightingBake();
    LightingBake(const LightingBake&) = delete;
    auto operator=(const LightingBake&) -> LightingBake& = delete;
    // Editor owner calls Observe after author edits/asset adoption, outside a runtime frame.
    // Associating results requires documentResources; it outlives command execution/undo/redo.
    // Supply the document's edit sequence only when the caller tracks all author writes and
    // reports live gestures. Direct world authors without that guarantee always read inputs.
    [[nodiscard]] auto Observe(LightingBakeRequest request, bool gestureActive,
                               ProjectAssets& assets,
                               std::optional<std::uint64_t> authorEditSequence = std::nullopt)
        -> Result<void>;
    // Completed main frames only; independent of author-change/task progression in Observe.
    [[nodiscard]] auto RecordFrameTiming(const std::optional<app::FrameTiming>& frame)
        -> Result<void>;
    // Active request-to-publication interval, independent of intermediate capture/preview phases.
    [[nodiscard]] auto BakeStartedNs() const noexcept -> std::optional<std::uint64_t>;
    // The active render runtime owns the library for the bake session.
    [[nodiscard]] auto InitializeShaders(const shader::Library& shaders) -> Result<void>;
    [[nodiscard]] auto AppendEncoding(frame_graph::Graph& graph, rhi::FrameResourceContext frame,
                                      rhi::GpuRetirementToken rollback) -> Result<void>;
    void Bake() noexcept;
    void BakeIrradianceOnly() noexcept;
    void BakeLightmapsOnly() noexcept;
    void RebuildAll() noexcept;
    void Preview() noexcept;
    // One scene edit; published packages remain intact. This owner and documentResources
    // outlive execution/undo/redo of the reference commands retained by the document.
    [[nodiscard]] auto Clear() -> Result<void>;
    void NotifyAssetsChanged(std::span<const core::AssetId> assets);
    void SetAutoPreview(bool enabled) noexcept;
    [[nodiscard]] auto AutoPreview() const noexcept -> bool;
    [[nodiscard]] auto HasWork() const noexcept -> bool;
    [[nodiscard]] auto HasPreview() const noexcept -> bool;
    [[nodiscard]] auto ProbeState(core::SceneEntityId id) const -> LightingProbeState;
    [[nodiscard]] auto ProbeText(core::SceneEntityId id) const -> std::string;
    [[nodiscard]] auto VolumeState(core::SceneEntityId id) const -> LightingVolumeState;
    [[nodiscard]] auto VolumeText(core::SceneEntityId id) const -> std::string;
    [[nodiscard]] auto ActivityText() const -> std::string;
    [[nodiscard]] auto StatusText() const -> std::string;
    [[nodiscard]] auto LightmapsNeedRebake() const noexcept -> bool;
    [[nodiscard]] auto TakeFeedback() -> std::string;
    [[nodiscard]] auto Request(LightingBakeRequest request) -> Result<void>;
    void Cancel() noexcept;
    // Author invalidation stops work without reporting a user cancellation. The owner queues
    // the next frozen request after the editing gesture ends.
    void Invalidate(bool queued = false) noexcept;
    // The frame owner reports capture/upload/submission failures with the original root error.
    void Fail(const Error& error);
    [[nodiscard]] auto Poll() -> Result<void>;
    [[nodiscard]] auto Capture() noexcept -> render_runtime::HdrCubeCapture*;
    // Offer before Extract; Forward uploads all members in its existing residency transaction.
    [[nodiscard]] auto PreviewForFrame() -> Result<LightingPreview>;
    [[nodiscard]] auto IrradianceForFrame() -> IrradiancePreview;
    // After recording, before native submission: a false result requires aborting that frame.
    [[nodiscard]] auto CanSubmitPreview(const LightingPreview& offered) const -> bool;
    // Every submitted/aborted frame, before EndFrame, including frames with no capture view.
    [[nodiscard]] auto FinishFrame(rhi::FrameResourceContext frame,
                                   std::optional<rhi::GpuRetirementToken> submitted,
                                   LightingPreview offered = {}) -> Result<void>;
    void NotifyUntrackableSubmission() noexcept;
    [[nodiscard]] auto Shutdown() -> Result<void>;
    [[nodiscard]] auto Publish(ProjectAssets& assets,
                               std::span<const asset_database::LightingBakeTarget> targets)
        -> Result<void>;
    [[nodiscard]] auto Status() const noexcept -> const LightingBakeStatus&;
    [[nodiscard]] auto CompleteResources() const noexcept
        -> std::span<const resource::ReflectionProbeData>;

  private:
    class ReferencesCommand;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace duct::editor
