#include "editor_ui_preview_profiler.h"

#include "editor_ui_preview_session.h"
#include "engine/core/error/error_code.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <ranges>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

constexpr std::uint64_t kFirstFrame = 1190;
constexpr std::size_t kFrameCount = 48;

// Deterministic fixture data is explicit so interaction/capture reproduction is
// platform-independent math library. Product profiling samples must come from the real profiler
// owner instead.
constexpr std::array<float, kFrameCount> kApprovedFrameFixture{
    0x1.851eb8p-2F, 0x1.18d1dep-1F, 0x1.23f1c8p-1F, 0x1.f9b316p-2F, 0x1.e5124cp-2F, 0x1.104762p-1F,
    0x1.0dc4d8p-1F, 0x1.8117d0p-2F, 0x1.942a44p-3F, 0x1.42837cp-3F, 0x1.f76278p-3F, 0x1.388406p-2F,
    0x1.157720p-2F, 0x1.0c08e2p-2F, 0x1.8e130ep-2F, 0x1.239324p-1F, 0x1.4128c6p-1F, 0x1.112f6cp-1F,
    0x1.c078c6p-2F, 0x1.c67d60p-2F, 0x1.da6868p-2F, 0x1.758568p-2F, 0x1.865c28p-3F, 0x1.de134cp-4F,
    0x1.acd8eep-3F, 0x1.5866fcp-2F, 0x1.72877ap-2F, 0x1.58f10cp-2F, 0x1.9dbc7ap-2F, 0x1.2055c6p-1F,
    0x1.4cb72cp-1F, 0x1.20c212p-1F, 0x1.a608fcp-2F, 0x1.6a6564p-2F, 0x1.845e6cp-2F, 0x1.60af94p-2F,
    0x1.aa6a9ep-3F, 0x1.d06218p-4F, 0x1.8024b2p-3F, 0x1.6d4588p-2F, 0x1.c9e3d0p-2F, 0x1.b4dc5ap-2F,
    0x1.b852b8p-2F, 0x1.12b13ep-1F, 0x1.4483d4p-1F, 0x1.26564ap-1F, 0x1.96420cp-2F, 0x1.1b21eap-2F,
};

[[nodiscard]] auto MakeFrameSamples(float domainLift)
    -> std::array<EditorProfilerFrameSampleModel, kFrameCount> {
    std::array<EditorProfilerFrameSampleModel, kFrameCount> samples{};
    for (std::size_t index = 0; index < samples.size(); ++index) {
        samples[index] = {
            .frameId = kFirstFrame + index,
            .normalizedValue = std::clamp(kApprovedFrameFixture[index] + domainLift, 0.08F, 0.93F),
        };
    }
    return samples;
}

[[nodiscard]] auto FramesForDomain(EditorProfilerDomain domain)
    -> std::span<const EditorProfilerFrameSampleModel> {
    static const auto kCpuFrames = MakeFrameSamples(0.0F);
    static const auto kGpuFrames = MakeFrameSamples(0.08F);
    static const auto kMemoryFrames = MakeFrameSamples(0.2F);
    switch (domain) {
    case EditorProfilerDomain::Cpu:
        return kCpuFrames;
    case EditorProfilerDomain::Gpu:
        return kGpuFrames;
    case EditorProfilerDomain::Memory:
        return kMemoryFrames;
    }
    return {};
}

constexpr std::array<EditorProfilerLaneBlockModel, 4> kMainThreadBlocks{
    EditorProfilerLaneBlockModel{.normalizedStart = 0.03F, .normalizedWidth = 0.18F},
    EditorProfilerLaneBlockModel{.normalizedStart = 0.26F, .normalizedWidth = 0.19F},
    EditorProfilerLaneBlockModel{.normalizedStart = 0.51F, .normalizedWidth = 0.21F},
    EditorProfilerLaneBlockModel{.normalizedStart = 0.77F, .normalizedWidth = 0.16F},
};
constexpr std::array<EditorProfilerLaneBlockModel, 4> kRenderThreadBlocks{
    EditorProfilerLaneBlockModel{.normalizedStart = 0.03F, .normalizedWidth = 0.19F},
    EditorProfilerLaneBlockModel{.normalizedStart = 0.26F, .normalizedWidth = 0.21F},
    EditorProfilerLaneBlockModel{.normalizedStart = 0.51F, .normalizedWidth = 0.16F},
    EditorProfilerLaneBlockModel{.normalizedStart = 0.77F, .normalizedWidth = 0.18F},
};
constexpr std::array<EditorProfilerLaneBlockModel, 4> kJobWorkerBlocks{
    EditorProfilerLaneBlockModel{.normalizedStart = 0.03F, .normalizedWidth = 0.21F},
    EditorProfilerLaneBlockModel{.normalizedStart = 0.26F, .normalizedWidth = 0.16F},
    EditorProfilerLaneBlockModel{.normalizedStart = 0.51F, .normalizedWidth = 0.18F},
    EditorProfilerLaneBlockModel{.normalizedStart = 0.77F, .normalizedWidth = 0.19F},
};
constexpr std::array<EditorProfilerLaneBlockModel, 4> kRhiSubmitBlocks{
    EditorProfilerLaneBlockModel{.normalizedStart = 0.03F, .normalizedWidth = 0.16F},
    EditorProfilerLaneBlockModel{.normalizedStart = 0.26F, .normalizedWidth = 0.18F},
    EditorProfilerLaneBlockModel{.normalizedStart = 0.51F, .normalizedWidth = 0.19F},
    EditorProfilerLaneBlockModel{.normalizedStart = 0.77F, .normalizedWidth = 0.21F},
};
constexpr std::array<EditorProfilerLaneBlockModel, 4> kGpuBlocks = kMainThreadBlocks;

constexpr std::array<EditorProfilerLaneModel, 5> kLanes{
    EditorProfilerLaneModel{.stableId = "preview.profiler.lane.main-thread",
                            .label = "Main Thread",
                            .blocks = kMainThreadBlocks},
    EditorProfilerLaneModel{.stableId = "preview.profiler.lane.render-thread",
                            .label = "Render Thread",
                            .blocks = kRenderThreadBlocks},
    EditorProfilerLaneModel{.stableId = "preview.profiler.lane.job-workers",
                            .label = "Job Workers",
                            .blocks = kJobWorkerBlocks},
    EditorProfilerLaneModel{.stableId = "preview.profiler.lane.rhi-submit",
                            .label = "RHI Submit",
                            .blocks = kRhiSubmitBlocks},
    EditorProfilerLaneModel{
        .stableId = "preview.profiler.lane.gpu", .label = "GPU", .blocks = kGpuBlocks},
};

constexpr std::array<EditorProfilerMetricRowModel, 5> kCpuHotspots{
    EditorProfilerMetricRowModel{.stableId = "preview.profiler.hotspot.editor-frame",
                                 .label = "EditorFrame",
                                 .value = "231 us"},
    EditorProfilerMetricRowModel{.stableId = "preview.profiler.hotspot.render-scene",
                                 .label = "RenderScene",
                                 .value = "200 us"},
    EditorProfilerMetricRowModel{.stableId = "preview.profiler.hotspot.build-visibility",
                                 .label = "BuildVisibility",
                                 .value = "169 us"},
    EditorProfilerMetricRowModel{
        .stableId = "preview.profiler.hotspot.ui-compose", .label = "UiCompose", .value = "138 us"},
    EditorProfilerMetricRowModel{.stableId = "preview.profiler.hotspot.job-wait",
                                 .label = "JobSystem::Wait",
                                 .value = "107 us"},
};

constexpr std::array<EditorProfilerMetricRowModel, 5> kGpuHotspots{
    EditorProfilerMetricRowModel{.stableId = "preview.profiler.hotspot.forward-pass",
                                 .label = "ForwardPass",
                                 .value = "231 us"},
    EditorProfilerMetricRowModel{.stableId = "preview.profiler.hotspot.post-process",
                                 .label = "PostProcess",
                                 .value = "200 us"},
    EditorProfilerMetricRowModel{.stableId = "preview.profiler.hotspot.ui-composite",
                                 .label = "UiComposite",
                                 .value = "169 us"},
    EditorProfilerMetricRowModel{.stableId = "preview.profiler.hotspot.shadow-atlas",
                                 .label = "ShadowAtlas",
                                 .value = "138 us"},
    EditorProfilerMetricRowModel{
        .stableId = "preview.profiler.hotspot.present", .label = "Present", .value = "107 us"},
};

constexpr std::array<EditorProfilerMetricRowModel, 5> kMemoryHotspots{
    EditorProfilerMetricRowModel{.stableId = "preview.profiler.hotspot.render-residency",
                                 .label = "Render Residency",
                                 .value = "812 MB"},
    EditorProfilerMetricRowModel{.stableId = "preview.profiler.hotspot.texture-pool",
                                 .label = "Texture Pool",
                                 .value = "695 MB"},
    EditorProfilerMetricRowModel{.stableId = "preview.profiler.hotspot.transient-heap",
                                 .label = "Transient Heap",
                                 .value = "578 MB"},
    EditorProfilerMetricRowModel{.stableId = "preview.profiler.hotspot.mesh-cache",
                                 .label = "Mesh Cache",
                                 .value = "461 MB"},
    EditorProfilerMetricRowModel{
        .stableId = "preview.profiler.hotspot.ui-atlas", .label = "UI Atlas", .value = "344 MB"},
};

constexpr std::array<EditorProfilerMetricRowModel, 5> kFrameTotals{
    EditorProfilerMetricRowModel{
        .stableId = "preview.profiler.total.frame", .label = "Frame", .value = "6.94 ms"},
    EditorProfilerMetricRowModel{
        .stableId = "preview.profiler.total.game", .label = "Game", .value = "2.31 ms"},
    EditorProfilerMetricRowModel{
        .stableId = "preview.profiler.total.render", .label = "Render", .value = "3.18 ms"},
    EditorProfilerMetricRowModel{
        .stableId = "preview.profiler.total.gpu", .label = "GPU", .value = "5.82 ms"},
    EditorProfilerMetricRowModel{
        .stableId = "preview.profiler.total.memory", .label = "Memory", .value = "3.18 GB"},
};

constexpr std::array<std::string_view, 4> kSessionBudgets{"Frame · 6.94 ms", "Game · 2.31 ms",
                                                          "Render · 3.18 ms", "GPU · 5.82 ms"};

[[nodiscard]] auto HotspotsForDomain(EditorProfilerDomain domain)
    -> std::span<const EditorProfilerMetricRowModel> {
    switch (domain) {
    case EditorProfilerDomain::Cpu:
        return kCpuHotspots;
    case EditorProfilerDomain::Gpu:
        return kGpuHotspots;
    case EditorProfilerDomain::Memory:
        return kMemoryHotspots;
    }
    return {};
}

[[nodiscard]] auto GraphTitle(EditorProfilerDomain domain) noexcept -> std::string_view {
    switch (domain) {
    case EditorProfilerDomain::Cpu:
        return "CPU FRAME TIME";
    case EditorProfilerDomain::Gpu:
        return "GPU FRAME TIME";
    case EditorProfilerDomain::Memory:
        return "MEMORY PRESSURE";
    }
    return {};
}

[[nodiscard]] auto GraphBudget(EditorProfilerDomain domain) noexcept -> std::string_view {
    return domain == EditorProfilerDomain::Memory ? "3.5 GB" : "16.67 ms";
}

[[nodiscard]] auto ValidatePreviewProfilerState(const EditorUiPreviewWorkspaceState& state)
    -> Result<void> {
    if (state.profilerDomain > static_cast<std::size_t>(EditorProfilerDomain::Memory) ||
        state.profilerTool >= kEditorProfilerWorkspaceToolCount ||
        state.profilerFrame < kFirstFrame || state.profilerFrame >= kFirstFrame + kFrameCount) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor preview profiler state is outside its supported domain",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto BuildEditorUiPreviewProfilerWorkspaceModel(const EditorUiPreviewWorkspaceState& state)
    -> Result<EditorProfilerWorkspaceModel> {
    auto stateValid = ValidatePreviewProfilerState(state);
    if (stateValid.IsErr()) {
        return Result<EditorProfilerWorkspaceModel>::Err(std::move(stateValid).TakeError());
    }
    const auto domain = static_cast<EditorProfilerDomain>(state.profilerDomain);
    EditorProfilerWorkspaceModel model{
        .domain = domain,
        .tool = static_cast<EditorProfilerWorkspaceTool>(state.profilerTool),
        .captureState = state.profilerCapturing ? EditorProfilerCaptureState::Capturing
                                                : EditorProfilerCaptureState::Captured,
        .selectedFrameId = state.profilerFrame,
        .target = "Editor",
        .captureWindow = "Latest 5 sec",
        .filterHint = "Filter markers...",
        .liveStatus = "LIVE · 144 Hz",
        .capturedStatus = "CAPTURED · 5 sec",
        .toolbarBudget = "FRAME BUDGET · 6.94 / 16.67 ms",
        .graphTitle = GraphTitle(domain),
        .graphBudget = GraphBudget(domain),
        .sessionBudgets = kSessionBudgets,
        .frames = FramesForDomain(domain),
        .lanes = kLanes,
        .hotspots = HotspotsForDomain(domain),
        .frameTotals = kFrameTotals,
    };
    auto valid = ValidateEditorProfilerWorkspaceModel(model);
    if (valid.IsErr()) {
        return Result<EditorProfilerWorkspaceModel>::Err(std::move(valid).TakeError());
    }
    return Result<EditorProfilerWorkspaceModel>::Ok(model);
}

auto ApplyEditorUiPreviewProfilerWorkspaceResult(EditorUiPreviewWorkspaceState& state,
                                                 const EditorProfilerWorkspaceResult& result)
    -> Result<void> {
    auto next = state;
    for (const EditorProfilerWorkspaceIntent& intent : result.intents) {
        if (const auto* domain = std::get_if<EditorSetProfilerDomainIntent>(&intent)) {
            if (!IsValidEditorProfilerDomain(domain->domain)) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Profiler workspace returned an invalid domain intent",
                                         ErrorSubsystem::Editor);
            }
            next.profilerDomain = static_cast<std::size_t>(domain->domain);
        } else if (const auto* tool = std::get_if<EditorSetProfilerWorkspaceToolIntent>(&intent)) {
            if (!IsValidEditorProfilerWorkspaceTool(tool->tool)) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Profiler workspace returned an invalid tool intent",
                                         ErrorSubsystem::Editor);
            }
            next.profilerTool = static_cast<std::size_t>(tool->tool);
        } else if (const auto* capture = std::get_if<EditorRequestProfilerCaptureIntent>(&intent)) {
            switch (capture->action) {
            case EditorProfilerCaptureAction::Start:
                if (next.profilerCapturing) {
                    return Result<void>::Err(
                        ErrorCode::InvalidState,
                        "Profiler workspace cannot start an already active capture",
                        ErrorSubsystem::Editor);
                }
                next.profilerCapturing = true;
                break;
            case EditorProfilerCaptureAction::Stop:
                if (!next.profilerCapturing) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Profiler workspace cannot stop an inactive capture",
                                             ErrorSubsystem::Editor);
                }
                next.profilerCapturing = false;
                break;
            default:
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Profiler workspace returned an invalid capture intent",
                                         ErrorSubsystem::Editor);
            }
        } else if (const auto* frame = std::get_if<EditorSelectProfilerFrameIntent>(&intent)) {
            if (frame->frameId < kFirstFrame || frame->frameId >= kFirstFrame + kFrameCount) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Profiler workspace returned an unknown frame intent",
                                         ErrorSubsystem::Editor);
            }
            next.profilerFrame = static_cast<std::size_t>(frame->frameId);
        } else {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Profiler workspace returned an unsupported intent",
                                     ErrorSubsystem::Editor);
        }
    }
    auto valid = ValidatePreviewProfilerState(next);
    if (valid.IsErr()) {
        return valid;
    }
    state = std::move(next);
    return Result<void>::Ok();
}

} // namespace duct::editor
