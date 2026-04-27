#pragma once

#include "engine/core/error/result.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace duct {

namespace rhi {
class RHIDevice;
} // namespace rhi

namespace frame_graph {

// Pass type for documentation/logging purposes.
enum class PassType : std::uint8_t {
    Graphics,
    Compute,
    Copy,
};

// Handle returned by AddPass — identifies a pass for future reference.
using PassHandle = std::uint32_t;

// Invalid pass handle.
constexpr PassHandle kInvalidPassHandle = 0xFFFFFFFF;

// Callback executed per pass. Receives the RHI device for rendering operations.
// Must return Result<void> — failure propagates with pass name.
using ExecuteCallback = std::function<Result<void>(rhi::RHIDevice& device)>;

// Per-pass metadata.
struct PassDesc {
    std::string name;
    PassType type = PassType::Graphics;
    ExecuteCallback execute;
};

// Minimal Frame Graph — v0 executes in add-order.
// Compile-before-execute pattern is enforced even for v0.
class FrameGraph {
public:
    FrameGraph() = default;
    ~FrameGraph() = default;

    FrameGraph(const FrameGraph&) = delete;
    auto operator=(const FrameGraph&) -> FrameGraph& = delete;
    FrameGraph(FrameGraph&&) = default;
    auto operator=(FrameGraph&&) -> FrameGraph& = default;

    // Add a pass. Returns a PassHandle for future reference.
    // Passes execute in the order they were added.
    auto AddPass(PassDesc desc) -> PassHandle;

    // Validate all passes. Returns Err if any pass name is empty or duplicated.
    auto Compile() -> Result<void>;

    // Execute all passes in order. Stops at the first pass that returns Err.
    // The error message includes the pass name.
    auto Execute(rhi::RHIDevice& device) -> Result<void>;

    // Clear all passes (for reuse next frame).
    void Reset();

private:
    std::vector<PassDesc> passes_;
    bool compiled_ = false;
};

} // namespace frame_graph
} // namespace duct
