#pragma once

#include "engine/core/error/result_macros.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"
#include <gtest/gtest.h>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace duct::tests::rendering {
using namespace duct::rhi;
#if defined(DUCT_RESOURCE_TEST_D3D12) || defined(DUCT_FORWARD_PIPELINE_TEST_BACKEND_D3D12)
inline constexpr auto kResourceBackend = Backend::D3D12;
inline constexpr auto kResourceSurface = duct::platform::WindowSurfaceIntent::NativeHandleOnly;
#else
inline constexpr auto kResourceBackend = Backend::Vulkan;
inline constexpr auto kResourceSurface = duct::platform::WindowSurfaceIntent::VulkanSurface;
#endif

class RhiResourceContract : public testing::Test {
  protected:
    void RequireIndexedTable() noexcept { indexedTable_ = IndexedTableReservation{}; }

    void SetUp() override {
        auto platform = duct::platform::Platform::Create({.appName = "RHI resource contracts"});
        ASSERT_TRUE(platform.IsOk()) << platform.GetError().Message();
        platform_.emplace(std::move(platform).Unwrap());
        auto window = platform_->CreateWindow(
            {.title = "RHI resource contracts",
             .width = 64,
             .height = 64,
             .surfaceIntent = kResourceSurface,
             .initialVisibility = duct::platform::WindowInitialVisibility::Deferred});
        ASSERT_TRUE(window.IsOk()) << window.GetError().Message();
        window_.emplace(std::move(window).Unwrap());
        Config config;
        config.preferredBackend = kResourceBackend;
        config.validationPolicy = ValidationPolicy::Required;
        config.indexedTable = indexedTable_;
        config.forceSingleQueue = forceSingleQueue_;
        auto created = CreateDevice(config, *window_);
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        auto result = std::move(created).Unwrap();
        device_ = std::move(result.device);
        target_ = result.primaryPresentationTarget;
        diagnostics_.Arm(*device_, kResourceBackend);
    }

    void TearDown() override {
        if (!device_) {
            return;
        }
        if (batch_.has_value()) {
            auto aborted = device_->AbortPresentationBatch(std::move(*batch_));
            EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
            batch_.reset();
        }
        device_->WaitIdle();
        for (auto group : bindGroups_)
            device_->FreeBindGroup(group);
        for (const auto pipeline : computePipelines_) {
            device_->DestroyComputePipeline(pipeline);
        }
        for (const auto pipeline : pipelines_) {
            device_->DestroyGraphicsPipeline(pipeline);
        }
        for (const auto layout : layouts_) {
            device_->DestroyPipelineLayout(layout);
        }
        for (auto layout : bindGroupLayouts_)
            device_->DestroyBindGroupLayout(layout);
        for (const auto shader : shaders_) {
            device_->DestroyShaderModule(shader);
        }
        for (const auto buffer : buffers_) {
            device_->DestroyBuffer(buffer);
        }
        for (const auto texture : textures_) {
            device_->DestroyTexture(texture);
        }
        for (const auto sampler : samplers_) {
            device_->DestroySampler(sampler);
        }
        device_->WaitIdle();
        EXPECT_FALSE(device_->CaptureResourceLeakReport().HasLeaks());
        device_.reset();
    }

    auto Buffer(const BufferDesc& desc) -> BufferHandle {
        auto result = device_->CreateBuffer(desc);
        EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
        if (result.IsErr()) {
            return {};
        }
        buffers_.push_back(result.Unwrap());
        return buffers_.back();
    }

    auto BeginCommands() -> CommandList* {
        const PresentationTargetRequest request{.target = target_};
        auto begin = device_->BeginPresentationBatch(std::span{&request, 1});
        EXPECT_TRUE(begin.IsOk()) << begin.GetError().Message();
        if (begin.IsErr()) {
            return nullptr;
        }
        auto outcome = std::move(begin).Unwrap();
        auto* active = std::get_if<PresentationBatchActive>(&outcome);
        EXPECT_NE(active, nullptr);
        if (!active) {
            return nullptr;
        }
        batch_.emplace(std::move(active->batch));
        auto commands = device_->BeginCommandList();
        EXPECT_TRUE(commands.IsOk()) << commands.GetError().Message();
        if (commands.IsErr()) {
            return nullptr;
        }
        auto begun = commands.Unwrap()->Begin();
        EXPECT_TRUE(begun.IsOk()) << begun.GetError().Message();
        return begun.IsOk() ? commands.Unwrap() : nullptr;
    }

    auto SubmitFixtureCommands(CommandList& commands, GpuProgressValue* progress = nullptr,
                               std::span<const QueuePoint> waits = {}) -> bool {
        auto info = device_->GetPresentationTargetInfo(target_);
        EXPECT_TRUE(info.IsOk());
        if (info.IsErr())
            return false;
        RenderingInfo rendering;
        rendering.colorAttachment.target = {.kind =
                                                RenderingAttachmentTargetKind::PresentationTarget,
                                            .presentationTarget = target_};
        rendering.colorAttachment.format = info.Unwrap().colorFormat;
        rendering.colorAttachment.finalState = ResourceState::Present;
        rendering.renderWidth = info.Unwrap().width;
        rendering.renderHeight = info.Unwrap().height;
        EXPECT_TRUE(commands.BeginRendering(rendering).IsOk());
        EXPECT_TRUE(commands.EndRendering().IsOk());
        EXPECT_TRUE(commands.End().IsOk());
        auto submit = waits.empty()
                          ? device_->SubmitAndPresent(std::move(*batch_), commands)
                          : device_->SubmitAndPresentAfter(std::move(*batch_), commands, waits);
        batch_.reset();
        EXPECT_TRUE(submit.IsOk()) << FormatError(submit.GetError());
        if (progress && submit.IsOk()) {
            const auto* tracked = std::get_if<SubmittedPresentationBatch>(&submit.Unwrap());
            EXPECT_NE(tracked, nullptr);
            if (tracked)
                *progress = tracked->Progress();
        }
        return submit.IsOk() && !HasFailure();
    }

    auto SubmitAndWait(CommandList& commands, GpuProgressValue* progress = nullptr,
                       std::span<const QueuePoint> waits = {}) -> bool {
        const auto frame = device_->GetFrameResourceContext();
        EXPECT_TRUE(frame.IsOk());
        if (frame.IsErr() || !SubmitFixtureCommands(commands, progress, waits))
            return false;
        EXPECT_TRUE(device_->WaitForFrameCompletion(frame.Unwrap()).IsOk());
        return !HasFailure();
    }

    template <typename T> void ExpectInvalid(const duct::Result<T>& result) {
        ASSERT_TRUE(result.IsErr());
        EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData) << result.GetError().Message();
    }

    std::optional<duct::platform::Platform> platform_;
    std::optional<IndexedTableReservation> indexedTable_;
    bool forceSingleQueue_ = false;
    std::optional<duct::platform::Window> window_;
    duct::tests::rendering::RequiredValidationDiagnosticsGuard diagnostics_;
    std::unique_ptr<Device> device_;
    PresentationTargetHandle target_;
    std::optional<PresentationBatch> batch_;
    std::vector<BufferHandle> buffers_;
    std::vector<TextureHandle> textures_;
    std::vector<SamplerHandle> samplers_;
    std::vector<PipelineHandle> pipelines_;
    std::vector<PipelineHandle> computePipelines_;
    std::vector<PipelineHandle> layouts_;
    std::vector<BindGroupHandle> bindGroups_;
    std::vector<BindGroupLayoutHandle> bindGroupLayouts_;
    std::vector<ShaderHandle> shaders_;
};

} // namespace duct::tests::rendering
