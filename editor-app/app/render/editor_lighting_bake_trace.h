#pragma once

#include "engine/application/cpu_scope_timing.h"
#include "engine/application/frame_timing.h"
#include "engine/application/gpu_frame_timing.h"
#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <tuple>
#include <vector>

namespace duct::editor {

struct LightingBakeTraceFrame {
    std::uint32_t stage = 0, round = 0, size = 0, faces = 0;
    std::uint32_t completedProbes = 0, totalProbes = 0;
    bool waitingForBatch = false;
};

// Opt-in short excerpts from the normal Editor path. Each source retains its own RHI serial;
// delayed GPU timing is never relabelled as the current CPU frame.
class LightingBakeTrace {
  public:
    explicit LightingBakeTrace(bool enabled = false) : enabled_(enabled) {}
    [[nodiscard]] static auto FromEnvironment() -> Result<LightingBakeTrace>;
    [[nodiscard]] auto Enabled() const noexcept -> bool { return enabled_; }
    // CPU recording takes effect at the next loop boundary. Include a lead frame and keep
    // recording requested until the final selected frame has been published by that boundary.
    [[nodiscard]] auto PrepareFrame(std::optional<std::uint64_t> bakeStartedNs,
                                    std::optional<LightingBakeTraceFrame> capture,
                                    std::uint64_t nowNs) -> bool;
    void SubmitFrame(std::uint64_t serial);
    [[nodiscard]] auto Observe(std::optional<app::FrameTiming> cpu, const app::GpuFrameTiming& gpu,
                               std::optional<app::CpuScopeFrameTiming> scopes) -> Result<void>;

  private:
    struct Scope {
        std::uint32_t thread;
        profiler::ScopeRecord data;
    };
    struct Sample {
        LightingBakeTraceFrame capture;
        std::uint64_t bakeStartedNs = 0;
        std::optional<app::FrameTiming> cpu;
        std::optional<app::GpuFrameTiming> gpu;
        std::vector<Scope> scopes;
        std::uint64_t droppedScopes = 0;
        bool scopesAvailable = false;
    };
    [[nodiscard]] auto WriteSamples() -> Result<void>;
    bool enabled_ = false;
    std::optional<std::uint64_t> activeBake_, finishedAtNs_;
    std::uint64_t discardedFrames_ = 0;
    std::optional<LightingBakeTraceFrame> selected_;
    std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t>, std::uint32_t>
        seen_;
    // One Sponza Bake selects 216 frames. Bound retained diagnostics even if Bake is restarted
    // before export; every retained sample carries its own request start, not a shared run label.
    static constexpr std::size_t kFrameCapacity = 512;
    std::map<std::uint64_t, Sample> samples_;
};

} // namespace duct::editor
