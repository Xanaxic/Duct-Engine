#include "editor-app/app/product/editor_texture_thumbnail.h"
#include "editor-app/app/render/editor_thumbnail_render_pass.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "tests/shared/rendering/presentation_clear_frame.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <vector>

namespace {
using namespace duct;
using namespace duct::rhi;

class EditorThumbnailGpu : public testing::TestWithParam<Backend> {
  protected:
    void SetUp() override {
        auto platform = platform::Platform::Create({.appName = "Editor thumbnail rendering"});
        ASSERT_TRUE(platform.IsOk()) << FormatError(platform.GetError());
        platform_.emplace(std::move(platform).Unwrap());
        auto window = platform_->CreateWindow(
            {.title = "Editor thumbnail rendering",
             .width = 64,
             .height = 64,
             .surfaceIntent = GetParam() == Backend::Vulkan
                                  ? platform::WindowSurfaceIntent::VulkanSurface
                                  : platform::WindowSurfaceIntent::NativeHandleOnly,
             .initialVisibility = platform::WindowInitialVisibility::Deferred});
        ASSERT_TRUE(window.IsOk()) << FormatError(window.GetError());
        window_.emplace(std::move(window).Unwrap());
        Config config;
        config.preferredBackend = GetParam();
        config.validationPolicy = ValidationPolicy::Required;
        auto created = CreateDevice(config, *window_);
        ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
        auto result = std::move(created).Unwrap();
        target_ = result.primaryPresentationTarget;
        device_ = std::move(result.device);
        diagnostics_.Arm(*device_, GetParam());
    }

    void TearDown() override {
        if (!device_)
            return;
        if (batch_) {
            auto aborted = device_->AbortPresentationBatch(std::move(*batch_));
            EXPECT_TRUE(aborted.IsOk()) << FormatError(aborted.GetError());
            batch_.reset();
        }
        device_->WaitIdle(); // Only the GPU test may block for readback and retirement.
        plane_.ShutdownAfterDrain(device_->IsDeviceLost());
        atlasPass_.ShutdownAfterDrain(device_->IsDeviceLost());
        for (auto texture : textures_)
            device_->DestroyTexture(texture);
        for (auto buffer : buffers_)
            device_->DestroyBuffer(buffer);
        device_->WaitIdle();
        EXPECT_FALSE(device_->CaptureResourceLeakReport().HasLeaks());
        device_.reset();
    }

    auto Buffer(std::size_t bytes, MemoryUsage memory) -> BufferHandle {
        auto created = device_->CreateBuffer({.size = bytes,
                                              .usage = memory == MemoryUsage::CpuToGpu
                                                           ? BufferUsage::TransferSrc
                                                           : BufferUsage::TransferDst,
                                              .memoryUsage = memory});
        EXPECT_TRUE(created.IsOk()) << FormatError(created.GetError());
        if (created.IsErr())
            return {};
        buffers_.push_back(created.Unwrap());
        return created.Unwrap();
    }

    auto Texture(std::uint32_t size, Format format, std::array<std::byte, 4> pixel = {})
        -> TextureHandle {
        const auto pitch = std::max<std::uint64_t>(
            size * 4, device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
        std::vector<std::byte> bytes(pitch * size);
        for (std::size_t y = 0; y < size; ++y)
            for (std::size_t x = 0; x < size; ++x)
                std::copy(pixel.begin(), pixel.end(), bytes.begin() + y * pitch + x * 4);
        auto created = device_->CreateTexture(
            {.width = size, .height = size, .format = format, .usage = kUsage});
        EXPECT_TRUE(created.IsOk()) << FormatError(created.GetError());
        if (created.IsErr())
            return {};
        textures_.push_back(created.Unwrap());
        auto staging = Buffer(bytes.size(), MemoryUsage::CpuToGpu);
        EXPECT_TRUE(device_->WriteBuffer(staging, 0, bytes).IsOk());
        auto initialized =
            device_->CopyBufferToTexture(staging, created.Unwrap(),
                                         {.bufferRowLength = static_cast<std::uint32_t>(pitch / 4),
                                          .width = size,
                                          .height = size});
        EXPECT_TRUE(initialized.IsOk()) << FormatError(initialized.GetError());
        return created.Unwrap();
    }

    static constexpr auto kUsage = TextureUsage::Sampled | TextureUsage::TransferSrc |
                                   TextureUsage::TransferDst | TextureUsage::ColorAttachment;
    std::optional<platform::Platform> platform_;
    std::optional<platform::Window> window_;
    tests::rendering::RequiredValidationDiagnosticsGuard diagnostics_;
    std::unique_ptr<Device> device_;
    PresentationTargetHandle target_;
    std::optional<PresentationBatch> batch_;
    std::vector<TextureHandle> textures_;
    std::vector<BufferHandle> buffers_;
    editor::ThumbnailRenderPass plane_;
    editor::ThumbnailRenderPass atlasPass_;
};

TEST_P(EditorThumbnailGpu, RendersColoredPlaneIntoOneSrgbCellWithoutChangingOtherPixels) {
    namespace fg = frame_graph;
    constexpr auto size = editor::kThumbnailAtlasExtent;
    constexpr auto cellSize = editor::kThumbnailExtent;
    constexpr std::size_t cell = 17;
    const std::array pixel{std::byte{64}, std::byte{128}, std::byte{192}, std::byte{255}};
    const auto source = Texture(1, Format::R8G8B8A8_UNorm, pixel);
    const auto preview = Texture(cellSize, Format::R8G8B8A8_UNorm);
    const auto atlas = Texture(size, Format::R8G8B8A8_SRGB);
    ASSERT_TRUE(source.IsValid() && preview.IsValid() && atlas.IsValid());
    auto library = shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk()) << FormatError(library.GetError());
    auto begun = tests::rendering::BeginPresentationFrame(*device_, target_);
    ASSERT_TRUE(begun.IsOk()) << FormatError(begun.GetError());
    auto active = std::move(begun).Unwrap();
    batch_.emplace(std::move(active.batch));
    ASSERT_TRUE(plane_
                    .Initialize(*device_, library.Unwrap(), active.frame.framesInFlight,
                                Format::R8G8B8A8_UNorm)
                    .IsOk());
    ASSERT_TRUE(
        atlasPass_.Initialize(*device_, library.Unwrap(), active.frame.framesInFlight).IsOk());
    auto command = device_->BeginCommandList();
    ASSERT_TRUE(command.IsOk()) << FormatError(command.GetError());
    auto& commands = *command.Unwrap();
    ASSERT_TRUE(commands.Begin().IsOk());
    fg::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto import = [&](fg::Builder& destination, const char* name, TextureHandle texture,
                            std::uint32_t extent, Format format) {
        return destination.ImportTexture(
            name, texture,
            {.width = extent,
             .height = extent,
             .usage = kUsage,
             .format = format,
             .initialState = ResourceState::ShaderRead,
             .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
             .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
             .outputKind = fg::FrameOutputKind::Offscreen,
             .outputPolicy = fg::FrameOutputPolicy::SameFrame});
    };
    fg::Graph planeGraph;
    auto& planeBuilder = planeGraph.GetBuilder();
    const auto sourceGraph = import(planeBuilder, "solid_color", source, 1, Format::R8G8B8A8_UNorm);
    const auto planeOutput =
        import(planeBuilder, "plane", preview, cellSize, Format::R8G8B8A8_UNorm);
    bool planeRecorded = false;
    bool atlasRecorded = false;
    auto plane = plane_.Build(planeBuilder, sourceGraph, source, planeOutput, active.frame, 0,
                              planeRecorded, cellSize);
    ASSERT_TRUE(plane.IsOk()) << FormatError(plane.GetError());
    ASSERT_TRUE(planeBuilder
                    .BeginPass("publish_plane", fg::PassType::Graphics,
                               [](fg::ExecuteContext&) { return Result<void>::Ok(); },
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(planeBuilder
                    .Read(planeOutput, ResourceState::ShaderRead,
                          fg::FrameAccessStage::FragmentShader, fg::FrameQueueIntent::Graphics)
                    .IsOk());
    auto planeCompiled = planeGraph.Compile();
    ASSERT_TRUE(planeCompiled.IsOk()) << FormatError(planeCompiled.GetError());
    auto planeExecuted = planeGraph.Execute(*device_, commands, {});
    ASSERT_TRUE(planeExecuted.IsOk()) << FormatError(planeExecuted.GetError());
    const auto previewGraph = import(builder, "preview", preview, cellSize, Format::R8G8B8A8_UNorm);
    const auto atlasGraph = import(builder, "atlas", atlas, size, Format::R8G8B8A8_SRGB);
    auto sampled = atlasPass_.Build(builder, previewGraph, preview, atlasGraph, active.frame, cell,
                                    atlasRecorded, size);
    ASSERT_TRUE(sampled.IsOk()) << FormatError(sampled.GetError());
    ASSERT_TRUE(builder
                    .BeginPass("ui_reads_atlas", fg::PassType::Graphics,
                               [](fg::ExecuteContext&) { return Result<void>::Ok(); },
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Read(atlasGraph, ResourceState::ShaderRead,
                          fg::FrameAccessStage::FragmentShader, fg::FrameQueueIntent::Graphics)
                    .IsOk());
    auto compiled = graph.Compile();
    ASSERT_TRUE(compiled.IsOk()) << FormatError(compiled.GetError());
    auto executed = graph.Execute(*device_, commands, {});
    ASSERT_TRUE(executed.IsOk()) << FormatError(executed.GetError());
    EXPECT_TRUE(planeRecorded);
    EXPECT_TRUE(atlasRecorded);
    RenderingInfo present;
    present.colorAttachment.target = {.kind = RenderingAttachmentTargetKind::PresentationTarget,
                                      .presentationTarget = target_};
    present.colorAttachment.format = active.acquired.front().info.colorFormat;
    present.colorAttachment.finalState = ResourceState::Present;
    present.renderWidth = active.acquired.front().info.width;
    present.renderHeight = active.acquired.front().info.height;
    ASSERT_TRUE(commands.BeginRendering(present).IsOk());
    ASSERT_TRUE(commands.EndRendering().IsOk());
    ASSERT_TRUE(commands.End().IsOk());
    auto submitted = tests::rendering::ConsumeSubmitAndPresentOutcome(
        device_->SubmitAndPresent(std::move(*batch_), commands));
    batch_.reset();
    ASSERT_TRUE(submitted.IsOk()) << FormatError(submitted.GetError());
    const auto pitch = std::max<std::uint64_t>(
        size * 4, device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
    std::vector<std::byte> bytes(pitch * size);
    const auto readback = Buffer(bytes.size(), MemoryUsage::GpuToCpu);
    auto copied = device_->CopyTextureToBuffer(
        atlas, readback,
        {.bufferRowLength = static_cast<std::uint32_t>(pitch / 4), .width = size, .height = size});
    ASSERT_TRUE(copied.IsOk()) << FormatError(copied.GetError());
    ASSERT_TRUE(device_->ReadBuffer(readback, 0, bytes).IsOk());
    const auto x0 = (cell % (size / cellSize)) * cellSize;
    const auto y0 = (cell / (size / cellSize)) * cellSize;
    for (std::size_t y = 0; y < size; ++y) {
        for (std::size_t x = 0; x < size; ++x) {
            const bool inside = x >= x0 && x < x0 + cellSize && y >= y0 && y < y0 + cellSize;
            for (std::size_t c = 0; c < 4; ++c) {
                const int raw = std::to_integer<int>(bytes[y * pitch + x * 4 + c]);
                if (!inside) {
                    ASSERT_EQ(raw, 0) << x << ',' << y << ',' << c;
                } else if (x == x0 + cellSize / 2 && y == y0 + cellSize / 2) {
                    const float encoded = float(raw) / 255;
                    const float linear = c == 3 ? encoded
                                         : encoded <= 0.04045F
                                             ? encoded / 12.92F
                                             : std::pow((encoded + .055F) / 1.055F, 2.4F);
                    EXPECT_NEAR(linear * 255, std::to_integer<int>(pixel[c]), 2) << c;
                }
            }
        }
    }
}

#if defined(DUCT_TEST_APPLICATION_D3D12_PRESENT_READY)
constexpr std::array kBackends{Backend::Vulkan, Backend::D3D12};
#else
constexpr std::array kBackends{Backend::Vulkan};
#endif
INSTANTIATE_TEST_SUITE_P(Backends, EditorThumbnailGpu, testing::ValuesIn(kBackends));
} // namespace
