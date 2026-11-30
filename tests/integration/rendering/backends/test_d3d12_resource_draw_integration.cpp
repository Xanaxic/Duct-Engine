// Integration test: D3D12 public resource lifecycle through the RHI factory path.

#include "engine/core/error/error_code.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "tests/shared/rendering/presentation_clear_frame.h"
#include "tests/shared/rendering/recording_command_list.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"

#include <gtest/gtest.h>

#ifdef CreateWindow
#undef CreateWindow
#endif

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

template <typename ResultT> void PrintResultError(const char* operation, const ResultT& result) {
    std::printf("[ERROR] %s failed: %.*s\n", operation,
                static_cast<int>(result.GetError().Message().size()),
                result.GetError().Message().data());
}

struct LiveD3D12Device {
    duct::platform::Platform platform;
    duct::platform::Window window;
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validationDiagnostics;
    std::unique_ptr<duct::rhi::Device> device;
    duct::rhi::PresentationTargetHandle primaryPresentationTarget{};
};

class PresentationBatchAbortGuard final {
  public:
    PresentationBatchAbortGuard(duct::rhi::Device& device,
                                duct::rhi::PresentationBatch& batch) noexcept
        : device_(&device), batch_(&batch) {}

    ~PresentationBatchAbortGuard() {
        if (batch_ == nullptr || !batch_->IsValid()) {
            return;
        }
        auto abort = device_->AbortPresentationBatch(std::move(*batch_));
        if (abort.IsErr()) {
            ADD_FAILURE() << "AbortPresentationBatch cleanup failed: "
                          << abort.GetError().Message();
        }
    }

    PresentationBatchAbortGuard(const PresentationBatchAbortGuard&) = delete;
    auto operator=(const PresentationBatchAbortGuard&) -> PresentationBatchAbortGuard& = delete;

  private:
    duct::rhi::Device* device_ = nullptr;
    duct::rhi::PresentationBatch* batch_ = nullptr;
};

[[nodiscard]] auto CreateLiveD3D12Device() -> duct::Result<LiveD3D12Device> {
    auto platformResult = duct::platform::Platform::Create(
        duct::platform::InitDesc{.appName = "Duct D3D12 Resource Draw Test"});
    if (platformResult.IsErr()) {
        return duct::Result<LiveD3D12Device>::Err(std::move(platformResult).TakeError());
    }
    auto platform = std::move(platformResult).Unwrap();

    auto windowResult = platform.CreateWindow(duct::platform::WindowDesc{
        .title = "Duct D3D12 Resource Draw Test",
        .width = 64,
        .height = 64,
        .vsync = duct::platform::VsyncMode::Off,
        .resizable = false,
        .highDpi = false,
        .surfaceIntent = duct::platform::WindowSurfaceIntent::NativeHandleOnly,
    });
    if (windowResult.IsErr()) {
        return duct::Result<LiveD3D12Device>::Err(std::move(windowResult).TakeError());
    }
    auto window = std::move(windowResult).Unwrap();

    duct::rhi::Config config{};
    config.preferredBackend = duct::rhi::Backend::D3D12;
    config.validationPolicy = duct::tests::rendering::kRequiredGpuValidationPolicy;
    config.enableDebugLabels = true;
    config.maxFramesInFlight = 1;

    auto deviceResult = duct::rhi::CreateDevice(config, window);
    if (deviceResult.IsErr()) {
        return duct::Result<LiveD3D12Device>::Err(std::move(deviceResult).TakeError());
    }

    auto created = std::move(deviceResult).Unwrap();
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validationDiagnostics;
    validationDiagnostics.Arm(*created.device, duct::rhi::Backend::D3D12);
    return duct::Result<LiveD3D12Device>::Ok(LiveD3D12Device{
        .platform = std::move(platform),
        .window = std::move(window),
        .validationDiagnostics = std::move(validationDiagnostics),
        .device = std::move(created.device),
        .primaryPresentationTarget = created.primaryPresentationTarget,
    });
}

[[nodiscard]] auto FixturePath(const char* name) -> std::filesystem::path {
    return std::filesystem::path(DUCT_D3D12_FIXTURE_DIR) / name;
}

[[nodiscard]] auto ReadFixture(const char* name) -> std::vector<std::byte> {
    const std::filesystem::path path = FixturePath(name);
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        ADD_FAILURE() << "Failed to open fixture: " << path.string();
        return {};
    }

    const std::streamsize size = file.tellg();
    if (size < 0) {
        ADD_FAILURE() << "Failed to read fixture size: " << path.string();
        return {};
    }

    std::vector<std::byte> data(static_cast<std::size_t>(size));
    file.seekg(0, std::ios::beg);
    file.read(reinterpret_cast<char*>(data.data()), size);
    if (!file) {
        ADD_FAILURE() << "Failed to read fixture: " << path.string();
        return {};
    }
    return data;
}

[[nodiscard]] auto IsMissingDxCompiler(std::string_view message) -> bool {
    return message.find("dxcompiler.dll") != std::string_view::npos;
}

[[nodiscard]] auto MakeD3D12ShaderDesc(std::span<const std::byte> bytecode,
                                       duct::rhi::ShaderStage stage, const char* entryPoint,
                                       const char* debugName) -> duct::rhi::ShaderModuleDesc {
    return duct::rhi::ShaderModuleDesc{
        .format = duct::rhi::ShaderBytecodeFormat::Dxil,
        .stage = stage,
        .bytecode = bytecode,
        .entryPoint = entryPoint,
        .debugName = debugName,
    };
}

[[nodiscard]] auto MakeD3D12FixtureLayoutEntries()
    -> std::array<duct::rhi::BindGroupLayoutEntry, 2> {
    return {{
        duct::rhi::BindGroupLayoutEntry{
            .binding = 0,
            .type = duct::rhi::BindingType::UniformBuffer,
            .stages = duct::rhi::ShaderStageMask::Fragment,
            .count = 1,
        },
        duct::rhi::BindGroupLayoutEntry{
            .binding = 1,
            .type = duct::rhi::BindingType::CombinedImageSampler,
            .stages = duct::rhi::ShaderStageMask::Fragment,
            .count = 1,
        },
    }};
}

[[nodiscard]] auto MakeD3D12FixtureVertexBuffers()
    -> std::array<duct::rhi::VertexBufferLayoutDesc, 1> {
    static const std::array<duct::rhi::VertexAttributeDesc, 2> attributes{{
        duct::rhi::VertexAttributeDesc{
            .location = 0,
            .format = duct::rhi::VertexFormat::Float32x3,
            .offset = 0,
        },
        duct::rhi::VertexAttributeDesc{
            .location = 1,
            .format = duct::rhi::VertexFormat::Float32x2,
            .offset = 12,
        },
    }};
    return {{
        duct::rhi::VertexBufferLayoutDesc{
            .binding = 0,
            .stride = 20,
            .attributes = std::span<const duct::rhi::VertexAttributeDesc>(attributes),
        },
    }};
}

[[nodiscard]] auto
MakeBufferDesc(duct::rhi::MemoryUsage memoryUsage = duct::rhi::MemoryUsage::GpuOnly)
    -> duct::rhi::BufferDesc {
    return duct::rhi::BufferDesc{
        .size = 4096,
        .usage = duct::rhi::BufferUsage::Vertex | duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = memoryUsage,
        .debugName = "phase3 vertex buffer",
    };
}

[[nodiscard]] auto MakeTransferBufferDesc(std::uint64_t size, duct::rhi::BufferUsage usage,
                                          duct::rhi::MemoryUsage memoryUsage, const char* debugName)
    -> duct::rhi::BufferDesc {
    return duct::rhi::BufferDesc{
        .size = size,
        .usage = usage,
        .memoryUsage = memoryUsage,
        .debugName = debugName,
    };
}

[[nodiscard]] auto MakeUniformBufferDesc(std::uint64_t size = 256) -> duct::rhi::BufferDesc {
    return duct::rhi::BufferDesc{
        .size = size,
        .usage = duct::rhi::BufferUsage::Uniform | duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = duct::rhi::MemoryUsage::CpuToGpu,
        .debugName = "phase6 uniform buffer",
    };
}

[[nodiscard]] auto MakeTexture2DDesc() -> duct::rhi::TextureDesc {
    return duct::rhi::TextureDesc{
        .width = 16,
        .height = 16,
        .depth = 1,
        .mipLevels = 1,
        .arrayLayers = 1,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .dimension = duct::rhi::TextureDimension::Texture2D,
        .usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst,
        .samples = 1,
        .debugName = "phase3 texture2d",
    };
}

[[nodiscard]] auto MakeTransferTexture2DDesc(std::uint32_t width, std::uint32_t height,
                                             duct::rhi::Format format) -> duct::rhi::TextureDesc {
    return duct::rhi::TextureDesc{
        .width = width,
        .height = height,
        .depth = 1,
        .mipLevels = 1,
        .arrayLayers = 1,
        .format = format,
        .dimension = duct::rhi::TextureDimension::Texture2D,
        .usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferSrc |
                 duct::rhi::TextureUsage::TransferDst,
        .samples = 1,
        .debugName = "phase4 transfer texture2d",
    };
}

[[nodiscard]] auto
MakePresentationRenderingInfo(const duct::rhi::AcquiredPresentationTarget& acquired)
    -> duct::rhi::RenderingInfo {
    duct::rhi::RenderingInfo info{};
    info.colorAttachment.target.kind = duct::rhi::RenderingAttachmentTargetKind::PresentationTarget;
    info.colorAttachment.target.presentationTarget = acquired.target;
    info.colorAttachment.format = acquired.info.colorFormat;
    info.colorAttachment.loadOp = duct::rhi::LoadOp::Clear;
    info.colorAttachment.storeOp = duct::rhi::StoreOp::Store;
    info.colorAttachment.finalState = duct::rhi::ResourceState::Present;
    info.renderWidth = acquired.info.width;
    info.renderHeight = acquired.info.height;
    return info;
}

[[nodiscard]] auto MakePattern(std::size_t size, std::uint32_t seed = 17)
    -> std::vector<std::byte> {
    std::vector<std::byte> bytes(size);
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        bytes[index] = static_cast<std::byte>((index * 37u + seed) & 0xffu);
    }
    return bytes;
}

[[nodiscard]] auto AlignUp(std::uint64_t value, std::uint64_t alignment) noexcept -> std::uint64_t {
    const std::uint64_t remainder = value % alignment;
    return remainder == 0 ? value : value + (alignment - remainder);
}

[[nodiscard]] auto D3D12PaddedRowTexels(std::uint32_t width, std::uint32_t bytesPerPixel)
    -> std::uint32_t {
    const std::uint64_t tightRowBytes =
        static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(bytesPerPixel);
    return static_cast<std::uint32_t>(AlignUp(tightRowBytes, 256) / bytesPerPixel);
}

[[nodiscard]] auto MakePaddedPattern(std::uint32_t width, std::uint32_t height,
                                     std::uint32_t bytesPerPixel, std::uint32_t rowTexels,
                                     std::uint32_t seed) -> std::vector<std::byte> {
    const std::size_t rowBytes =
        static_cast<std::size_t>(rowTexels) * static_cast<std::size_t>(bytesPerPixel);
    const std::size_t tightRowBytes =
        static_cast<std::size_t>(width) * static_cast<std::size_t>(bytesPerPixel);
    std::vector<std::byte> bytes(rowBytes * static_cast<std::size_t>(height), std::byte{0xCD});
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::size_t rowOffset = static_cast<std::size_t>(y) * rowBytes;
        for (std::size_t x = 0; x < tightRowBytes; ++x) {
            bytes[rowOffset + x] =
                static_cast<std::byte>(((y + 1u) * 43u + x * 17u + seed) & 0xffu);
        }
    }
    return bytes;
}

[[nodiscard]] auto ExtractTightRows(std::span<const std::byte> padded, std::uint32_t width,
                                    std::uint32_t height, std::uint32_t bytesPerPixel,
                                    std::uint32_t rowTexels) -> std::vector<std::byte> {
    const std::size_t rowBytes =
        static_cast<std::size_t>(rowTexels) * static_cast<std::size_t>(bytesPerPixel);
    const std::size_t tightRowBytes =
        static_cast<std::size_t>(width) * static_cast<std::size_t>(bytesPerPixel);
    std::vector<std::byte> tight;
    tight.reserve(tightRowBytes * static_cast<std::size_t>(height));
    for (std::uint32_t y = 0; y < height; ++y) {
        const auto* row = padded.data() + static_cast<std::size_t>(y) * rowBytes;
        tight.insert(tight.end(), row, row + tightRowBytes);
    }
    return tight;
}

[[nodiscard]] auto MakeTextureCubeDesc() -> duct::rhi::TextureDesc {
    duct::rhi::TextureDesc desc = MakeTexture2DDesc();
    desc.arrayLayers = 6;
    desc.dimension = duct::rhi::TextureDimension::TextureCube;
    desc.debugName = "phase3 texture cube";
    return desc;
}

[[nodiscard]] auto MakeBackingDesc(const duct::rhi::PlacedResourceRequirements& requirements,
                                   duct::rhi::PlacedResourceKind allowedKinds)
    -> duct::Result<duct::rhi::BackingBlockDesc> {
    auto backing = duct::rhi::MakeBackingBlockDesc(requirements, 65536, "phase3 backing block");
    if (backing.IsErr()) {
        return backing;
    }
    duct::rhi::BackingBlockDesc desc = backing.Unwrap();
    desc.allowedResourceKinds = allowedKinds;
    auto validation = duct::rhi::Validate(desc);
    if (validation.IsErr()) {
        return duct::Result<duct::rhi::BackingBlockDesc>::Err(std::move(validation).TakeError());
    }
    return duct::Result<duct::rhi::BackingBlockDesc>::Ok(desc);
}

} // namespace

TEST(D3D12ResourceDrawIntegration, PublicCommandListRejectsIllegalOrdering) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    auto& live = setup.Unwrap();
    auto& device = *live.device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    auto noFrameCommandList = device.BeginCommandList();
    ASSERT_TRUE(noFrameCommandList.IsErr());
    EXPECT_EQ(noFrameCommandList.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_NE(noFrameCommandList.GetError().Message().find("active presentation batch"),
              std::string_view::npos);

    auto beginFrame =
        duct::tests::rendering::BeginPresentationFrame(device, live.primaryPresentationTarget);
    ASSERT_TRUE(beginFrame.IsOk()) << beginFrame.GetError().Message();
    auto active = std::move(beginFrame).Unwrap();

    auto repeatedBeginFrame =
        duct::tests::rendering::BeginPresentationFrame(device, live.primaryPresentationTarget);
    ASSERT_TRUE(repeatedBeginFrame.IsErr());
    EXPECT_EQ(repeatedBeginFrame.GetError().Code(), duct::ErrorCode::InvalidState);

    auto commandList = device.BeginCommandList();
    ASSERT_TRUE(commandList.IsOk()) << commandList.GetError().Message();
    duct::rhi::CommandList* cmd = commandList.Unwrap();
    ASSERT_NE(cmd, nullptr);

    auto repeatedCommandList = device.BeginCommandList();
    ASSERT_TRUE(repeatedCommandList.IsErr());
    EXPECT_EQ(repeatedCommandList.GetError().Code(), duct::ErrorCode::InvalidState);

    auto drawBeforeBegin = cmd->Draw(3);
    ASSERT_TRUE(drawBeforeBegin.IsErr());
    EXPECT_NE(drawBeforeBegin.GetError().Message().find("not recording"), std::string_view::npos);

    auto begin = cmd->Begin();
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();

    auto beginAgain = cmd->Begin();
    ASSERT_TRUE(beginAgain.IsErr());
    EXPECT_NE(beginAgain.GetError().Message().find("already"), std::string_view::npos);

    auto drawOutsidePass = cmd->Draw(3);
    ASSERT_TRUE(drawOutsidePass.IsErr());
    EXPECT_NE(drawOutsidePass.GetError().Message().find("rendering"), std::string_view::npos);

    auto endRenderingWithoutBegin = cmd->EndRendering();
    ASSERT_TRUE(endRenderingWithoutBegin.IsErr());
    EXPECT_NE(endRenderingWithoutBegin.GetError().Message().find("rendering"),
              std::string_view::npos);

    ASSERT_EQ(active.acquired.size(), 1U);
    auto beginRendering =
        cmd->BeginRendering(MakePresentationRenderingInfo(active.acquired.front()));
    ASSERT_TRUE(beginRendering.IsOk()) << beginRendering.GetError().Message();

    auto endWhileRendering = cmd->End();
    ASSERT_TRUE(endWhileRendering.IsErr());
    EXPECT_NE(endWhileRendering.GetError().Message().find("EndRendering"), std::string_view::npos);

    auto endRendering = cmd->EndRendering();
    ASSERT_TRUE(endRendering.IsOk()) << endRendering.GetError().Message();
    auto end = cmd->End();
    ASSERT_TRUE(end.IsOk()) << end.GetError().Message();

    ASSERT_TRUE(device.AbortPresentationBatch(std::move(active.batch)).IsOk());
}

TEST(D3D12ResourceDrawIntegration, PublicSubmitRejectsNonExecutableCommandList) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    auto& live = setup.Unwrap();
    auto& device = *live.device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    auto beginFrame =
        duct::tests::rendering::BeginPresentationFrame(device, live.primaryPresentationTarget);
    ASSERT_TRUE(beginFrame.IsOk()) << beginFrame.GetError().Message();
    auto active = std::move(beginFrame).Unwrap();

    auto commandList = device.BeginCommandList();
    ASSERT_TRUE(commandList.IsOk()) << commandList.GetError().Message();
    ASSERT_NE(commandList.Unwrap(), nullptr);

    auto submit = device.SubmitAndPresent(std::move(active.batch), *commandList.Unwrap());
    ASSERT_TRUE(submit.IsErr());
    EXPECT_EQ(submit.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_NE(submit.GetError().Message().find("executable"), std::string_view::npos);
}

TEST(D3D12ResourceDrawIntegration, PublicSubmitRejectsMissingStaleOrForeignFrameState) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    auto& live = setup.Unwrap();
    auto& device = *live.device;

    auto staleBegin =
        duct::tests::rendering::BeginPresentationFrame(device, live.primaryPresentationTarget);
    ASSERT_TRUE(staleBegin.IsOk()) << staleBegin.GetError().Message();
    auto staleActive = std::move(staleBegin).Unwrap();
    ASSERT_TRUE(device.AbortPresentationBatch(std::move(staleActive.batch)).IsOk());

    duct::tests::rendering::RecordingCommandList foreignCommandList;
    auto noActiveFrame = device.SubmitAndPresent(std::move(staleActive.batch), foreignCommandList);
    ASSERT_TRUE(noActiveFrame.IsErr());
    EXPECT_EQ(noActiveFrame.GetError().Code(), duct::ErrorCode::InvalidState);

    auto currentBegin =
        duct::tests::rendering::BeginPresentationFrame(device, live.primaryPresentationTarget);
    ASSERT_TRUE(currentBegin.IsOk()) << currentBegin.GetError().Message();
    auto currentActive = std::move(currentBegin).Unwrap();
    auto currentCommandList = device.BeginCommandList();
    ASSERT_TRUE(currentCommandList.IsOk()) << currentCommandList.GetError().Message();

    auto staleBatch =
        device.SubmitAndPresent(std::move(staleActive.batch), *currentCommandList.Unwrap());
    ASSERT_TRUE(staleBatch.IsErr());
    EXPECT_EQ(staleBatch.GetError().Code(), duct::ErrorCode::InvalidData);
    ASSERT_TRUE(device.AbortPresentationBatch(std::move(currentActive.batch)).IsOk());

    auto foreignBegin =
        duct::tests::rendering::BeginPresentationFrame(device, live.primaryPresentationTarget);
    ASSERT_TRUE(foreignBegin.IsOk()) << foreignBegin.GetError().Message();
    auto foreignActive = std::move(foreignBegin).Unwrap();
    auto nativeCommandList = device.BeginCommandList();
    ASSERT_TRUE(nativeCommandList.IsOk()) << nativeCommandList.GetError().Message();

    auto foreignCommand =
        device.SubmitAndPresent(std::move(foreignActive.batch), foreignCommandList);
    ASSERT_TRUE(foreignCommand.IsErr());
    EXPECT_EQ(foreignCommand.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_NE(foreignCommand.GetError().Message().find("not from the active frame"),
              std::string_view::npos);
}

TEST(D3D12ResourceDrawIntegration, PublicSetBindGroupRejectsUnwrittenDescriptor) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    auto& live = setup.Unwrap();
    auto& device = *live.device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    const std::array<duct::rhi::BindGroupLayoutEntry, 1> entries{{
        {
            .binding = 0,
            .type = duct::rhi::BindingType::UniformBuffer,
            .stages = duct::rhi::ShaderStageMask::Vertex,
            .count = 1,
        },
    }};
    auto bindGroupLayout = device.CreateBindGroupLayout(duct::rhi::BindGroupLayoutDesc{
        .bindings = std::span<const duct::rhi::BindGroupLayoutEntry>(entries),
        .debugName = "phase7 unwritten descriptor layout",
    });
    ASSERT_TRUE(bindGroupLayout.IsOk()) << bindGroupLayout.GetError().Message();

    auto bindGroup = device.AllocateBindGroup(bindGroupLayout.Unwrap());
    ASSERT_TRUE(bindGroup.IsOk()) << bindGroup.GetError().Message();

    const std::array<duct::rhi::BindGroupLayoutHandle, 1> layouts{bindGroupLayout.Unwrap()};
    auto pipelineLayout = device.CreatePipelineLayout(duct::rhi::PipelineLayoutDesc{
        .bindGroupLayouts = std::span<const duct::rhi::BindGroupLayoutHandle>(layouts),
        .debugName = "phase7 unwritten descriptor pipeline layout",
    });
    ASSERT_TRUE(pipelineLayout.IsOk()) << pipelineLayout.GetError().Message();

    auto beginFrame =
        duct::tests::rendering::BeginPresentationFrame(device, live.primaryPresentationTarget);
    ASSERT_TRUE(beginFrame.IsOk()) << beginFrame.GetError().Message();
    auto active = std::move(beginFrame).Unwrap();

    auto commandList = device.BeginCommandList();
    ASSERT_TRUE(commandList.IsOk()) << commandList.GetError().Message();
    duct::rhi::CommandList* cmd = commandList.Unwrap();
    ASSERT_NE(cmd, nullptr);

    ASSERT_TRUE(cmd->Begin().IsOk());
    auto bind = cmd->SetBindGroup(0, pipelineLayout.Unwrap(), bindGroup.Unwrap());
    ASSERT_TRUE(bind.IsErr());
    EXPECT_EQ(bind.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(bind.GetError().Message().find("has not been written"), std::string_view::npos);

    ASSERT_TRUE(device.AbortPresentationBatch(std::move(active.batch)).IsOk());
    device.FreeBindGroup(bindGroup.Unwrap());
    device.DestroyPipelineLayout(pipelineLayout.Unwrap());
    device.DestroyBindGroupLayout(bindGroupLayout.Unwrap());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration, PublicCommandListClearSubmitSucceeds) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    auto& live = setup.Unwrap();
    auto& device = *live.device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    auto beginFrame =
        duct::tests::rendering::BeginPresentationFrame(device, live.primaryPresentationTarget);
    ASSERT_TRUE(beginFrame.IsOk()) << beginFrame.GetError().Message();
    auto active = std::move(beginFrame).Unwrap();

    auto commandList = device.BeginCommandList();
    ASSERT_TRUE(commandList.IsOk()) << commandList.GetError().Message();
    duct::rhi::CommandList* cmd = commandList.Unwrap();
    ASSERT_NE(cmd, nullptr);

    ASSERT_TRUE(cmd->Begin().IsOk());
    ASSERT_EQ(active.acquired.size(), 1U);
    auto beginRendering =
        cmd->BeginRendering(MakePresentationRenderingInfo(active.acquired.front()));
    ASSERT_TRUE(beginRendering.IsOk()) << beginRendering.GetError().Message();
    ASSERT_TRUE(cmd->EndRendering().IsOk());
    ASSERT_TRUE(cmd->End().IsOk());

    auto submit = duct::tests::rendering::ConsumeSubmitAndPresentOutcome(
        device.SubmitAndPresent(std::move(active.batch), *cmd));
    ASSERT_TRUE(submit.IsOk()) << submit.GetError().Message();
    device.WaitIdle();
}

TEST(D3D12ResourceDrawIntegration, PublicCommandListDrawSubmitTracksResourceLifetime) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    LiveD3D12Device live = std::move(setup).Unwrap();
    auto& device = *live.device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    auto targetInfo = device.GetPresentationTargetInfo(live.primaryPresentationTarget);
    ASSERT_TRUE(targetInfo.IsOk()) << targetInfo.GetError().Message();

    const std::vector<std::byte> vertexBytecode = ReadFixture("d1_shader_reflection.vs.dxil");
    const std::vector<std::byte> pixelBytecode = ReadFixture("d1_shader_reflection.ps.dxil");
    ASSERT_FALSE(vertexBytecode.empty());
    ASSERT_FALSE(pixelBytecode.empty());

    auto vertexShader = device.CreateShaderModule(
        MakeD3D12ShaderDesc(std::span<const std::byte>(vertexBytecode),
                            duct::rhi::ShaderStage::Vertex, "VSMain", "phase7 draw vertex shader"));
    if (vertexShader.IsErr() && IsMissingDxCompiler(vertexShader.GetError().Message())) {
        GTEST_SKIP() << vertexShader.GetError().Message();
    }
    ASSERT_TRUE(vertexShader.IsOk()) << vertexShader.GetError().Message();

    auto fragmentShader = device.CreateShaderModule(MakeD3D12ShaderDesc(
        std::span<const std::byte>(pixelBytecode), duct::rhi::ShaderStage::Fragment, "PSMain",
        "phase7 draw fragment shader"));
    if (fragmentShader.IsErr() && IsMissingDxCompiler(fragmentShader.GetError().Message())) {
        device.DestroyShaderModule(vertexShader.Unwrap());
        GTEST_SKIP() << fragmentShader.GetError().Message();
    }
    ASSERT_TRUE(fragmentShader.IsOk()) << fragmentShader.GetError().Message();

    const auto entries = MakeD3D12FixtureLayoutEntries();
    auto bindGroupLayout = device.CreateBindGroupLayout(duct::rhi::BindGroupLayoutDesc{
        .bindings = std::span<const duct::rhi::BindGroupLayoutEntry>(entries),
        .debugName = "phase7 draw bind group layout",
    });
    ASSERT_TRUE(bindGroupLayout.IsOk()) << bindGroupLayout.GetError().Message();

    const std::array<duct::rhi::BindGroupLayoutHandle, 1> layouts{bindGroupLayout.Unwrap()};
    auto pipelineLayout = device.CreatePipelineLayout(duct::rhi::PipelineLayoutDesc{
        .bindGroupLayouts = std::span<const duct::rhi::BindGroupLayoutHandle>(layouts),
        .debugName = "phase7 draw pipeline layout",
    });
    ASSERT_TRUE(pipelineLayout.IsOk()) << pipelineLayout.GetError().Message();
    auto alternatePipelineLayout = device.CreatePipelineLayout(duct::rhi::PipelineLayoutDesc{
        .bindGroupLayouts = std::span<const duct::rhi::BindGroupLayoutHandle>(layouts),
        .debugName = "phase7 alternate draw pipeline layout",
    });
    ASSERT_TRUE(alternatePipelineLayout.IsOk()) << alternatePipelineLayout.GetError().Message();

    const auto vertexBuffers = MakeD3D12FixtureVertexBuffers();
    auto graphicsPipeline = device.CreateGraphicsPipeline(duct::rhi::GraphicsPipelineDesc{
        .vertexShader = vertexShader.Unwrap(),
        .fragmentShader = fragmentShader.Unwrap(),
        .pipelineLayout = pipelineLayout.Unwrap(),
        .colorAttachmentFormat = targetInfo.Unwrap().colorFormat,
        .vertexBuffers = std::span<const duct::rhi::VertexBufferLayoutDesc>(vertexBuffers),
        .debugName = "phase7 draw graphics pipeline",
    });
    ASSERT_TRUE(graphicsPipeline.IsOk()) << graphicsPipeline.GetError().Message();

    struct Vertex {
        float position[3];
        float uv[2];
    };
    const std::array<Vertex, 3> vertices{{
        {{-0.5f, -0.5f, 0.0f}, {0.0f, 1.0f}},
        {{0.0f, 0.5f, 0.0f}, {0.5f, 0.0f}},
        {{0.5f, -0.5f, 0.0f}, {1.0f, 1.0f}},
    }};
    const auto vertexBytes = std::as_bytes(std::span<const Vertex>(vertices));
    auto vertexBuffer = device.CreateBuffer(duct::rhi::BufferDesc{
        .size = vertexBytes.size_bytes(),
        .usage = duct::rhi::BufferUsage::Vertex | duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
        .debugName = "phase7 draw vertex buffer",
    });
    ASSERT_TRUE(vertexBuffer.IsOk()) << vertexBuffer.GetError().Message();
    auto vertexUpload = device.CreateBuffer(
        MakeTransferBufferDesc(vertexBytes.size_bytes(), duct::rhi::BufferUsage::TransferSrc,
                               duct::rhi::MemoryUsage::CpuToGpu, "phase7 draw vertex upload"));
    ASSERT_TRUE(vertexUpload.IsOk()) << vertexUpload.GetError().Message();
    auto writeVertices = device.WriteBuffer(vertexUpload.Unwrap(), 0, vertexBytes);
    ASSERT_TRUE(writeVertices.IsOk()) << writeVertices.GetError().Message();
    auto copyVertices = device.CopyBuffer(vertexUpload.Unwrap(), vertexBuffer.Unwrap(), 0, 0,
                                          vertexBytes.size_bytes());
    ASSERT_TRUE(copyVertices.IsOk()) << copyVertices.GetError().Message();

    auto uniformBuffer = device.CreateBuffer(duct::rhi::BufferDesc{
        .size = 256,
        .usage = duct::rhi::BufferUsage::Uniform | duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
        .debugName = "phase7 draw uniform buffer",
    });
    ASSERT_TRUE(uniformBuffer.IsOk()) << uniformBuffer.GetError().Message();
    const std::array<std::byte, 256> uniformData{};
    auto uniformUpload = device.CreateBuffer(
        MakeTransferBufferDesc(uniformData.size(), duct::rhi::BufferUsage::TransferSrc,
                               duct::rhi::MemoryUsage::CpuToGpu, "phase7 draw uniform upload"));
    ASSERT_TRUE(uniformUpload.IsOk()) << uniformUpload.GetError().Message();
    auto writeUniform =
        device.WriteBuffer(uniformUpload.Unwrap(), 0, std::span<const std::byte>(uniformData));
    ASSERT_TRUE(writeUniform.IsOk()) << writeUniform.GetError().Message();
    auto copyUniform =
        device.CopyBuffer(uniformUpload.Unwrap(), uniformBuffer.Unwrap(), 0, 0, uniformData.size());
    ASSERT_TRUE(copyUniform.IsOk()) << copyUniform.GetError().Message();
    device.DestroyBuffer(uniformUpload.Unwrap());
    device.DestroyBuffer(vertexUpload.Unwrap());

    auto texture = device.CreateTexture(MakeTexture2DDesc());
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
    duct::rhi::SamplerDesc samplerDesc{};
    samplerDesc.maxLod = 1.0f;
    samplerDesc.debugName = "phase7 draw sampler";
    auto sampler = device.CreateSampler(samplerDesc);
    ASSERT_TRUE(sampler.IsOk()) << sampler.GetError().Message();

    auto bindGroup = device.AllocateBindGroup(bindGroupLayout.Unwrap());
    ASSERT_TRUE(bindGroup.IsOk()) << bindGroup.GetError().Message();
    const std::array<duct::rhi::BindGroupWrite, 2> writes{{
        duct::rhi::BindGroupWrite{
            .bindGroup = bindGroup.Unwrap(),
            .binding = 0,
            .type = duct::rhi::BindingType::UniformBuffer,
            .buffer =
                duct::rhi::BufferBinding{
                    .buffer = uniformBuffer.Unwrap(),
                    .offset = 0,
                    .range = 256,
                },
        },
        duct::rhi::BindGroupWrite{
            .bindGroup = bindGroup.Unwrap(),
            .binding = 1,
            .type = duct::rhi::BindingType::CombinedImageSampler,
            .image =
                duct::rhi::CombinedImageSamplerBinding{
                    .texture = texture.Unwrap(),
                    .sampler = sampler.Unwrap(),
                },
        },
    }};
    auto update = device.UpdateBindGroup(std::span<const duct::rhi::BindGroupWrite>(writes));
    ASSERT_TRUE(update.IsOk()) << update.GetError().Message();

    auto beginFrame =
        duct::tests::rendering::BeginPresentationFrame(device, live.primaryPresentationTarget);
    ASSERT_TRUE(beginFrame.IsOk()) << beginFrame.GetError().Message();
    auto active = std::move(beginFrame).Unwrap();
    PresentationBatchAbortGuard batchAbortGuard(device, active.batch);
    auto commandList = device.BeginCommandList();
    ASSERT_TRUE(commandList.IsOk()) << commandList.GetError().Message();
    duct::rhi::CommandList* cmd = commandList.Unwrap();
    ASSERT_NE(cmd, nullptr);
    ASSERT_TRUE(cmd->Begin().IsOk());

    const std::array<duct::rhi::ResourceBarrierDesc, 3> barriers{{
        duct::rhi::ResourceBarrierDesc{
            .kind = duct::rhi::ResourceBarrierKind::Buffer,
            .buffer = vertexBuffer.Unwrap(),
            .before = duct::rhi::ResourceState::Common,
            .after = duct::rhi::ResourceState::VertexBuffer,
            .debugName = "phase7 draw vertex buffer barrier",
        },
        duct::rhi::ResourceBarrierDesc{
            .kind = duct::rhi::ResourceBarrierKind::Buffer,
            .buffer = uniformBuffer.Unwrap(),
            .before = duct::rhi::ResourceState::Common,
            .after = duct::rhi::ResourceState::UniformBuffer,
            .debugName = "phase7 draw uniform buffer barrier",
        },
        duct::rhi::ResourceBarrierDesc{
            .kind = duct::rhi::ResourceBarrierKind::Texture,
            .texture =
                duct::rhi::RenderingAttachmentTarget{
                    .kind = duct::rhi::RenderingAttachmentTargetKind::Texture,
                    .texture = texture.Unwrap(),
                },
            .before = duct::rhi::ResourceState::Common,
            .after = duct::rhi::ResourceState::ShaderRead,
            .debugName = "phase7 draw texture barrier",
        },
    }};
    auto transition =
        cmd->TransitionResources(std::span<const duct::rhi::ResourceBarrierDesc>(barriers));
    ASSERT_TRUE(transition.IsOk()) << transition.GetError().Message();

    ASSERT_EQ(active.acquired.size(), 1U);
    auto beginRendering =
        cmd->BeginRendering(MakePresentationRenderingInfo(active.acquired.front()));
    ASSERT_TRUE(beginRendering.IsOk()) << beginRendering.GetError().Message();
    ASSERT_TRUE(cmd->SetViewport(duct::rhi::Viewport{.x = 0.0f,
                                                     .y = 0.0f,
                                                     .width = 64.0f,
                                                     .height = 64.0f,
                                                     .minDepth = 0.0f,
                                                     .maxDepth = 1.0f})
                    .IsOk());
    ASSERT_TRUE(
        cmd->SetScissor(duct::rhi::ScissorRect{.x = 0, .y = 0, .width = 64, .height = 64}).IsOk());
    auto setPipeline = cmd->SetPipeline(graphicsPipeline.Unwrap());
    ASSERT_TRUE(setPipeline.IsOk()) << setPipeline.GetError().Message();
    auto mismatchedBind =
        cmd->SetBindGroup(0, alternatePipelineLayout.Unwrap(), bindGroup.Unwrap());
    ASSERT_TRUE(mismatchedBind.IsErr());
    EXPECT_EQ(mismatchedBind.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(mismatchedBind.GetError().Message().find("bound graphics pipeline"),
              std::string_view::npos);
    ASSERT_TRUE(cmd->SetVertexBuffer(vertexBuffer.Unwrap()).IsOk());
    ASSERT_TRUE(cmd->SetBindGroup(0, pipelineLayout.Unwrap(), bindGroup.Unwrap()).IsOk());
    ASSERT_TRUE(cmd->Draw(3).IsOk());
    ASSERT_TRUE(cmd->EndRendering().IsOk());
    ASSERT_TRUE(cmd->End().IsOk());

    auto submit = duct::tests::rendering::ConsumeSubmitAndPresentOutcome(
        device.SubmitAndPresent(std::move(active.batch), *cmd));
    ASSERT_TRUE(submit.IsOk()) << submit.GetError().Message();

    device.DestroyGraphicsPipeline(graphicsPipeline.Unwrap());
    device.DestroyPipelineLayout(alternatePipelineLayout.Unwrap());
    device.DestroyPipelineLayout(pipelineLayout.Unwrap());
    device.FreeBindGroup(bindGroup.Unwrap());
    device.DestroyBindGroupLayout(bindGroupLayout.Unwrap());
    device.DestroySampler(sampler.Unwrap());
    device.DestroyTexture(texture.Unwrap());
    device.DestroyBuffer(uniformBuffer.Unwrap());
    device.DestroyBuffer(vertexBuffer.Unwrap());
    device.DestroyShaderModule(fragmentShader.Unwrap());
    device.DestroyShaderModule(vertexShader.Unwrap());
    device.WaitIdle();
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration,
     DeviceCreatesAndDestroysBufferTextureSamplerAndBackingResources) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    auto& device = *setup.Unwrap().device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    auto buffer = device.CreateBuffer(MakeBufferDesc());
    ASSERT_TRUE(buffer.IsOk()) << buffer.GetError().Message();
    auto bufferInfo = device.GetBufferInfo(buffer.Unwrap());
    ASSERT_TRUE(bufferInfo.IsOk()) << bufferInfo.GetError().Message();
    EXPECT_EQ(bufferInfo.Unwrap().size, 4096u);

    auto texture2d = device.CreateTexture(MakeTexture2DDesc());
    ASSERT_TRUE(texture2d.IsOk()) << texture2d.GetError().Message();
    auto textureInfo = device.GetTextureInfo(texture2d.Unwrap());
    ASSERT_TRUE(textureInfo.IsOk()) << textureInfo.GetError().Message();
    EXPECT_EQ(textureInfo.Unwrap().dimension, duct::rhi::TextureDimension::Texture2D);

    auto textureCube = device.CreateTexture(MakeTextureCubeDesc());
    ASSERT_TRUE(textureCube.IsOk()) << textureCube.GetError().Message();
    auto cubeInfo = device.GetTextureInfo(textureCube.Unwrap());
    ASSERT_TRUE(cubeInfo.IsOk()) << cubeInfo.GetError().Message();
    EXPECT_EQ(cubeInfo.Unwrap().arrayLayers, 6u);
    EXPECT_EQ(cubeInfo.Unwrap().dimension, duct::rhi::TextureDimension::TextureCube);

    duct::rhi::SamplerDesc samplerDesc{};
    samplerDesc.maxLod = 8.0f;
    samplerDesc.debugName = "phase3 sampler";
    auto sampler = device.CreateSampler(samplerDesc);
    ASSERT_TRUE(sampler.IsOk()) << sampler.GetError().Message();

    const duct::rhi::BufferDesc placedBufferDesc = MakeBufferDesc();
    auto requirements = device.GetPlacedBufferRequirements(placedBufferDesc,
                                                           duct::rhi::GpuMemoryDomain::DeviceLocal);
    ASSERT_TRUE(requirements.IsOk()) << requirements.GetError().Message();
    const auto requirementDesc = requirements.Unwrap();
    auto backingDesc = MakeBackingDesc(requirementDesc, duct::rhi::PlacedResourceKind::Buffer);
    ASSERT_TRUE(backingDesc.IsOk()) << backingDesc.GetError().Message();
    auto backing = device.AllocateBackingBlock(backingDesc.Unwrap());
    ASSERT_TRUE(backing.IsOk()) << backing.GetError().Message();

    duct::rhi::PlacedBufferDesc placedBuffer{
        .backingBlock = backing.Unwrap(),
        .offset = 0,
        .requiredAllocationSize = requirementDesc.requiredAllocationSize,
        .requiredAllocationAlignment = requirementDesc.requiredAllocationAlignment,
        .memoryTypeBits = requirementDesc.memoryCompatibilityMask,
        .buffer = placedBufferDesc,
        .initialState = duct::rhi::ResourceState::CopyDst,
        .initialization = duct::rhi::PlacedResourceInitialization::FullOverwrite,
        .physicalAliasingEnabled = true,
    };
    auto placed = device.CreatePlacedBuffer(placedBuffer);
    ASSERT_TRUE(placed.IsOk()) << placed.GetError().Message();

    device.DestroyBuffer(placed.Unwrap());
    EXPECT_FALSE(device.IsBackingBlockReleased(backing.Unwrap()));
    device.ReleaseBackingBlock(backing.Unwrap());
    EXPECT_TRUE(device.IsBackingBlockReleased(backing.Unwrap()));
    device.DestroySampler(sampler.Unwrap());
    device.DestroyTexture(textureCube.Unwrap());
    device.DestroyTexture(texture2d.Unwrap());
    device.DestroyBuffer(buffer.Unwrap());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration, InvalidResourceDescriptionsFailExplicitly) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    auto& device = *setup.Unwrap().device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    duct::rhi::BufferDesc invalidBuffer = MakeBufferDesc();
    invalidBuffer.size = 0;
    EXPECT_TRUE(device.CreateBuffer(invalidBuffer).IsErr());

    duct::rhi::TextureDesc invalidTexture = MakeTexture2DDesc();
    invalidTexture.dimension = duct::rhi::TextureDimension::Texture3D;
    invalidTexture.depth = 4;
    invalidTexture.arrayLayers = 2; // A 3D texture cannot also be a texture array.
    EXPECT_TRUE(device.CreateTexture(invalidTexture).IsErr());

    duct::rhi::TextureDesc invalidUsage = MakeTexture2DDesc();
    invalidUsage.usage = duct::rhi::TextureUsage::Storage;
    invalidUsage.format = duct::rhi::Format::R8G8B8A8_SRGB;
    auto storage = device.CreateTexture(invalidUsage);
    ASSERT_TRUE(storage.IsErr());
    EXPECT_NE(storage.GetError().Message().find("Storage"), std::string_view::npos);

    duct::rhi::TextureDesc invalidSamples = MakeTexture2DDesc();
    invalidSamples.samples = 2;
    auto multisample = device.CreateTexture(invalidSamples);
    ASSERT_TRUE(multisample.IsErr());
    EXPECT_NE(multisample.GetError().Message().find("samples must be 1"), std::string_view::npos);

    duct::rhi::SamplerDesc invalidSampler{};
    invalidSampler.minFilter = static_cast<duct::rhi::FilterMode>(255);
    auto sampler = device.CreateSampler(invalidSampler);
    ASSERT_TRUE(sampler.IsErr());
    EXPECT_EQ(sampler.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(sampler.GetError().Message().find("filter mode"), std::string_view::npos);
}

TEST(D3D12ResourceDrawIntegration,
     PublicBindGroupAllocationUpdatesDescriptorsAndInvalidatesHandle) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    auto& device = *setup.Unwrap().device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    const std::array<duct::rhi::BindGroupLayoutEntry, 2> entries{{
        {
            .binding = 0,
            .type = duct::rhi::BindingType::UniformBuffer,
            .stages = duct::rhi::ShaderStageMask::Vertex,
            .count = 1,
        },
        {
            .binding = 1,
            .type = duct::rhi::BindingType::CombinedImageSampler,
            .stages = duct::rhi::ShaderStageMask::Fragment,
            .count = 1,
        },
    }};
    const duct::rhi::BindGroupLayoutDesc layoutDesc{
        .bindings = std::span<const duct::rhi::BindGroupLayoutEntry>(entries),
        .debugName = "phase6a d3d12 layout",
    };
    auto layout = device.CreateBindGroupLayout(layoutDesc);
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    const duct::rhi::BindGroupLayoutHandle layoutHandle = layout.Unwrap();
    EXPECT_TRUE(layoutHandle.IsValid());

    auto uniformBuffer = device.CreateBuffer(MakeUniformBufferDesc());
    ASSERT_TRUE(uniformBuffer.IsOk()) << uniformBuffer.GetError().Message();
    auto texture = device.CreateTexture(MakeTexture2DDesc());
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
    duct::rhi::SamplerDesc samplerDesc{};
    samplerDesc.maxLod = 1.0f;
    samplerDesc.debugName = "phase6 bind group sampler";
    auto sampler = device.CreateSampler(samplerDesc);
    ASSERT_TRUE(sampler.IsOk()) << sampler.GetError().Message();

    auto bindGroup = device.AllocateBindGroup(layoutHandle);
    ASSERT_TRUE(bindGroup.IsOk()) << bindGroup.GetError().Message();
    const duct::rhi::BindGroupHandle bindGroupHandle = bindGroup.Unwrap();
    EXPECT_TRUE(bindGroupHandle.IsValid());

    const std::array<duct::rhi::BindGroupWrite, 2> writes{{
        duct::rhi::BindGroupWrite{
            .bindGroup = bindGroupHandle,
            .binding = 0,
            .type = duct::rhi::BindingType::UniformBuffer,
            .buffer =
                duct::rhi::BufferBinding{
                    .buffer = uniformBuffer.Unwrap(),
                    .offset = 0,
                    .range = 256,
                },
        },
        duct::rhi::BindGroupWrite{
            .bindGroup = bindGroupHandle,
            .binding = 1,
            .type = duct::rhi::BindingType::CombinedImageSampler,
            .image =
                duct::rhi::CombinedImageSamplerBinding{
                    .texture = texture.Unwrap(),
                    .sampler = sampler.Unwrap(),
                },
        },
    }};
    auto update = device.UpdateBindGroup(std::span<const duct::rhi::BindGroupWrite>(writes));
    ASSERT_TRUE(update.IsOk()) << update.GetError().Message();

    device.FreeBindGroup(bindGroupHandle);
    auto staleUpdate =
        device.UpdateBindGroup(std::span<const duct::rhi::BindGroupWrite>(&writes[0], 1));
    ASSERT_TRUE(staleUpdate.IsErr());
    EXPECT_EQ(staleUpdate.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(staleUpdate.GetError().Message().find("stale or destroyed BindGroup handle"),
              std::string_view::npos);

    device.DestroyBindGroupLayout(layoutHandle);
    auto staleLookup = device.AllocateBindGroup(layoutHandle);
    ASSERT_TRUE(staleLookup.IsErr());
    EXPECT_EQ(staleLookup.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(staleLookup.GetError().Message().find("stale or destroyed BindGroupLayout handle"),
              std::string_view::npos);

    device.DestroySampler(sampler.Unwrap());
    device.DestroyTexture(texture.Unwrap());
    device.DestroyBuffer(uniformBuffer.Unwrap());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration, PublicBindGroupUpdateAcceptsTextureCubeSampledImage) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    auto& device = *setup.Unwrap().device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    const std::array<duct::rhi::BindGroupLayoutEntry, 1> entries{{
        {
            .binding = 0,
            .type = duct::rhi::BindingType::CombinedImageSampler,
            .stages = duct::rhi::ShaderStageMask::Fragment,
            .count = 1,
        },
    }};
    auto layout = device.CreateBindGroupLayout(duct::rhi::BindGroupLayoutDesc{
        .bindings = std::span<const duct::rhi::BindGroupLayoutEntry>(entries),
        .debugName = "phase6 cube sampled image layout",
    });
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();

    auto texture = device.CreateTexture(MakeTextureCubeDesc());
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();

    duct::rhi::SamplerDesc samplerDesc{};
    samplerDesc.maxLod = 1.0f;
    samplerDesc.debugName = "phase6 cube sampled image sampler";
    auto sampler = device.CreateSampler(samplerDesc);
    ASSERT_TRUE(sampler.IsOk()) << sampler.GetError().Message();

    auto bindGroup = device.AllocateBindGroup(layout.Unwrap());
    ASSERT_TRUE(bindGroup.IsOk()) << bindGroup.GetError().Message();

    const duct::rhi::BindGroupWrite write{
        .bindGroup = bindGroup.Unwrap(),
        .binding = 0,
        .type = duct::rhi::BindingType::CombinedImageSampler,
        .image =
            duct::rhi::CombinedImageSamplerBinding{
                .texture = texture.Unwrap(),
                .sampler = sampler.Unwrap(),
            },
    };
    auto update = device.UpdateBindGroup(std::span<const duct::rhi::BindGroupWrite>(&write, 1));
    ASSERT_TRUE(update.IsOk()) << update.GetError().Message();

    device.FreeBindGroup(bindGroup.Unwrap());
    device.DestroySampler(sampler.Unwrap());
    device.DestroyTexture(texture.Unwrap());
    device.DestroyBindGroupLayout(layout.Unwrap());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration, PublicBindGroupLayoutCreationRejectsInvalidLayouts) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    auto& device = *setup.Unwrap().device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    const std::array<duct::rhi::BindGroupLayoutEntry, 2> duplicateEntries{{
        {
            .binding = 0,
            .type = duct::rhi::BindingType::UniformBuffer,
            .stages = duct::rhi::ShaderStageMask::Vertex,
            .count = 1,
        },
        {
            .binding = 0,
            .type = duct::rhi::BindingType::CombinedImageSampler,
            .stages = duct::rhi::ShaderStageMask::Fragment,
            .count = 1,
        },
    }};
    auto duplicate = device.CreateBindGroupLayout(duct::rhi::BindGroupLayoutDesc{
        .bindings = std::span<const duct::rhi::BindGroupLayoutEntry>(duplicateEntries),
        .debugName = "phase6a duplicate layout",
    });
    ASSERT_TRUE(duplicate.IsErr());
    EXPECT_EQ(duplicate.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(duplicate.GetError().Message().find("duplicate binding"), std::string_view::npos);

    const std::array<duct::rhi::BindGroupLayoutEntry, 1> invalidTypeEntries{{
        {
            .binding = 0,
            .type = static_cast<duct::rhi::BindingType>(255),
            .stages = duct::rhi::ShaderStageMask::Fragment,
            .count = 1,
        },
    }};
    auto invalidType = device.CreateBindGroupLayout(duct::rhi::BindGroupLayoutDesc{
        .bindings = std::span<const duct::rhi::BindGroupLayoutEntry>(invalidTypeEntries),
        .debugName = "phase6a invalid binding type layout",
    });
    ASSERT_TRUE(invalidType.IsErr());
    EXPECT_EQ(invalidType.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(invalidType.GetError().Message().find("unsupported binding type"),
              std::string_view::npos);
}

TEST(D3D12ResourceDrawIntegration, PublicBindGroupUpdateRejectsInvalidWritesExplicitly) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    auto& device = *setup.Unwrap().device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    const std::array<duct::rhi::BindGroupLayoutEntry, 1> entries{{
        {
            .binding = 0,
            .type = duct::rhi::BindingType::UniformBuffer,
            .stages = duct::rhi::ShaderStageMask::Vertex,
            .count = 1,
        },
    }};
    auto layout = device.CreateBindGroupLayout(duct::rhi::BindGroupLayoutDesc{
        .bindings = std::span<const duct::rhi::BindGroupLayoutEntry>(entries),
        .debugName = "phase6 invalid write layout",
    });
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();

    auto bindGroup = device.AllocateBindGroup(layout.Unwrap());
    ASSERT_TRUE(bindGroup.IsOk()) << bindGroup.GetError().Message();
    auto uniformBuffer = device.CreateBuffer(MakeUniformBufferDesc());
    ASSERT_TRUE(uniformBuffer.IsOk()) << uniformBuffer.GetError().Message();
    auto vertexBuffer = device.CreateBuffer(MakeBufferDesc());
    ASSERT_TRUE(vertexBuffer.IsOk()) << vertexBuffer.GetError().Message();

    duct::rhi::BindGroupWrite missingBinding{
        .bindGroup = bindGroup.Unwrap(),
        .binding = 7,
        .type = duct::rhi::BindingType::UniformBuffer,
        .buffer =
            duct::rhi::BufferBinding{
                .buffer = uniformBuffer.Unwrap(),
                .offset = 0,
                .range = 256,
            },
    };
    auto missing =
        device.UpdateBindGroup(std::span<const duct::rhi::BindGroupWrite>(&missingBinding, 1));
    ASSERT_TRUE(missing.IsErr());
    EXPECT_EQ(missing.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(missing.GetError().Message().find("binding is not declared"), std::string_view::npos);

    auto texture = device.CreateTexture(MakeTexture2DDesc());
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
    auto sampler = device.CreateSampler({});
    ASSERT_TRUE(sampler.IsOk()) << sampler.GetError().Message();
    const duct::rhi::BindGroupWrite typeMismatch{
        .bindGroup = bindGroup.Unwrap(),
        .binding = 0,
        .type = duct::rhi::BindingType::CombinedImageSampler,
        .image = {.texture = texture.Unwrap(), .sampler = sampler.Unwrap()},
    };
    auto mismatch =
        device.UpdateBindGroup(std::span<const duct::rhi::BindGroupWrite>(&typeMismatch, 1));
    ASSERT_TRUE(mismatch.IsErr());
    EXPECT_EQ(mismatch.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(mismatch.GetError().Message().find("write type does not match"),
              std::string_view::npos);
    device.DestroySampler(sampler.Unwrap());
    device.DestroyTexture(texture.Unwrap());

    duct::rhi::BindGroupWrite unaligned = missingBinding;
    unaligned.binding = 0;
    unaligned.buffer.range = 128;
    auto unalignedResult =
        device.UpdateBindGroup(std::span<const duct::rhi::BindGroupWrite>(&unaligned, 1));
    ASSERT_TRUE(unalignedResult.IsErr());
    EXPECT_EQ(unalignedResult.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(unalignedResult.GetError().Message().find("256-byte aligned"),
              std::string_view::npos);

    duct::rhi::BindGroupWrite missingUsage = missingBinding;
    missingUsage.binding = 0;
    missingUsage.buffer.buffer = vertexBuffer.Unwrap();
    auto usage =
        device.UpdateBindGroup(std::span<const duct::rhi::BindGroupWrite>(&missingUsage, 1));
    ASSERT_TRUE(usage.IsErr());
    EXPECT_EQ(usage.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(usage.GetError().Message().find("Uniform usage"), std::string_view::npos);

    device.FreeBindGroup(bindGroup.Unwrap());
    device.DestroyBindGroupLayout(layout.Unwrap());
    device.DestroyBuffer(vertexBuffer.Unwrap());
    device.DestroyBuffer(uniformBuffer.Unwrap());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration, PublicBindGroupFreeRejectsActiveFrameRelease) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    auto& live = setup.Unwrap();
    auto& device = *live.device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    const std::array<duct::rhi::BindGroupLayoutEntry, 1> entries{{
        {
            .binding = 0,
            .type = duct::rhi::BindingType::UniformBuffer,
            .stages = duct::rhi::ShaderStageMask::Vertex,
            .count = 1,
        },
    }};
    auto layout = device.CreateBindGroupLayout(duct::rhi::BindGroupLayoutDesc{
        .bindings = std::span<const duct::rhi::BindGroupLayoutEntry>(entries),
        .debugName = "phase6 active frame free layout",
    });
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    auto bindGroup = device.AllocateBindGroup(layout.Unwrap());
    ASSERT_TRUE(bindGroup.IsOk()) << bindGroup.GetError().Message();
    auto uniformBuffer = device.CreateBuffer(MakeUniformBufferDesc());
    ASSERT_TRUE(uniformBuffer.IsOk()) << uniformBuffer.GetError().Message();

    auto begin =
        duct::tests::rendering::BeginPresentationFrame(device, live.primaryPresentationTarget);
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    auto active = std::move(begin).Unwrap();
    device.FreeBindGroup(bindGroup.Unwrap());
    ASSERT_TRUE(device.AbortPresentationBatch(std::move(active.batch)).IsOk());

    duct::rhi::BindGroupWrite write{
        .bindGroup = bindGroup.Unwrap(),
        .binding = 0,
        .type = duct::rhi::BindingType::UniformBuffer,
        .buffer =
            duct::rhi::BufferBinding{
                .buffer = uniformBuffer.Unwrap(),
                .offset = 0,
                .range = 256,
            },
    };
    auto update = device.UpdateBindGroup(std::span<const duct::rhi::BindGroupWrite>(&write, 1));
    ASSERT_TRUE(update.IsOk()) << update.GetError().Message();

    device.FreeBindGroup(bindGroup.Unwrap());
    device.DestroyBindGroupLayout(layout.Unwrap());
    device.DestroyBuffer(uniformBuffer.Unwrap());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration, PublicPipelineLayoutSucceedsWithCreatedBindGroupLayout) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    auto& device = *setup.Unwrap().device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    const std::array<duct::rhi::BindGroupLayoutEntry, 1> entries{{
        {
            .binding = 0,
            .type = duct::rhi::BindingType::UniformBuffer,
            .stages = duct::rhi::ShaderStageMask::Vertex,
            .count = 1,
        },
    }};
    auto bindGroupLayout = device.CreateBindGroupLayout(duct::rhi::BindGroupLayoutDesc{
        .bindings = std::span<const duct::rhi::BindGroupLayoutEntry>(entries),
        .debugName = "public pipeline layout bind group layout",
    });
    ASSERT_TRUE(bindGroupLayout.IsOk()) << bindGroupLayout.GetError().Message();

    const std::array<duct::rhi::BindGroupLayoutHandle, 1> layouts{bindGroupLayout.Unwrap()};
    auto pipelineLayout = device.CreatePipelineLayout(duct::rhi::PipelineLayoutDesc{
        .bindGroupLayouts = std::span<const duct::rhi::BindGroupLayoutHandle>(layouts),
        .debugName = "public d3d12 pipeline layout",
    });

    ASSERT_TRUE(pipelineLayout.IsOk()) << pipelineLayout.GetError().Message();
    EXPECT_TRUE(pipelineLayout.Unwrap().IsValid());

    device.DestroyPipelineLayout(pipelineLayout.Unwrap());
    device.DestroyBindGroupLayout(bindGroupLayout.Unwrap());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration, PublicPipelineLayoutSucceedsWithPushConstants) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    auto& device = *setup.Unwrap().device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    const std::array<duct::rhi::PushConstantRange, 1> pushConstants{{
        duct::rhi::PushConstantRange{
            .stages = duct::rhi::ShaderStageMask::Vertex,
            .offset = 0,
            .size = 64,
        },
    }};
    auto pipelineLayout = device.CreatePipelineLayout(duct::rhi::PipelineLayoutDesc{
        .pushConstantRanges = std::span<const duct::rhi::PushConstantRange>(pushConstants),
        .debugName = "public d3d12 push constant pipeline layout",
    });

    ASSERT_TRUE(pipelineLayout.IsOk()) << pipelineLayout.GetError().Message();
    EXPECT_TRUE(pipelineLayout.Unwrap().IsValid());

    device.DestroyPipelineLayout(pipelineLayout.Unwrap());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration, PublicShaderModuleCreatesAndDestroysDxilFixture) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    LiveD3D12Device live = std::move(setup).Unwrap();
    auto& device = *live.device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    const std::vector<std::byte> bytecode = ReadFixture("d1_shader_reflection.vs.dxil");
    ASSERT_FALSE(bytecode.empty());

    auto shader = device.CreateShaderModule(
        MakeD3D12ShaderDesc(std::span<const std::byte>(bytecode), duct::rhi::ShaderStage::Vertex,
                            "VSMain", "public d3d12 vertex shader"));
    if (shader.IsErr() && IsMissingDxCompiler(shader.GetError().Message())) {
        GTEST_SKIP() << shader.GetError().Message();
    }
    ASSERT_TRUE(shader.IsOk()) << shader.GetError().Message();
    EXPECT_TRUE(shader.Unwrap().IsValid());

    device.DestroyShaderModule(shader.Unwrap());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration, PublicGraphicsPipelineCreatesFromDxilFixtures) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    LiveD3D12Device live = std::move(setup).Unwrap();
    auto& device = *live.device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    const std::vector<std::byte> vertexBytecode = ReadFixture("d1_shader_reflection.vs.dxil");
    const std::vector<std::byte> pixelBytecode = ReadFixture("d1_shader_reflection.ps.dxil");
    ASSERT_FALSE(vertexBytecode.empty());
    ASSERT_FALSE(pixelBytecode.empty());

    auto vertexShader = device.CreateShaderModule(MakeD3D12ShaderDesc(
        std::span<const std::byte>(vertexBytecode), duct::rhi::ShaderStage::Vertex, "VSMain",
        "public d3d12 pso vertex shader"));
    if (vertexShader.IsErr() && IsMissingDxCompiler(vertexShader.GetError().Message())) {
        GTEST_SKIP() << vertexShader.GetError().Message();
    }
    ASSERT_TRUE(vertexShader.IsOk()) << vertexShader.GetError().Message();

    auto fragmentShader = device.CreateShaderModule(MakeD3D12ShaderDesc(
        std::span<const std::byte>(pixelBytecode), duct::rhi::ShaderStage::Fragment, "PSMain",
        "public d3d12 pso fragment shader"));
    if (fragmentShader.IsErr() && IsMissingDxCompiler(fragmentShader.GetError().Message())) {
        device.DestroyShaderModule(vertexShader.Unwrap());
        GTEST_SKIP() << fragmentShader.GetError().Message();
    }
    ASSERT_TRUE(fragmentShader.IsOk()) << fragmentShader.GetError().Message();

    const auto entries = MakeD3D12FixtureLayoutEntries();
    auto bindGroupLayout = device.CreateBindGroupLayout(duct::rhi::BindGroupLayoutDesc{
        .bindings = std::span<const duct::rhi::BindGroupLayoutEntry>(entries),
        .debugName = "public d3d12 pso bind group layout",
    });
    ASSERT_TRUE(bindGroupLayout.IsOk()) << bindGroupLayout.GetError().Message();

    const std::array<duct::rhi::BindGroupLayoutHandle, 1> layouts{bindGroupLayout.Unwrap()};
    auto pipelineLayout = device.CreatePipelineLayout(duct::rhi::PipelineLayoutDesc{
        .bindGroupLayouts = std::span<const duct::rhi::BindGroupLayoutHandle>(layouts),
        .debugName = "public d3d12 pso pipeline layout",
    });
    ASSERT_TRUE(pipelineLayout.IsOk()) << pipelineLayout.GetError().Message();

    const auto vertexBuffers = MakeD3D12FixtureVertexBuffers();
    auto graphicsPipeline = device.CreateGraphicsPipeline(duct::rhi::GraphicsPipelineDesc{
        .vertexShader = vertexShader.Unwrap(),
        .fragmentShader = fragmentShader.Unwrap(),
        .pipelineLayout = pipelineLayout.Unwrap(),
        .colorAttachmentFormat = duct::rhi::Format::R8G8B8A8_UNorm,
        .vertexBuffers = std::span<const duct::rhi::VertexBufferLayoutDesc>(vertexBuffers),
        .debugName = "public d3d12 graphics pipeline",
    });
    ASSERT_TRUE(graphicsPipeline.IsOk()) << graphicsPipeline.GetError().Message();
    EXPECT_TRUE(graphicsPipeline.Unwrap().IsValid());

    device.DestroyGraphicsPipeline(graphicsPipeline.Unwrap());
    device.DestroyPipelineLayout(pipelineLayout.Unwrap());
    device.DestroyBindGroupLayout(bindGroupLayout.Unwrap());
    device.DestroyShaderModule(fragmentShader.Unwrap());
    device.DestroyShaderModule(vertexShader.Unwrap());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration, PublicGraphicsPipelineRejectsDestroyedShaderModule) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    LiveD3D12Device live = std::move(setup).Unwrap();
    auto& device = *live.device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    const std::vector<std::byte> vertexBytecode = ReadFixture("d1_shader_reflection.vs.dxil");
    const std::vector<std::byte> pixelBytecode = ReadFixture("d1_shader_reflection.ps.dxil");
    ASSERT_FALSE(vertexBytecode.empty());
    ASSERT_FALSE(pixelBytecode.empty());

    auto vertexShader = device.CreateShaderModule(MakeD3D12ShaderDesc(
        std::span<const std::byte>(vertexBytecode), duct::rhi::ShaderStage::Vertex, "VSMain",
        "public d3d12 stale pso vertex shader"));
    if (vertexShader.IsErr() && IsMissingDxCompiler(vertexShader.GetError().Message())) {
        GTEST_SKIP() << vertexShader.GetError().Message();
    }
    ASSERT_TRUE(vertexShader.IsOk()) << vertexShader.GetError().Message();
    const duct::rhi::ShaderHandle staleVertexShader = vertexShader.Unwrap();

    auto fragmentShader = device.CreateShaderModule(MakeD3D12ShaderDesc(
        std::span<const std::byte>(pixelBytecode), duct::rhi::ShaderStage::Fragment, "PSMain",
        "public d3d12 stale pso fragment shader"));
    if (fragmentShader.IsErr() && IsMissingDxCompiler(fragmentShader.GetError().Message())) {
        device.DestroyShaderModule(staleVertexShader);
        GTEST_SKIP() << fragmentShader.GetError().Message();
    }
    ASSERT_TRUE(fragmentShader.IsOk()) << fragmentShader.GetError().Message();

    const auto entries = MakeD3D12FixtureLayoutEntries();
    auto bindGroupLayout = device.CreateBindGroupLayout(duct::rhi::BindGroupLayoutDesc{
        .bindings = std::span<const duct::rhi::BindGroupLayoutEntry>(entries),
        .debugName = "public d3d12 stale shader bind group layout",
    });
    ASSERT_TRUE(bindGroupLayout.IsOk()) << bindGroupLayout.GetError().Message();

    const std::array<duct::rhi::BindGroupLayoutHandle, 1> layouts{bindGroupLayout.Unwrap()};
    auto pipelineLayout = device.CreatePipelineLayout(duct::rhi::PipelineLayoutDesc{
        .bindGroupLayouts = std::span<const duct::rhi::BindGroupLayoutHandle>(layouts),
        .debugName = "public d3d12 stale shader pipeline layout",
    });
    ASSERT_TRUE(pipelineLayout.IsOk()) << pipelineLayout.GetError().Message();

    device.DestroyShaderModule(staleVertexShader);

    const auto vertexBuffers = MakeD3D12FixtureVertexBuffers();
    auto graphicsPipeline = device.CreateGraphicsPipeline(duct::rhi::GraphicsPipelineDesc{
        .vertexShader = staleVertexShader,
        .fragmentShader = fragmentShader.Unwrap(),
        .pipelineLayout = pipelineLayout.Unwrap(),
        .colorAttachmentFormat = duct::rhi::Format::R8G8B8A8_UNorm,
        .vertexBuffers = std::span<const duct::rhi::VertexBufferLayoutDesc>(vertexBuffers),
        .debugName = "public d3d12 stale shader graphics pipeline",
    });

    ASSERT_TRUE(graphicsPipeline.IsErr());
    EXPECT_EQ(graphicsPipeline.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(graphicsPipeline.GetError().Message().find("stale or destroyed ShaderModule handle"),
              std::string_view::npos);

    device.DestroyPipelineLayout(pipelineLayout.Unwrap());
    device.DestroyBindGroupLayout(bindGroupLayout.Unwrap());
    device.DestroyShaderModule(fragmentShader.Unwrap());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration, PublicPipelineLayoutRejectsStaleBindGroupLayout) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    auto& device = *setup.Unwrap().device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    const std::array<duct::rhi::BindGroupLayoutEntry, 1> entries{{
        {
            .binding = 0,
            .type = duct::rhi::BindingType::UniformBuffer,
            .stages = duct::rhi::ShaderStageMask::Vertex,
            .count = 1,
        },
    }};
    auto bindGroupLayout = device.CreateBindGroupLayout(duct::rhi::BindGroupLayoutDesc{
        .bindings = std::span<const duct::rhi::BindGroupLayoutEntry>(entries),
        .debugName = "stale pipeline layout bind group layout",
    });
    ASSERT_TRUE(bindGroupLayout.IsOk()) << bindGroupLayout.GetError().Message();
    const duct::rhi::BindGroupLayoutHandle staleLayout = bindGroupLayout.Unwrap();
    device.DestroyBindGroupLayout(staleLayout);

    const std::array<duct::rhi::BindGroupLayoutHandle, 1> layouts{staleLayout};
    auto pipelineLayout = device.CreatePipelineLayout(duct::rhi::PipelineLayoutDesc{
        .bindGroupLayouts = std::span<const duct::rhi::BindGroupLayoutHandle>(layouts),
        .debugName = "stale d3d12 pipeline layout",
    });

    ASSERT_TRUE(pipelineLayout.IsErr());
    EXPECT_EQ(pipelineLayout.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(pipelineLayout.GetError().Message().find("stale or destroyed BindGroupLayout handle"),
              std::string_view::npos);
}

TEST(D3D12ResourceDrawIntegration, PublicGraphicsPipelineRejectsMismatchedPipelineLayout) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    LiveD3D12Device live = std::move(setup).Unwrap();
    auto& device = *live.device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    const std::vector<std::byte> vertexBytecode = ReadFixture("d1_shader_reflection.vs.dxil");
    const std::vector<std::byte> pixelBytecode = ReadFixture("d1_shader_reflection.ps.dxil");
    ASSERT_FALSE(vertexBytecode.empty());
    ASSERT_FALSE(pixelBytecode.empty());

    auto vertexShader = device.CreateShaderModule(MakeD3D12ShaderDesc(
        std::span<const std::byte>(vertexBytecode), duct::rhi::ShaderStage::Vertex, "VSMain",
        "public d3d12 mismatch vertex shader"));
    if (vertexShader.IsErr() && IsMissingDxCompiler(vertexShader.GetError().Message())) {
        GTEST_SKIP() << vertexShader.GetError().Message();
    }
    ASSERT_TRUE(vertexShader.IsOk()) << vertexShader.GetError().Message();

    auto fragmentShader = device.CreateShaderModule(MakeD3D12ShaderDesc(
        std::span<const std::byte>(pixelBytecode), duct::rhi::ShaderStage::Fragment, "PSMain",
        "public d3d12 mismatch fragment shader"));
    if (fragmentShader.IsErr() && IsMissingDxCompiler(fragmentShader.GetError().Message())) {
        device.DestroyShaderModule(vertexShader.Unwrap());
        GTEST_SKIP() << fragmentShader.GetError().Message();
    }
    ASSERT_TRUE(fragmentShader.IsOk()) << fragmentShader.GetError().Message();

    const std::array<duct::rhi::BindGroupLayoutEntry, 1> incompleteEntries{{
        duct::rhi::BindGroupLayoutEntry{
            .binding = 0,
            .type = duct::rhi::BindingType::UniformBuffer,
            .stages = duct::rhi::ShaderStageMask::Fragment,
            .count = 1,
        },
    }};
    auto bindGroupLayout = device.CreateBindGroupLayout(duct::rhi::BindGroupLayoutDesc{
        .bindings = std::span<const duct::rhi::BindGroupLayoutEntry>(incompleteEntries),
        .debugName = "public d3d12 incomplete pso bind group layout",
    });
    ASSERT_TRUE(bindGroupLayout.IsOk()) << bindGroupLayout.GetError().Message();

    const std::array<duct::rhi::BindGroupLayoutHandle, 1> layouts{bindGroupLayout.Unwrap()};
    auto pipelineLayout = device.CreatePipelineLayout(duct::rhi::PipelineLayoutDesc{
        .bindGroupLayouts = std::span<const duct::rhi::BindGroupLayoutHandle>(layouts),
        .debugName = "public d3d12 incomplete pso pipeline layout",
    });
    ASSERT_TRUE(pipelineLayout.IsOk()) << pipelineLayout.GetError().Message();

    const auto vertexBuffers = MakeD3D12FixtureVertexBuffers();
    auto graphicsPipeline = device.CreateGraphicsPipeline(duct::rhi::GraphicsPipelineDesc{
        .vertexShader = vertexShader.Unwrap(),
        .fragmentShader = fragmentShader.Unwrap(),
        .pipelineLayout = pipelineLayout.Unwrap(),
        .colorAttachmentFormat = duct::rhi::Format::R8G8B8A8_UNorm,
        .vertexBuffers = std::span<const duct::rhi::VertexBufferLayoutDesc>(vertexBuffers),
        .debugName = "public d3d12 mismatched graphics pipeline",
    });

    ASSERT_TRUE(graphicsPipeline.IsErr());
    EXPECT_EQ(graphicsPipeline.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(graphicsPipeline.GetError().Message().find("does not cover shader reflection"),
              std::string_view::npos);

    device.DestroyPipelineLayout(pipelineLayout.Unwrap());
    device.DestroyBindGroupLayout(bindGroupLayout.Unwrap());
    device.DestroyShaderModule(fragmentShader.Unwrap());
    device.DestroyShaderModule(vertexShader.Unwrap());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration,
     PublicPipelineLayoutDestroyedHandleRejectedByCreateGraphicsPipeline) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    auto& device = *setup.Unwrap().device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    auto pipelineLayout = device.CreatePipelineLayout(duct::rhi::PipelineLayoutDesc{
        .debugName = "destroyed public d3d12 pipeline layout",
    });
    ASSERT_TRUE(pipelineLayout.IsOk()) << pipelineLayout.GetError().Message();
    const duct::rhi::PipelineHandle stalePipelineLayout = pipelineLayout.Unwrap();
    device.DestroyPipelineLayout(stalePipelineLayout);

    auto graphicsPipeline = device.CreateGraphicsPipeline(duct::rhi::GraphicsPipelineDesc{
        .vertexShader = duct::rhi::ShaderHandle{0, 1},
        .fragmentShader = duct::rhi::ShaderHandle{1, 1},
        .pipelineLayout = stalePipelineLayout,
        .colorAttachmentFormat = duct::rhi::Format::R8G8B8A8_UNorm,
        .debugName = "stale pipeline layout graphics pipeline",
    });

    ASSERT_TRUE(graphicsPipeline.IsErr());
    EXPECT_EQ(graphicsPipeline.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(
        graphicsPipeline.GetError().Message().find("stale or destroyed PipelineLayout handle"),
        std::string_view::npos);
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration, DeviceShutdownReleasesUndestroyedResourceRecords) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    auto& device = *setup.Unwrap().device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    auto buffer = device.CreateBuffer(MakeBufferDesc());
    ASSERT_TRUE(buffer.IsOk()) << buffer.GetError().Message();

    auto texture = device.CreateTexture(MakeTexture2DDesc());
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();

    const duct::rhi::BufferDesc placedBufferDesc = MakeBufferDesc();
    auto requirements = device.GetPlacedBufferRequirements(placedBufferDesc,
                                                           duct::rhi::GpuMemoryDomain::DeviceLocal);
    ASSERT_TRUE(requirements.IsOk()) << requirements.GetError().Message();
    const auto requirementDesc = requirements.Unwrap();
    auto backingDesc = MakeBackingDesc(requirementDesc, duct::rhi::PlacedResourceKind::Buffer);
    ASSERT_TRUE(backingDesc.IsOk()) << backingDesc.GetError().Message();
    auto backing = device.AllocateBackingBlock(backingDesc.Unwrap());
    ASSERT_TRUE(backing.IsOk()) << backing.GetError().Message();

    duct::rhi::PlacedBufferDesc placedBuffer{
        .backingBlock = backing.Unwrap(),
        .offset = 0,
        .requiredAllocationSize = requirementDesc.requiredAllocationSize,
        .requiredAllocationAlignment = requirementDesc.requiredAllocationAlignment,
        .memoryTypeBits = requirementDesc.memoryCompatibilityMask,
        .buffer = placedBufferDesc,
        .initialState = duct::rhi::ResourceState::CopyDst,
        .initialization = duct::rhi::PlacedResourceInitialization::FullOverwrite,
        .physicalAliasingEnabled = true,
    };
    auto placed = device.CreatePlacedBuffer(placedBuffer);
    ASSERT_TRUE(placed.IsOk()) << placed.GetError().Message();

    EXPECT_TRUE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration, PlacedResourceValidationRejectsIncompatibleBackingBlock) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    auto& device = *setup.Unwrap().device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    const duct::rhi::BufferDesc placedBufferDesc = MakeBufferDesc();
    auto requirements = device.GetPlacedBufferRequirements(placedBufferDesc,
                                                           duct::rhi::GpuMemoryDomain::DeviceLocal);
    ASSERT_TRUE(requirements.IsOk()) << requirements.GetError().Message();
    const auto requirementDesc = requirements.Unwrap();
    auto backingDesc = MakeBackingDesc(requirementDesc, duct::rhi::PlacedResourceKind::Texture);
    ASSERT_TRUE(backingDesc.IsOk()) << backingDesc.GetError().Message();
    auto textureOnlyBacking = device.AllocateBackingBlock(backingDesc.Unwrap());
    ASSERT_TRUE(textureOnlyBacking.IsOk()) << textureOnlyBacking.GetError().Message();

    duct::rhi::PlacedBufferDesc placedBuffer{
        .backingBlock = textureOnlyBacking.Unwrap(),
        .offset = 0,
        .requiredAllocationSize = requirementDesc.requiredAllocationSize,
        .requiredAllocationAlignment = requirementDesc.requiredAllocationAlignment,
        .memoryTypeBits = requirementDesc.memoryCompatibilityMask,
        .buffer = placedBufferDesc,
        .initialState = duct::rhi::ResourceState::Common,
        .initialization = duct::rhi::PlacedResourceInitialization::FullOverwrite,
        .physicalAliasingEnabled = true,
    };
    auto placed = device.CreatePlacedBuffer(placedBuffer);
    ASSERT_TRUE(placed.IsErr());
    EXPECT_NE(placed.GetError().Message().find("does not allow"), std::string_view::npos);

    device.ReleaseBackingBlock(textureOnlyBacking.Unwrap());
}

TEST(D3D12ResourceDrawIntegration, BufferWriteReadRoundTripsOnCpuVisibleReadbackBuffer) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    LiveD3D12Device live = std::move(setup).Unwrap();
    auto& device = *live.device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    const auto source = MakePattern(256);
    auto buffer = device.CreateBuffer(
        MakeTransferBufferDesc(source.size(), duct::rhi::BufferUsage::TransferDst,
                               duct::rhi::MemoryUsage::GpuToCpu, "phase4 readback write/read"));
    ASSERT_TRUE(buffer.IsOk()) << buffer.GetError().Message();

    auto write = device.WriteBuffer(buffer.Unwrap(), 0, std::span<const std::byte>(source));
    ASSERT_TRUE(write.IsOk()) << write.GetError().Message();

    std::vector<std::byte> out(source.size());
    auto read = device.ReadBuffer(buffer.Unwrap(), 0, std::span<std::byte>(out));
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    EXPECT_EQ(out, source);

    device.DestroyBuffer(buffer.Unwrap());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration, BufferToBufferCopyRoundTripsThroughReadback) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    LiveD3D12Device live = std::move(setup).Unwrap();
    auto& device = *live.device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    const auto source = MakePattern(512, 29);
    auto upload = device.CreateBuffer(
        MakeTransferBufferDesc(source.size(), duct::rhi::BufferUsage::TransferSrc,
                               duct::rhi::MemoryUsage::CpuToGpu, "phase4 copy upload"));
    ASSERT_TRUE(upload.IsOk()) << upload.GetError().Message();
    auto readback = device.CreateBuffer(
        MakeTransferBufferDesc(source.size(), duct::rhi::BufferUsage::TransferDst,
                               duct::rhi::MemoryUsage::GpuToCpu, "phase4 copy readback"));
    ASSERT_TRUE(readback.IsOk()) << readback.GetError().Message();

    ASSERT_TRUE(device.WriteBuffer(upload.Unwrap(), 0, std::span<const std::byte>(source)).IsOk());
    auto copy = device.CopyBuffer(upload.Unwrap(), readback.Unwrap(), 0, 0, source.size());
    ASSERT_TRUE(copy.IsOk()) << copy.GetError().Message();

    std::vector<std::byte> out(source.size());
    auto read = device.ReadBuffer(readback.Unwrap(), 0, std::span<std::byte>(out));
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    EXPECT_EQ(out, source);

    device.DestroyBuffer(readback.Unwrap());
    device.DestroyBuffer(upload.Unwrap());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration, CpuVisibleFrameSlotWriteIsAllowedDuringActiveFrame) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    LiveD3D12Device live = std::move(setup).Unwrap();
    auto& device = *live.device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    auto frameBuffer = device.CreateBuffer(MakeBufferDesc(duct::rhi::MemoryUsage::CpuToGpu));
    ASSERT_TRUE(frameBuffer.IsOk()) << frameBuffer.GetError().Message();
    auto begin =
        duct::tests::rendering::BeginPresentationFrame(device, live.primaryPresentationTarget);
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    auto active = std::move(begin).Unwrap();

    const std::array<std::byte, 4> frameBytes{std::byte{0x10}, std::byte{0x20}, std::byte{0x30},
                                              std::byte{0x40}};
    auto write = device.WriteBuffer(frameBuffer.Unwrap(), 0, frameBytes);
    ASSERT_TRUE(write.IsOk()) << write.GetError().Message();

    ASSERT_TRUE(device.AbortPresentationBatch(std::move(active.batch)).IsOk());
    device.DestroyBuffer(frameBuffer.Unwrap());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration, BlockingHelpersRejectActiveFrameUsageExplicitly) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    LiveD3D12Device live = std::move(setup).Unwrap();
    auto& device = *live.device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    auto begin =
        duct::tests::rendering::BeginPresentationFrame(device, live.primaryPresentationTarget);
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    auto active = std::move(begin).Unwrap();

    auto copy = device.CopyBuffer(duct::rhi::BufferHandle{}, duct::rhi::BufferHandle{}, 0, 0, 1);
    ASSERT_TRUE(copy.IsErr());
    EXPECT_EQ(copy.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_NE(copy.GetError().Message().find("FrameGraph"), std::string_view::npos);

    duct::rhi::BufferTextureCopyRegion region{};
    region.width = 1;
    region.height = 1;
    region.depth = 1;
    auto upload =
        device.CopyBufferToTexture(duct::rhi::BufferHandle{}, duct::rhi::TextureHandle{}, region);
    ASSERT_TRUE(upload.IsErr());
    EXPECT_EQ(upload.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_NE(upload.GetError().Message().find("active frame"), std::string_view::npos);

    std::byte readByte{};
    auto read = device.ReadBuffer(duct::rhi::BufferHandle{}, 0, std::span<std::byte>(&readByte, 1));
    ASSERT_TRUE(read.IsErr());
    EXPECT_EQ(read.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_NE(read.GetError().Message().find("active frame"), std::string_view::npos);

    auto readback =
        device.CopyTextureToBuffer(duct::rhi::TextureHandle{}, duct::rhi::BufferHandle{}, region);
    ASSERT_TRUE(readback.IsErr());
    EXPECT_EQ(readback.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_NE(readback.GetError().Message().find("active frame"), std::string_view::npos);

    ASSERT_TRUE(device.AbortPresentationBatch(std::move(active.batch)).IsOk());
}

TEST(D3D12ResourceDrawIntegration, UploadTextureThenReadBackRoundTripsSupportedColorFormats) {
    struct Case {
        duct::rhi::Format format = duct::rhi::Format::Undefined;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t bytesPerPixel = 0;
    };
    const std::array<Case, 4> cases{{
        {.format = duct::rhi::Format::R8G8B8A8_UNorm, .width = 4, .height = 3, .bytesPerPixel = 4},
        {.format = duct::rhi::Format::B8G8R8A8_UNorm, .width = 5, .height = 3, .bytesPerPixel = 4},
        {.format = duct::rhi::Format::R16G16_SFloat, .width = 7, .height = 2, .bytesPerPixel = 4},
        {.format = duct::rhi::Format::R16G16B16A16_SFloat,
         .width = 3,
         .height = 2,
         .bytesPerPixel = 8},
    }};

    for (const Case& testCase : cases) {
        auto setup = CreateLiveD3D12Device();
        if (setup.IsErr()) {
            PrintResultError("CreateLiveD3D12Device", setup);
            GTEST_SKIP() << setup.GetError().Message();
        }
        LiveD3D12Device live = std::move(setup).Unwrap();
        auto& device = *live.device;
        ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

        const std::uint32_t rowTexels =
            D3D12PaddedRowTexels(testCase.width, testCase.bytesPerPixel);
        const auto source =
            MakePaddedPattern(testCase.width, testCase.height, testCase.bytesPerPixel, rowTexels,
                              testCase.width + testCase.bytesPerPixel);

        auto upload = device.CreateBuffer(
            MakeTransferBufferDesc(source.size(), duct::rhi::BufferUsage::TransferSrc,
                                   duct::rhi::MemoryUsage::CpuToGpu, "phase4 texture upload"));
        ASSERT_TRUE(upload.IsOk()) << upload.GetError().Message();
        auto texture = device.CreateTexture(
            MakeTransferTexture2DDesc(testCase.width, testCase.height, testCase.format));
        ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
        auto readback = device.CreateBuffer(
            MakeTransferBufferDesc(source.size(), duct::rhi::BufferUsage::TransferDst,
                                   duct::rhi::MemoryUsage::GpuToCpu, "phase4 texture readback"));
        ASSERT_TRUE(readback.IsOk()) << readback.GetError().Message();

        ASSERT_TRUE(
            device.WriteBuffer(upload.Unwrap(), 0, std::span<const std::byte>(source)).IsOk());

        duct::rhi::BufferTextureCopyRegion region{};
        region.bufferRowLength = rowTexels;
        region.width = testCase.width;
        region.height = testCase.height;
        region.depth = 1;

        auto uploadCopy = device.CopyBufferToTexture(upload.Unwrap(), texture.Unwrap(), region);
        ASSERT_TRUE(uploadCopy.IsOk()) << uploadCopy.GetError().Message();
        auto readbackCopy = device.CopyTextureToBuffer(texture.Unwrap(), readback.Unwrap(), region);
        ASSERT_TRUE(readbackCopy.IsOk()) << readbackCopy.GetError().Message();

        std::vector<std::byte> out(source.size());
        auto read = device.ReadBuffer(readback.Unwrap(), 0, std::span<std::byte>(out));
        ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
        EXPECT_EQ(ExtractTightRows(out, testCase.width, testCase.height, testCase.bytesPerPixel,
                                   rowTexels),
                  ExtractTightRows(source, testCase.width, testCase.height, testCase.bytesPerPixel,
                                   rowTexels));

        device.DestroyBuffer(readback.Unwrap());
        device.DestroyTexture(texture.Unwrap());
        device.DestroyBuffer(upload.Unwrap());
        EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
    }
}

TEST(D3D12ResourceDrawIntegration, TextureUploadRejectsUnalignedTightRowsExplicitly) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    LiveD3D12Device live = std::move(setup).Unwrap();
    auto& device = *live.device;

    auto upload = device.CreateBuffer(
        MakeTransferBufferDesc(64, duct::rhi::BufferUsage::TransferSrc,
                               duct::rhi::MemoryUsage::CpuToGpu, "phase4 row pitch upload"));
    ASSERT_TRUE(upload.IsOk()) << upload.GetError().Message();
    auto texture =
        device.CreateTexture(MakeTransferTexture2DDesc(4, 4, duct::rhi::Format::R8G8B8A8_UNorm));
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();

    duct::rhi::BufferTextureCopyRegion region{};
    region.width = 4;
    region.height = 4;
    region.depth = 1;
    auto copy = device.CopyBufferToTexture(upload.Unwrap(), texture.Unwrap(), region);
    ASSERT_TRUE(copy.IsErr());
    EXPECT_EQ(copy.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(copy.GetError().Message().find("256-byte aligned"), std::string_view::npos);

    device.DestroyTexture(texture.Unwrap());
    device.DestroyBuffer(upload.Unwrap());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12ResourceDrawIntegration, CopyBufferToTextureRejectsMissingTransferUsageExplicitly) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    LiveD3D12Device live = std::move(setup).Unwrap();
    auto& device = *live.device;

    auto upload = device.CreateBuffer(MakeTransferBufferDesc(256, duct::rhi::BufferUsage::Vertex,
                                                             duct::rhi::MemoryUsage::CpuToGpu,
                                                             "phase4 missing transfer upload"));
    ASSERT_TRUE(upload.IsOk()) << upload.GetError().Message();
    auto texture =
        device.CreateTexture(MakeTransferTexture2DDesc(64, 1, duct::rhi::Format::R8G8B8A8_UNorm));
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();

    duct::rhi::BufferTextureCopyRegion region{};
    region.width = 64;
    region.height = 1;
    region.depth = 1;
    auto copy = device.CopyBufferToTexture(upload.Unwrap(), texture.Unwrap(), region);
    ASSERT_TRUE(copy.IsErr());
    EXPECT_EQ(copy.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(copy.GetError().Message().find("TransferSrc"), std::string_view::npos);

    device.DestroyTexture(texture.Unwrap());
    device.DestroyBuffer(upload.Unwrap());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}
