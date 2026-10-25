#pragma once

#include "engine/application/frame_timing.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor {

struct LightingBakeFrameStatistics {
    std::size_t count = 0;
    double meanMs = 0, p99Ms = 0, maxMs = 0;
};

struct LightingBakeTimingReport {
    std::string stage;
    std::uint64_t startNs = 0, endNs = 0;
    std::optional<LightingBakeFrameStatistics> frames;
};

// All timestamps use platform::ReadMonotonicTimeNs, like Application's FrameTiming.
// Closed intervals wait for their last complete main frame, never for GPU completion.
class LightingBakeTiming {
  public:
    void Begin(std::uint64_t nowNs);
    void Stage(std::string_view name, std::uint64_t nowNs);
    void Finish(std::uint64_t nowNs);
    void Cancel() noexcept;
    void RecordFrame(const std::optional<app::FrameTiming>& frame);
    [[nodiscard]] auto Active() const noexcept -> bool;
    [[nodiscard]] auto StartedNs() const noexcept -> std::optional<std::uint64_t>;
    [[nodiscard]] auto TakeReports() -> std::vector<LightingBakeTimingReport>;

  private:
    struct Period {
        std::string name;
        std::uint64_t startNs = 0;
        std::optional<std::uint64_t> endNs;
        bool reported = false;
    };
    struct Run {
        std::vector<Period> periods;
        std::vector<app::FrameTiming> frames;
    };
    void CollectReports(bool unavailable = false);
    std::optional<Run> active_;
    std::vector<Run> finishing_;
    std::vector<LightingBakeTimingReport> reports_;
    std::uint64_t lastFrameSerial_ = 0, completedThroughNs_ = 0;
    bool frameSourcePresent_ = false;
};

} // namespace duct::editor
