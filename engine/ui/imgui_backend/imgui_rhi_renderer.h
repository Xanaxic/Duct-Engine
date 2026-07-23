#pragma once

// ImGuiRhiRenderer — self-written Dear ImGui rendering backend on top of the
// Duct RHI abstraction.  It owns the ImGui graphics pipeline and per-frame-slot
// vertex/index buffers, and records draw commands into an RHI command list.
//
// It never touches Vulkan or SDL directly; everything goes through
// engine/rendering/rhi/*.
//
// Per-frame design (spec §E1):
//   - Each frame slot (0..framesInFlight-1) owns an independent vertex buffer
//     and index buffer.  Writing the current slot's buffers never disturbs a
//     buffer an in-flight command list may still read.
//   - ImGui's interleaved ImDrawVert (pos: ImVec2, uv: ImVec2, col: ImU32) is
//     repacked on the CPU into the RHI vertex layout (pos Float32x2, uv
//     Float32x2, col Float32x4); ImDrawIdx (16-bit) is widened to uint32.  This
//     keeps us on RHI's currently-supported float vertex formats / 32-bit
//     indices without extending VertexFormat or IndexType in E1.
//   - Per draw command: SetScissor + SetBindGroup (resolved through the
//     texture registry for the current frame slot) + PushConstants
//     (scale + translate) + DrawIndexed.

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

struct ImDrawData;

namespace duct::rhi {
class RHIDevice;
class RHICommandList;
} // namespace duct::rhi

namespace duct::imgui_backend {

class ImGuiTextureRegistry;

class ImGuiRhiRenderer {
  public:
    ImGuiRhiRenderer() noexcept = default;
    ~ImGuiRhiRenderer();

    ImGuiRhiRenderer(const ImGuiRhiRenderer&) = delete;
    auto operator=(const ImGuiRhiRenderer&) -> ImGuiRhiRenderer& = delete;
    ImGuiRhiRenderer(ImGuiRhiRenderer&&) = delete;
    auto operator=(ImGuiRhiRenderer&&) -> ImGuiRhiRenderer& = delete;

    // Create the pipeline from the backend-specific ui.imgui ShaderPackage,
    // pipeline
    // layout (one combined-image-sampler bind group + push constants), and
    // the per-frame-slot buffer slots.  `registry` must already be initialized
    // and supplies the shared bind group layout; `colorFormat` is the target
    // attachment format.  `framesInFlight` fixes the number of buffer slots.
    [[nodiscard]] auto Initialize(rhi::RHIDevice& device, ImGuiTextureRegistry& registry,
                                  const std::string& shaderDir, rhi::Format colorFormat,
                                  std::uint32_t framesInFlight) -> Result<void>;

    // Record ImGui draw data into `commandList` (which must already be inside a
    // BeginRendering scope).  `frameSlot` selects this frame's buffers; the
    // texture registry resolves each ImTextureID's bind group for the same
    // slot.  Repacks vertices/indices into the current slot's buffers, growing
    // them if needed (growth replaces only the current safe slot's allocation).
    [[nodiscard]] auto Render(rhi::RHICommandList& commandList, const ImDrawData* drawData,
                              std::uint32_t frameSlot, std::uint64_t renderFrameSerial)
        -> Result<void>;

    struct ViewportDrawData {
        const ImDrawData* drawData = nullptr;
        rhi::Format colorFormat = rhi::Format::Undefined;
    };

    struct PreparedBatchToken {
        std::uint64_t serial = 0;

        [[nodiscard]] constexpr bool IsValid() const noexcept { return serial != 0; }
        friend constexpr auto operator==(PreparedBatchToken, PreparedBatchToken) noexcept
            -> bool = default;
    };

    // Repack every viewport into one aggregate vertex/index upload. The token
    // then renders individual viewport slices into their already-active target
    // rendering scopes on the same command list/submission.
    [[nodiscard]] auto PrepareBatch(std::span<const ViewportDrawData> viewports,
                                    std::uint32_t frameSlot, std::uint64_t renderFrameSerial)
        -> Result<PreparedBatchToken>;
    [[nodiscard]] auto RenderPreparedViewport(rhi::RHICommandList& commandList,
                                              PreparedBatchToken token, std::size_t viewportIndex)
        -> Result<void>;
    [[nodiscard]] auto FinishPreparedBatch(PreparedBatchToken token) -> Result<void>;

    // Buffer growth happens while the presentation batch is active. Old per-slot buffers are
    // therefore queued and destroyed from the next pre-batch UI frame safe point.
    void CollectDeferredBuffersAtSafePoint() noexcept;

    void Shutdown() noexcept;

    // ── Test seam ────────────────────────────────────────────────────────────
    // Vertex stride of the repacked RHI vertex (pos2 + uv2 + col4 floats).
    static constexpr std::uint32_t kVertexStride = 8 * sizeof(float); // 32 bytes

    // Repacked vertex layout, exposed for unit tests.
    struct Vertex {
        float posX, posY;
        float u, v;
        float r, g, b, a;
    };

    // Push-constant block: orthographic scale + translate (matches imgui.vert.glsl).
    struct PushConstantBlock {
        float scaleX, scaleY;
        float translateX, translateY;
    };

    // Convert a packed ImU32 RGBA color (ImGui's IM_COL32 layout: 0xAABBGGRR)
    // into 4 normalized floats.  Exposed for unit tests.
    static void UnpackColor(std::uint32_t packed, float& r, float& g, float& b, float& a) noexcept;

  private:
    struct FrameBuffers {
        rhi::BufferHandle vertexBuffer{};
        rhi::BufferHandle indexBuffer{};
        std::uint64_t vertexCapacityBytes = 0;
        std::uint64_t indexCapacityBytes = 0;
    };

    struct DrawEntry {
        ui_runtime::UiTextureHandle texture{};
        rhi::ScissorRect scissor{};
        std::uint32_t indexCount = 0;
        std::uint32_t firstIndex = 0;
        std::int32_t vertexOffset = 0;
    };

    struct PreparedViewport {
        rhi::Format colorFormat = rhi::Format::Undefined;
        float displayPosX = 0.0F;
        float displayPosY = 0.0F;
        float displayWidth = 0.0F;
        float displayHeight = 0.0F;
        float framebufferWidth = 0.0F;
        float framebufferHeight = 0.0F;
        std::size_t firstDraw = 0;
        std::size_t drawCount = 0;
    };

    struct PipelineRecord {
        rhi::Format format = rhi::Format::Undefined;
        rhi::PipelineHandle pipeline{};
    };

    // Ensure the current slot's buffers can hold the given byte counts, growing
    // (recreating) only that slot's buffers if necessary.
    [[nodiscard]] auto EnsureBuffers(std::uint32_t frameSlot, std::uint64_t vertexBytes,
                                     std::uint64_t indexBytes) -> Result<void>;
    [[nodiscard]] auto EnsurePipeline(rhi::Format colorFormat) -> Result<rhi::PipelineHandle>;

    rhi::RHIDevice* device_ = nullptr;
    ImGuiTextureRegistry* registry_ = nullptr;
    rhi::ShaderHandle vertShader_{};
    rhi::ShaderHandle fragShader_{};
    rhi::PipelineHandle pipelineLayout_{};
    rhi::PipelineHandle pipeline_{};
    rhi::Format primaryColorFormat_ = rhi::Format::Undefined;
    std::vector<PipelineRecord> additionalPipelines_{};
    std::vector<FrameBuffers> frames_{};
    std::vector<rhi::BufferHandle> deferredBuffers_{};
    std::uint32_t framesInFlight_ = 0;

    // Scratch CPU buffers reused across frames for repacking.
    std::vector<Vertex> vertexScratch_{};
    std::vector<std::uint32_t> indexScratch_{};
    std::vector<DrawEntry> preparedDraws_{};
    std::vector<PreparedViewport> preparedViewports_{};
    PreparedBatchToken preparedBatch_{};
    std::uint32_t preparedFrameSlot_ = 0;
    std::uint64_t preparedRenderFrameSerial_ = 0;
    std::uint64_t nextPreparedBatchSerial_ = 1;
};

} // namespace duct::imgui_backend
