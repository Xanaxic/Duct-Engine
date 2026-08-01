#pragma once

#include "editor_ui_preview_scenarios.h"
#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>

namespace duct::editor {

/// App-local GPU capture seam for the dev-only Editor UI preview.
///
/// The capture is copied from the acquired presentation target after the UI pass. Readback is
/// completed only after the owning render path has drained submitted frames, so this helper never
/// relies on desktop/window capture behavior.
class EditorUiPreviewCapture final {
  public:
    [[nodiscard]] static auto
    Create(std::filesystem::path rawOutputPath, EditorUiPreviewScenario scenario,
           std::optional<std::filesystem::path> armFilePath = std::nullopt)
        -> Result<std::unique_ptr<EditorUiPreviewCapture>>;

    EditorUiPreviewCapture(const EditorUiPreviewCapture&) = delete;
    auto operator=(const EditorUiPreviewCapture&) -> EditorUiPreviewCapture& = delete;

    [[nodiscard]] auto AppendCapturePass(rhi::RHIDevice& device,
                                         frame_graph::FrameGraphBuilder& builder,
                                         frame_graph::ResourceHandle presentationResource,
                                         rhi::PresentationTargetHandle presentationTarget,
                                         const rhi::PresentationTargetInfo& presentationInfo)
        -> Result<void>;

    void NotifyPresentSucceeded() noexcept;

    [[nodiscard]] auto NeedsReadback() const noexcept -> bool;
    [[nodiscard]] auto CompleteReadback(rhi::RHIDevice& device) -> Result<void>;
    void Shutdown(rhi::RHIDevice& device) noexcept;

  private:
    EditorUiPreviewCapture(std::filesystem::path rawOutputPath, EditorUiPreviewScenario scenario,
                           std::optional<std::filesystem::path> armFilePath);

    [[nodiscard]] auto IsArmed() const -> Result<bool>;
    [[nodiscard]] auto EnsureResources(rhi::RHIDevice& device,
                                       const rhi::PresentationTargetInfo& presentationInfo)
        -> Result<void>;

    std::filesystem::path rawOutputPath_;
    EditorUiPreviewScenario scenario_ = EditorUiPreviewScenario::SceneDefault;
    std::optional<std::filesystem::path> armFilePath_;
    rhi::TextureHandle snapshotTexture_{};
    rhi::BufferHandle readbackBuffer_{};
    std::uint32_t width_ = 0;
    std::uint32_t height_ = 0;
    std::uint32_t rowTexels_ = 0;
    rhi::Format format_ = rhi::Format::Undefined;
    std::uint64_t presentedFrameCount_ = 0;
    std::optional<std::uint64_t> armObservedPresentedFrame_;
    std::uint64_t capturedFrame_ = 0;
    bool captureScheduled_ = false;
    bool readbackPending_ = false;
    bool complete_ = false;
};

} // namespace duct::editor
