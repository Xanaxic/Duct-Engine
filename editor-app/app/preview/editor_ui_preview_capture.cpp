#include "editor_ui_preview_capture.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/rhi/rhi_command_list.h"

#include <cstddef>
#include <fstream>
#include <iostream>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {

constexpr std::uint64_t kCaptureSettlePresentedFrames = 3;
constexpr std::uint32_t kBytesPerPixel = 4;
constexpr std::uint32_t kD3D12TextureRowPitchAlignment = 256;

[[nodiscard]] auto IsSupportedCaptureFormat(rhi::Format format) noexcept -> bool {
    switch (format) {
    case rhi::Format::B8G8R8A8_UNorm:
    case rhi::Format::B8G8R8A8_SRGB:
    case rhi::Format::R8G8B8A8_UNorm:
    case rhi::Format::R8G8B8A8_SRGB:
        return true;
    default:
        return false;
    }
}

[[nodiscard]] auto CaptureFormatId(rhi::Format format) noexcept -> const char* {
    switch (format) {
    case rhi::Format::B8G8R8A8_UNorm:
        return "bgra8-unorm";
    case rhi::Format::B8G8R8A8_SRGB:
        return "bgra8-srgb";
    case rhi::Format::R8G8B8A8_UNorm:
        return "rgba8-unorm";
    case rhi::Format::R8G8B8A8_SRGB:
        return "rgba8-srgb";
    default:
        return "unsupported";
    }
}

[[nodiscard]] auto ResolveReadbackRowTexels(rhi::Backend backend, std::uint32_t width)
    -> std::uint32_t {
    if (backend != rhi::Backend::D3D12) {
        return width;
    }
    const std::uint32_t rowBytes = width * kBytesPerPixel;
    const std::uint32_t alignedRowBytes =
        (rowBytes + kD3D12TextureRowPitchAlignment - 1) & ~(kD3D12TextureRowPitchAlignment - 1);
    return alignedRowBytes / kBytesPerPixel;
}

} // namespace

EditorUiPreviewCapture::EditorUiPreviewCapture(std::filesystem::path rawOutputPath,
                                               EditorUiPreviewScenario scenario,
                                               std::optional<std::filesystem::path> armFilePath)
    : rawOutputPath_(std::move(rawOutputPath)), scenario_(scenario),
      armFilePath_(std::move(armFilePath)) {}

auto EditorUiPreviewCapture::Create(std::filesystem::path rawOutputPath,
                                    EditorUiPreviewScenario scenario,
                                    std::optional<std::filesystem::path> armFilePath)
    -> Result<std::unique_ptr<EditorUiPreviewCapture>> {
    if (rawOutputPath.empty()) {
        return Result<std::unique_ptr<EditorUiPreviewCapture>>::Err(
            ErrorCode::InvalidPath, "Editor UI capture output path must not be empty",
            ErrorSubsystem::Editor);
    }
    if (armFilePath.has_value() && armFilePath->empty()) {
        return Result<std::unique_ptr<EditorUiPreviewCapture>>::Err(
            ErrorCode::InvalidPath, "Editor UI capture arm file path must not be empty",
            ErrorSubsystem::Editor);
    }
    if (EditorUiPreviewScenarioId(scenario).empty()) {
        return Result<std::unique_ptr<EditorUiPreviewCapture>>::Err(
            ErrorCode::InvalidData, "Editor UI capture scenario is unsupported",
            ErrorSubsystem::Editor);
    }
    return Result<std::unique_ptr<EditorUiPreviewCapture>>::Ok(
        std::unique_ptr<EditorUiPreviewCapture>(new EditorUiPreviewCapture(
            std::move(rawOutputPath), scenario, std::move(armFilePath))));
}

auto EditorUiPreviewCapture::IsArmed() const -> Result<bool> {
    if (!armFilePath_.has_value()) {
        return Result<bool>::Ok(true);
    }
    std::error_code error;
    const bool exists = std::filesystem::exists(*armFilePath_, error);
    if (error) {
        return Result<bool>::Err(ErrorCode::InvalidPath,
                                 "Editor UI capture arm file query failed: " + error.message(),
                                 ErrorSubsystem::Editor);
    }
    return Result<bool>::Ok(exists);
}

auto EditorUiPreviewCapture::EnsureResources(rhi::RHIDevice& device,
                                             const rhi::PresentationTargetInfo& presentationInfo)
    -> Result<void> {
    if (snapshotTexture_.IsValid() || readbackBuffer_.IsValid()) {
        if (width_ != presentationInfo.width || height_ != presentationInfo.height ||
            format_ != presentationInfo.colorFormat) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Editor UI capture presentation target changed after capture "
                                     "resources were created",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (presentationInfo.width == 0 || presentationInfo.height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor UI capture requires a non-zero presentation extent",
                                 ErrorSubsystem::Editor);
    }
    if (!IsSupportedCaptureFormat(presentationInfo.colorFormat)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor UI capture requires an RGBA8 or BGRA8 target",
                                 ErrorSubsystem::Editor);
    }

    width_ = presentationInfo.width;
    height_ = presentationInfo.height;
    format_ = presentationInfo.colorFormat;
    rowTexels_ = ResolveReadbackRowTexels(device.GetBackend(), width_);

    auto texture = device.CreateTexture(rhi::TextureDesc{
        .width = width_,
        .height = height_,
        .format = format_,
        .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferSrc |
                 rhi::TextureUsage::TransferDst,
        .debugName = "EditorUiPreviewCaptureSnapshot",
    });
    if (texture.IsErr()) {
        return duct::PropagateError(std::move(texture).TakeError(),
                                    "Editor UI capture snapshot texture");
    }
    snapshotTexture_ = texture.Unwrap();

    const std::uint64_t readbackSize = static_cast<std::uint64_t>(rowTexels_) * height_ *
                                       static_cast<std::uint64_t>(kBytesPerPixel);
    auto buffer = device.CreateBuffer(rhi::BufferDesc{
        .size = readbackSize,
        .usage = rhi::BufferUsage::TransferDst,
        .memoryUsage = rhi::MemoryUsage::GpuToCpu,
        .debugName = "EditorUiPreviewCaptureReadback",
    });
    if (buffer.IsErr()) {
        device.DestroyTexture(snapshotTexture_);
        snapshotTexture_ = {};
        return duct::PropagateError(std::move(buffer).TakeError(),
                                    "Editor UI capture readback buffer");
    }
    readbackBuffer_ = buffer.Unwrap();
    return Result<void>::Ok();
}

auto EditorUiPreviewCapture::AppendCapturePass(rhi::RHIDevice& device,
                                               frame_graph::FrameGraphBuilder& builder,
                                               frame_graph::ResourceHandle presentationResource,
                                               rhi::PresentationTargetHandle presentationTarget,
                                               const rhi::PresentationTargetInfo& presentationInfo)
    -> Result<void> {
    auto armed = IsArmed();
    if (armed.IsErr()) {
        return Result<void>::Err(std::move(armed).TakeError());
    }
    if (complete_ || readbackPending_ || captureScheduled_ || !armed.Unwrap()) {
        return Result<void>::Ok();
    }
    if (!armObservedPresentedFrame_.has_value()) {
        armObservedPresentedFrame_ = presentedFrameCount_;
        return Result<void>::Ok();
    }
    if (presentedFrameCount_ < *armObservedPresentedFrame_ + kCaptureSettlePresentedFrames) {
        return Result<void>::Ok();
    }

    auto resources = EnsureResources(device, presentationInfo);
    if (resources.IsErr()) {
        return resources;
    }

    const auto snapshotResource = builder.ImportTexture(
        "editor_ui_preview.capture_snapshot", snapshotTexture_,
        frame_graph::FrameGraphTextureDesc{
            .width = width_,
            .height = height_,
            .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferSrc |
                     rhi::TextureUsage::TransferDst,
            .format = format_,
            .initialState = rhi::ResourceState::Undefined,
            .discardContentsBeforeFirstWrite = true,
            .debugName = "EditorUiPreviewCaptureSnapshot",
            .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
            .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
            .outputKind = frame_graph::FrameOutputKind::Offscreen,
            .outputPolicy = frame_graph::FrameOutputPolicy::SameFrame,
        });

    auto pass = builder.BeginPass(
        "editor_ui_preview.capture", frame_graph::PassType::Copy,
        [presentationTarget, snapshot = snapshotTexture_, width = width_,
         height = height_](frame_graph::ExecuteContext& context) -> Result<void> {
            return context.commandList.CopyTextureRegion(
                rhi::RenderingAttachmentTarget{
                    .kind = rhi::RenderingAttachmentTargetKind::PresentationTarget,
                    .presentationTarget = presentationTarget,
                },
                snapshot, rhi::TextureCopyRegion{.width = width, .height = height, .depth = 1});
        },
        {.hasSideEffects = true});
    if (pass.IsErr()) {
        return duct::PropagateError(std::move(pass).TakeError(),
                                    "Editor UI capture frame-graph pass");
    }
    auto source = builder.Read(presentationResource, rhi::ResourceState::CopySrc,
                               frame_graph::FrameAccessStage::Transfer,
                               frame_graph::FrameQueueIntent::Graphics);
    if (source.IsErr()) {
        return duct::PropagateError(std::move(source).TakeError(),
                                    "Editor UI capture presentation source");
    }
    auto destination = builder.Write(snapshotResource, rhi::ResourceState::CopyDst,
                                     frame_graph::FrameAccessStage::Transfer,
                                     frame_graph::FrameQueueIntent::Graphics);
    if (destination.IsErr()) {
        return duct::PropagateError(std::move(destination).TakeError(),
                                    "Editor UI capture snapshot destination");
    }
    captureScheduled_ = true;
    return Result<void>::Ok();
}

void EditorUiPreviewCapture::NotifyPresentSucceeded() noexcept {
    ++presentedFrameCount_;
    if (captureScheduled_) {
        capturedFrame_ = presentedFrameCount_;
        captureScheduled_ = false;
        readbackPending_ = true;
    }
}

auto EditorUiPreviewCapture::NeedsReadback() const noexcept -> bool {
    return readbackPending_;
}

auto EditorUiPreviewCapture::CompleteReadback(rhi::RHIDevice& device) -> Result<void> {
    if (!readbackPending_) {
        return Result<void>::Ok();
    }
    const std::uint64_t readbackSize = static_cast<std::uint64_t>(rowTexels_) * height_ *
                                       static_cast<std::uint64_t>(kBytesPerPixel);
    const rhi::BufferTextureCopyRegion region{
        .bufferRowLength = rowTexels_,
        .width = width_,
        .height = height_,
        .depth = 1,
    };
    auto copy = device.CopyTextureToBuffer(snapshotTexture_, readbackBuffer_, region);
    if (copy.IsErr()) {
        return duct::PropagateError(std::move(copy).TakeError(),
                                    "Editor UI capture texture readback copy");
    }

    std::vector<std::byte> pixels(static_cast<std::size_t>(readbackSize));
    auto read = device.ReadBuffer(readbackBuffer_, 0, std::span<std::byte>(pixels));
    if (read.IsErr()) {
        return duct::PropagateError(std::move(read).TakeError(),
                                    "Editor UI capture readback mapping");
    }

    std::error_code directoryError;
    const auto parent = rawOutputPath_.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, directoryError);
    }
    if (directoryError) {
        return Result<void>::Err(ErrorCode::PermissionDenied,
                                 "Editor UI capture output directory creation failed: " +
                                     directoryError.message(),
                                 ErrorSubsystem::Editor);
    }
    std::ofstream output(rawOutputPath_, std::ios::binary | std::ios::trunc);
    if (!output.is_open()) {
        return Result<void>::Err(ErrorCode::PermissionDenied,
                                 "Editor UI capture raw output could not be opened",
                                 ErrorSubsystem::Editor);
    }
    output.write(reinterpret_cast<const char*>(pixels.data()),
                 static_cast<std::streamsize>(pixels.size()));
    output.close();
    if (!output) {
        return Result<void>::Err(ErrorCode::Unknown, "Editor UI capture raw output write failed",
                                 ErrorSubsystem::Editor);
    }

    readbackPending_ = false;
    complete_ = true;
    std::cout << "DUCT_EDITOR_VISUAL_CAPTURE_READY version=1 frame=" << capturedFrame_
              << " scenario=" << EditorUiPreviewScenarioId(scenario_) << " width=" << width_
              << " height=" << height_ << " rowTexels=" << rowTexels_
              << " format=" << CaptureFormatId(format_) << '\n'
              << std::flush;
    return Result<void>::Ok();
}

void EditorUiPreviewCapture::Shutdown(rhi::RHIDevice& device) noexcept {
    if (readbackBuffer_.IsValid()) {
        device.DestroyBuffer(readbackBuffer_);
        readbackBuffer_ = {};
    }
    if (snapshotTexture_.IsValid()) {
        device.DestroyTexture(snapshotTexture_);
        snapshotTexture_ = {};
    }
}

} // namespace duct::editor
