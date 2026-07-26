#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/window_id.h"
#include "engine/rendering/rhi/rhi_presentation.h"

#include <variant>
#include <vector>

namespace duct::app {

struct EngineContext;

// Application-owned, call-scoped facts for a frame in which no presentation target was
// acquired. Only targets collected by the supplemental owner for that frame are included.
struct SupplementalPresentationInactiveResult {
    std::vector<rhi::UnavailablePresentationTarget> unavailable;
    std::vector<rhi::FailedPresentationTargetAcquire> failedAcquires;
};

// Application-owned, call-scoped facts for a submitted multi-target frame. The progress value is
// common to the one device submission; outcomes contain only acquired targets owned by the
// supplemental path.
struct SupplementalPresentationSubmittedResult {
    rhi::GpuProgressValue progress{};
    std::vector<rhi::UnavailablePresentationTarget> unavailable;
    std::vector<rhi::FailedPresentationTargetAcquire> failedAcquires;
    std::vector<rhi::PresentationTargetSubmitOutcome> outcomes;
};

using SupplementalPresentationFrameResult =
    std::variant<SupplementalPresentationInactiveResult, SupplementalPresentationSubmittedResult>;

// Optional render-path capability captured by RenderPathRuntimeContract at creation time. The
// Application remains UI-agnostic: it asks one owner which non-primary windows and presentation
// targets belong to it, then returns one complete owner-local frame report.
class ISupplementalPresentationPath {
  public:
    virtual ~ISupplementalPresentationPath() = default;

    [[nodiscard]] virtual bool OwnsSupplementalWindow(platform::WindowId window) const noexcept = 0;

    [[nodiscard]] virtual auto CollectPresentationTargets(EngineContext& engine)
        -> Result<std::vector<rhi::PresentationTargetHandle>> = 0;

    [[nodiscard]] virtual auto
    OnSupplementalPresentationFrameResult(EngineContext& engine,
                                          const SupplementalPresentationFrameResult& result)
        -> Result<void> = 0;

    // Called by the Application only after the frame transaction has ended command recording,
    // consumed or aborted its presentation batch, and retired or aborted its lifecycle token.
    // Supplemental owners may authorize a blocking WSI retirement drain here when polling alone
    // cannot complete a pending Window/presentation-target retirement.
    [[nodiscard]] virtual auto
    ServiceSupplementalPresentationRetirementsAtSafePoint(EngineContext& engine)
        -> Result<void> = 0;
};

} // namespace duct::app
