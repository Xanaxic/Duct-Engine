#include "engine/application/scene_render_path_adapter.h"
#include "engine/application/prepared_render_frame_cleanup.h"
#include "engine/application/product_render_frame_driver_detail.h"
#include "engine/application/render_frame_resource_binding.h"
#include "engine/application/render_path.h"
#include "engine/application/render_path_runtime_contract.h"
#include "engine/application/rhi_frame_retirement_waiter.h"
#include "engine/core/error/error_code.h"
#include "engine/platform/platform.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using duct::ErrorCode;
using duct::Result;
using duct::app::EngineContext;
using duct::app::IFrameLifecyclePath;
using duct::app::IFramePhysicalizationPath;
using duct::app::IRenderPath;
using duct::app::RenderFrameResourceContext;
using duct::app::RenderPathRuntimeContract;
using duct::app::RenderPathShutdownContext;
using duct::render::FrameBackPressurePolicy;
using duct::render::FramesInFlightConfig;
using duct::render::FrameToken;
using duct::render::OwnerThreadAccessPolicy;
using duct::render::OwnerThreadToken;
using duct::render::RenderExtent2D;
using duct::render::RenderFrameAbortReason;
using duct::render::RenderFrameBeginDesc;
using duct::render::RenderFrameKind;
using duct::render::RenderFrameLifecycle;
using duct::render::RenderFrameLifecycleDesc;
using duct::render::RenderFrameSerial;
using duct::render::RenderOutputDesc;
using duct::render::RenderOutputId;
using duct::render::RenderOutputKind;
using duct::render::RenderOutputSetDesc;
using duct::render::RenderSurfaceId;
using duct::render::RenderViewportExtentPolicy;
using duct::tests::rendering::MockDevice;

constexpr OwnerThreadToken kOwner{1};

[[nodiscard]] auto MakeOutputSet() -> RenderOutputSetDesc {
    RenderOutputSetDesc outputSet;
    outputSet.outputs.push_back(RenderOutputDesc{
        .outputId = RenderOutputId{"test.swapchain"},
        .surfaceId = RenderSurfaceId{"test.surface"},
        .kind = RenderOutputKind::Swapchain,
        .format = duct::rhi::Format::B8G8R8A8_UNorm,
        .extent = RenderExtent2D{.width = 1280, .height = 720},
        .extentPolicy = RenderViewportExtentPolicy::SameFrameLayoutResolved,
    });
    return outputSet;
}

class TestRetirementWaiter final : public duct::render::IFrameRetirementWaiter {
  public:
    auto WaitForFrameRetirement(RenderFrameSerial serial) -> Result<void> override {
        ++waitCount_;
        lastWaitedSerial_ = serial;
        if (!completedSerial_.has_value() || completedSerial_->value != serial.value) {
            return Result<void>::Err(ErrorCode::InvalidData, "test GPU frame has not completed yet",
                                     duct::ErrorSubsystem::Application);
        }
        completedSerial_.reset();
        return Result<void>::Ok();
    }

    void CompleteGpuFrame(RenderFrameSerial serial) { completedSerial_ = serial; }

    [[nodiscard]] auto WaitCount() const noexcept -> std::uint32_t { return waitCount_; }
    [[nodiscard]] auto LastWaitedSerial() const noexcept -> RenderFrameSerial {
        return lastWaitedSerial_;
    }

  private:
    std::optional<RenderFrameSerial> completedSerial_;
    RenderFrameSerial lastWaitedSerial_{};
    std::uint32_t waitCount_ = 0;
};

struct TestRenderPathFailureConfig {
    bool failUiDiscard = false;
    bool failRuntimeEnd = false;
    bool failTick = false;
    bool recoverableTickFailure = false;
    bool failPrepareSubmission = false;
    bool failEarlyLifecycleAbort = false;
    bool physicalizeFrame = false;
    bool failPhysicalize = false;
    bool failExecute = false;
    bool failPhysicalizedAbort = false;
    bool buildTransientBuffer = false;
    bool failConfirmSubmission = false;
    bool failPhysicalizedSubmit = false;
    bool failPresent = false;
};

class TestSceneRuntimeLifecyclePath final : public IRenderPath,
                                            public IFrameLifecyclePath,
                                            public IFramePhysicalizationPath {
  public:
    explicit TestSceneRuntimeLifecyclePath(TestRenderPathFailureConfig cleanupFailures = {})
        : cleanupFailures_(cleanupFailures) {
        auto created = RenderFrameLifecycle::Create(RenderFrameLifecycleDesc{
            .framesInFlight = FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
            .backPressurePolicy = FrameBackPressurePolicy::WaitForRetirement,
            .ownerThreadPolicy = OwnerThreadAccessPolicy::SingleOwnerThread,
            .ownerToken = kOwner,
            .retirementWaiter = &retirementWaiter_,
        });
        lifecycle_ = std::move(created).Unwrap();
    }

    [[nodiscard]] auto Name() const noexcept -> std::string_view override {
        return "test.lifecycle";
    }

    auto Tick(EngineContext&) -> Result<void> override {
        if (cleanupFailures_.failTick) {
            return Result<void>::Err(ErrorCode::BackendFailure, "test tick failed",
                                     duct::ErrorSubsystem::Application);
        }
        if (cleanupFailures_.recoverableTickFailure && !recoverableTickFailureEmitted_) {
            recoverableTickFailureEmitted_ = true;
            recoverableFrameFailure_.emplace(ErrorCode::BackendFailure,
                                             "test recoverable tick failure",
                                             duct::ErrorSubsystem::Application);
        }
        return Result<void>::Ok();
    }

    auto TakeRecoverableFrameFailure() -> std::optional<duct::Error> override {
        auto failure = std::move(recoverableFrameFailure_);
        recoverableFrameFailure_.reset();
        return failure;
    }

    auto BuildFrameGraph(duct::app::RenderPathFrameContext& context) -> Result<void> override {
        if (cleanupFailures_.failExecute) {
            return context.frameGraph.GetBuilder().BeginPass(
                "test_execute_failure", duct::frame_graph::PassType::Graphics,
                [](duct::frame_graph::ExecuteContext&) {
                    return Result<void>::Err(ErrorCode::BackendFailure,
                                             "test frame graph execute failed",
                                             duct::ErrorSubsystem::Application);
                });
        }
        if (cleanupFailures_.buildTransientBuffer) {
            duct::frame_graph::FrameGraphBufferDesc desc;
            desc.sizeBytes = 4096;
            desc.usage = duct::rhi::BufferUsage::Storage;
            desc.memoryUsage = duct::rhi::MemoryUsage::GpuOnly;
            desc.initialState = duct::rhi::ResourceState::Common;
            desc.debugName = "test_contract_transient";
            auto transient = context.frameGraph.GetBuilder().CreateBuffer(desc);
            if (transient.IsErr()) {
                return Result<void>::Err(std::move(transient).TakeError());
            }
            auto pass = context.frameGraph.GetBuilder().BeginPass(
                "test_contract_transient_write", duct::frame_graph::PassType::Compute,
                [](duct::frame_graph::ExecuteContext&) { return Result<void>::Ok(); });
            if (pass.IsErr()) {
                return pass;
            }
            return context.frameGraph.GetBuilder().Write(
                transient.Unwrap(), duct::rhi::ResourceState::ShaderWrite,
                duct::frame_graph::FrameAccessStage::ComputeShader,
                duct::frame_graph::FrameQueueIntent::Compute);
        }
        return Result<void>::Ok();
    }

    void OnFramebufferResized(EngineContext&, std::uint32_t, std::uint32_t) override {}

    void Shutdown(RenderPathShutdownContext) override {}

    auto BeginRenderFrame(EngineContext&) -> Result<void> override {
        auto token = lifecycle_->BeginFrame(RenderFrameBeginDesc{
            .kind = RenderFrameKind::Scene,
            .ownerToken = kOwner,
            .outputSet = MakeOutputSet(),
        });
        if (token.IsErr()) {
            return Result<void>::Err(std::move(token).TakeError());
        }
        activeToken_ = std::move(token).Unwrap();
        auto serial = activeToken_->GetFrameSerial();
        if (serial.IsErr()) {
            return Result<void>::Err(std::move(serial).TakeError());
        }
        activeSerial_ = serial.Unwrap();
        return Result<void>::Ok();
    }

    auto BindFrameResourceContext(RenderFrameResourceContext context) -> Result<void> override {
        auto valid =
            duct::app::ValidateRenderFrameResourceBinding(duct::app::FrameResourceBindingDesc{
                .ownerName = "TestManagedLifecyclePath",
                .activeToken = activeToken_.has_value() ? &*activeToken_ : nullptr,
                .expectedFramesInFlight = 2,
                .context = context,
            });
        if (valid.IsErr()) {
            return valid;
        }
        activeFrameResource_ = context;
        return Result<void>::Ok();
    }

    auto AcquireFrameOutputs(EngineContext&) -> Result<void> override {
        return lifecycle_->AcquireOutputs(*activeToken_);
    }

    auto BeginFrameGraphBuild(EngineContext&) -> Result<void> override {
        return lifecycle_->BeginGraphBuild(*activeToken_);
    }

    auto AbortRenderFrame(RenderFrameAbortReason reason) -> Result<void> override {
        auto aborted = lifecycle_->Abort(*activeToken_, reason);
        activeToken_.reset();
        activeFrameResource_.reset();
        auto retired = lifecycle_->RetireFrame(activeSerial_);
        auto canceled = lifecycle_->CancelUnsubmittedFrame(activeSerial_);
        if (aborted.IsErr()) {
            return aborted;
        }
        if (retired.IsErr()) {
            return retired;
        }
        if (canceled.IsErr()) {
            return canceled;
        }
        if (cleanupFailures_.failEarlyLifecycleAbort) {
            return Result<void>::Err(ErrorCode::BackendFailure, "test early lifecycle abort failed",
                                     duct::ErrorSubsystem::Application);
        }
        return Result<void>::Ok();
    }

    auto AbortPreparedFrame(RenderFrameAbortReason reason)
        -> Result<void> override {
        (void)reason;
        std::vector<duct::Error> cleanupFailures;
        ++uiDiscardAttempts_;
        if (cleanupFailures_.failUiDiscard) {
            cleanupFailures.emplace_back(ErrorCode::BackendFailure, "test UI discard failed",
                                         duct::ErrorSubsystem::Application);
        }
        ++runtimeEndAttempts_;
        runtimeFrameEnds_.push_back(false);
        if (cleanupFailures_.failRuntimeEnd) {
            cleanupFailures.emplace_back(ErrorCode::BackendFailure, "test runtime EndFrame failed",
                                         duct::ErrorSubsystem::Application);
        }
        auto cleanup = duct::app::detail::CompletePreparedRenderFrameAbort(
            *lifecycle_, activeSerial_, std::move(cleanupFailures), "test render path");
        activeToken_.reset();
        activeFrameResource_.reset();
        return cleanup;
    }

    auto NotifySubmittedFrameDeviceLost(std::string_view message) -> Result<void> override {
        auto notify = lifecycle_->NotifyDeviceLost(std::string(message));
        activeToken_.reset();
        activeFrameResource_.reset();
        return notify;
    }

    auto PrepareRenderFrameSubmission() -> Result<void> override {
        if (cleanupFailures_.failPrepareSubmission) {
            return Result<void>::Err(ErrorCode::BackendFailure,
                                     "test submission preparation failed",
                                     duct::ErrorSubsystem::Application);
        }
        return lifecycle_->PrepareSubmission(*activeToken_);
    }

    auto PhysicalizeFrameGraph(duct::frame_graph::FrameGraph&, RenderFrameResourceContext,
                               duct::rhi::GpuRetirementToken)
        -> Result<duct::frame_graph::FrameGraphPhysicalization> override {
        if (cleanupFailures_.failPhysicalize) {
            return Result<duct::frame_graph::FrameGraphPhysicalization>::Err(
                ErrorCode::BackendFailure, "test physicalize failed",
                duct::ErrorSubsystem::Application);
        }
        duct::frame_graph::FrameGraphPhysicalization physicalization;
        if (cleanupFailures_.physicalizeFrame) {
            physicalization.textureHandles.emplace(1U, duct::rhi::TextureHandle{1U, 1U});
        }
        return Result<duct::frame_graph::FrameGraphPhysicalization>::Ok(std::move(physicalization));
    }

    auto SubmitPhysicalizedFrame(RenderFrameResourceContext, duct::rhi::GpuRetirementToken)
        -> Result<void> override {
        ++physicalizedSubmitAttempts_;
        if (cleanupFailures_.failPhysicalizedSubmit) {
            return Result<void>::Err(ErrorCode::BackendFailure,
                                     "test physicalized frame submit failed",
                                     duct::ErrorSubsystem::Application);
        }
        return Result<void>::Ok();
    }

    auto AbortPhysicalizedFrame(RenderFrameResourceContext, duct::rhi::GpuRetirementToken)
        -> Result<void> override {
        ++physicalizedAbortAttempts_;
        if (cleanupFailures_.failPhysicalizedAbort) {
            return Result<void>::Err(ErrorCode::BackendFailure,
                                     "test physicalized frame abort failed",
                                     duct::ErrorSubsystem::Application);
        }
        return Result<void>::Ok();
    }

    auto ConfirmRenderFrameGpuSubmission() -> Result<void> override {
        if (cleanupFailures_.failConfirmSubmission) {
            return Result<void>::Err(ErrorCode::BackendFailure,
                                     "test submission confirmation failed",
                                     duct::ErrorSubsystem::Application);
        }
        auto confirmed = lifecycle_->ConfirmGpuSubmission(activeSerial_);
        if (confirmed.IsOk()) {
            runtimeFrameEnds_.push_back(true);
        }
        return confirmed;
    }

    auto PresentRenderFrame() -> Result<void> override {
        ++presentAttempts_;
        if (cleanupFailures_.failPresent) {
            return Result<void>::Err(ErrorCode::BackendFailure, "test lifecycle present failed",
                                     duct::ErrorSubsystem::Application);
        }
        return lifecycle_->Present();
    }

    auto RetireRenderFrame() -> Result<void> override {
        if (!activeFrameResource_.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidData, "missing RHI frame resource",
                                     duct::ErrorSubsystem::Application);
        }
        auto retired = lifecycle_->RetireFrame(activeSerial_);
        activeToken_.reset();
        activeFrameResource_.reset();
        if (retired.IsErr()) {
            return retired;
        }
        return Result<void>::Ok();
    }

    auto CurrentRenderFrameSlot() const -> Result<std::uint32_t> override {
        if (!activeToken_.has_value()) {
            return Result<std::uint32_t>::Err(ErrorCode::InvalidData, "missing active token",
                                              duct::ErrorSubsystem::Application);
        }
        if (!activeFrameResource_.has_value()) {
            return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                              "missing frame resource binding",
                                              duct::ErrorSubsystem::Application);
        }
        return Result<std::uint32_t>::Ok(activeFrameResource_->frameSlot);
    }

    void CompleteGpuFrame(RenderFrameSerial serial) { retirementWaiter_.CompleteGpuFrame(serial); }

    [[nodiscard]] auto WaitCount() const noexcept -> std::uint32_t {
        return retirementWaiter_.WaitCount();
    }

    [[nodiscard]] auto LifecycleState() const noexcept -> duct::render::RenderFrameLifecycleState {
        return lifecycle_->State();
    }

    [[nodiscard]] auto InFlightCount() const noexcept -> std::uint32_t {
        return lifecycle_->InFlightCount();
    }

    [[nodiscard]] auto MarkGpuFenceRetired(RenderFrameSerial serial) -> Result<void> {
        return lifecycle_->MarkGpuFenceRetired(serial);
    }

    [[nodiscard]] auto RuntimeFrameEnds() const noexcept -> const std::vector<bool>& {
        return runtimeFrameEnds_;
    }

    [[nodiscard]] auto UiDiscardAttempts() const noexcept -> std::uint32_t {
        return uiDiscardAttempts_;
    }

    [[nodiscard]] auto RuntimeEndAttempts() const noexcept -> std::uint32_t {
        return runtimeEndAttempts_;
    }

    [[nodiscard]] auto PresentAttempts() const noexcept -> std::uint32_t {
        return presentAttempts_;
    }

    [[nodiscard]] auto PhysicalizedAbortAttempts() const noexcept -> std::uint32_t {
        return physicalizedAbortAttempts_;
    }

    [[nodiscard]] auto PhysicalizedSubmitAttempts() const noexcept -> std::uint32_t {
        return physicalizedSubmitAttempts_;
    }

  private:
    TestRenderPathFailureConfig cleanupFailures_;
    std::optional<duct::Error> recoverableFrameFailure_;
    bool recoverableTickFailureEmitted_ = false;
    TestRetirementWaiter retirementWaiter_;
    std::optional<RenderFrameLifecycle> lifecycle_;
    std::optional<FrameToken> activeToken_;
    std::optional<RenderFrameResourceContext> activeFrameResource_;
    RenderFrameSerial activeSerial_{};
    std::vector<bool> runtimeFrameEnds_;
    std::uint32_t uiDiscardAttempts_ = 0;
    std::uint32_t runtimeEndAttempts_ = 0;
    std::uint32_t presentAttempts_ = 0;
    std::uint32_t physicalizedAbortAttempts_ = 0;
    std::uint32_t physicalizedSubmitAttempts_ = 0;
};

struct TestRenderRuntime {
    TestSceneRuntimeLifecyclePath* path = nullptr;
    RenderPathRuntimeContract contract;
};

class TestSupplementalRenderPath final : public IRenderPath,
                                         public duct::app::ISupplementalPresentationPath {
  public:
    [[nodiscard]] auto Name() const noexcept -> std::string_view override {
        return "test.supplemental";
    }
    auto Tick(EngineContext&) -> Result<void> override { return Result<void>::Ok(); }
    auto BuildFrameGraph(duct::app::RenderPathFrameContext& context) -> Result<void> override {
        ++buildCount;
        primaryWasAcquired = context.FindAcquiredPresentationTarget(
                                 context.engine.primaryPresentationTarget) != nullptr;
        acquired.clear();
        unavailable.clear();
        for (const auto& fact : context.acquiredPresentationTargets) {
            acquired.push_back(fact.target);
        }
        for (const auto& fact : context.unavailablePresentationTargets) {
            unavailable.push_back(fact.target);
        }
        return Result<void>::Ok();
    }
    void OnFramebufferResized(EngineContext&, std::uint32_t, std::uint32_t) override {}
    void Shutdown(RenderPathShutdownContext) override {}

    bool OwnsSupplementalWindow(duct::platform::WindowId window) const noexcept override {
        return window == supplementalWindow;
    }
    auto CollectPresentationTargets(EngineContext&)
        -> Result<std::vector<duct::rhi::PresentationTargetHandle>> override {
        return Result<std::vector<duct::rhi::PresentationTargetHandle>>::Ok(collectedTargets);
    }
    auto OnSupplementalFrameOutcome(
        EngineContext&, const duct::app::SupplementalFrameOutcome& result)
        -> Result<void> override {
        ++reportCount;
        callOrder.push_back("report");
        reports.push_back(result);
        if (failReport) {
            return Result<void>::Err(ErrorCode::BackendFailure, "test supplemental report failed",
                                     duct::ErrorSubsystem::Application);
        }
        return Result<void>::Ok();
    }
    auto ServiceSupplementalRetirements(EngineContext&)
        -> Result<void> override {
        ++retirementSafePointCount;
        callOrder.push_back("retirement-safe-point");
        if (failRetirementSafePoint) {
            return Result<void>::Err(ErrorCode::BackendFailure,
                                     "test supplemental retirement safe point failed",
                                     duct::ErrorSubsystem::Application);
        }
        return Result<void>::Ok();
    }

    duct::platform::WindowId supplementalWindow{2, 1};
    std::vector<duct::rhi::PresentationTargetHandle> collectedTargets;
    std::vector<duct::rhi::PresentationTargetHandle> acquired;
    std::vector<duct::rhi::PresentationTargetHandle> unavailable;
    std::vector<duct::app::SupplementalFrameOutcome> reports;
    std::uint32_t buildCount = 0;
    std::uint32_t reportCount = 0;
    std::uint32_t retirementSafePointCount = 0;
    bool primaryWasAcquired = false;
    bool failReport = false;
    bool failRetirementSafePoint = false;
    std::vector<std::string> callOrder;
};

struct TestSupplementalRuntime {
    TestSupplementalRenderPath* path = nullptr;
    RenderPathRuntimeContract contract;
};

[[nodiscard]] auto MakeSupplementalRuntime(duct::rhi::PresentationTargetHandle target)
    -> TestSupplementalRuntime {
    auto path = std::make_unique<TestSupplementalRenderPath>();
    path->collectedTargets.push_back(target);
    auto* borrowedPath = path.get();
    auto contract = RenderPathRuntimeContract::CreateLabOrTest(std::move(path));
    return TestSupplementalRuntime{.path = borrowedPath, .contract = std::move(contract).Unwrap()};
}

[[nodiscard]] auto MakeTestRenderRuntime(TestRenderPathFailureConfig failures = {})
    -> TestRenderRuntime {
    auto path = std::make_unique<TestSceneRuntimeLifecyclePath>(failures);
    auto* borrowedPath = path.get();
    auto contract = RenderPathRuntimeContract::CreateManagedPhysicalized(std::move(path));
    return TestRenderRuntime{.path = borrowedPath, .contract = std::move(contract).Unwrap()};
}

[[nodiscard]] auto MakeTestImportedRuntime(TestRenderPathFailureConfig failures = {})
    -> TestRenderRuntime {
    auto path = std::make_unique<TestSceneRuntimeLifecyclePath>(failures);
    auto* borrowedPath = path.get();
    auto contract = RenderPathRuntimeContract::CreateManagedImported(std::move(path));
    return TestRenderRuntime{.path = borrowedPath, .contract = std::move(contract).Unwrap()};
}

[[nodiscard]] auto MakeProductContext(const MockDevice& device) -> EngineContext {
    return EngineContext{
        .primaryPresentationTarget = device.PrimaryPresentationTarget(),
    };
}

[[nodiscard]] auto MakeSupplementalProductContext(MockDevice& device,
                                                  duct::platform::Platform& platform)
    -> EngineContext {
    return EngineContext{
        .platform = &platform,
        .primaryWindowId = duct::platform::WindowId{0, 1},
        .rhiDevice = &device,
        .primaryPresentationTarget = device.PrimaryPresentationTarget(),
    };
}

} // namespace

TEST(ApplicationRenderPathLifecycle, SceneProductSetupFailsWithoutRhiInsteadOfFallbackClear) {
    EngineContext context{};
    auto result = duct::app::ValidateSceneProductRenderSetup(context);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(ApplicationRenderPathLifecycle, AbortBeforeRhiFrameBindingRetiresTokenAndSlotImmediately) {
    TestSceneRuntimeLifecyclePath path;
    EngineContext context{};

    ASSERT_TRUE(path.BeginRenderFrame(context).IsOk());
    ASSERT_TRUE(path.AbortRenderFrame(RenderFrameAbortReason::ValidationFailed).IsOk());

    ASSERT_TRUE(path.BeginRenderFrame(context).IsOk())
        << "CPU-only abort has no submitted GPU frame and may retire immediately";
    ASSERT_TRUE(path.AbortRenderFrame(RenderFrameAbortReason::ValidationFailed).IsOk());
}

TEST(ApplicationRenderPathLifecycle, AbortAfterRhiFrameBindingCancelsWithoutGpuRetirement) {
    TestSceneRuntimeLifecyclePath path;
    EngineContext context{};

    ASSERT_TRUE(path.BeginRenderFrame(context).IsOk());
    ASSERT_TRUE(path.BindFrameResourceContext(RenderFrameResourceContext{
                                                  .frameSlot = 0,
                                                  .framesInFlight = 2,
                                                  .frameSerial = 1,
                                              })
                    .IsOk());
    ASSERT_TRUE(path.AcquireFrameOutputs(context).IsOk());
    ASSERT_TRUE(path.BeginFrameGraphBuild(context).IsOk());
    ASSERT_TRUE(path.CurrentRenderFrameSlot().IsOk());
    ASSERT_TRUE(path.AbortRenderFrame(RenderFrameAbortReason::ValidationFailed).IsOk());
    EXPECT_TRUE(path.CurrentRenderFrameSlot().IsErr());

    ASSERT_TRUE(path.BeginRenderFrame(context).IsOk())
        << "Binding a frame slot does not imply that GPU work was submitted";
    EXPECT_EQ(path.WaitCount(), 0U);
    ASSERT_TRUE(path.BindFrameResourceContext(RenderFrameResourceContext{
                                                  .frameSlot = 1,
                                                  .framesInFlight = 2,
                                                  .frameSerial = 2,
                                              })
                    .IsOk());
    ASSERT_TRUE(path.AcquireFrameOutputs(context).IsOk());
    ASSERT_TRUE(path.BeginFrameGraphBuild(context).IsOk());
    ASSERT_TRUE(path.AbortRenderFrame(RenderFrameAbortReason::ValidationFailed).IsOk());
}

TEST(ApplicationRenderPathLifecycle, EarlyFailurePreservesRootWhenCleanupSucceeds) {
    MockDevice device;
    auto runtime = MakeTestRenderRuntime(TestRenderPathFailureConfig{
        .failTick = true,
    });
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Message(), "test tick failed");
    EXPECT_TRUE(rendered.GetError().RelatedErrors().empty());
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle,
     RecoverableFrameFailureAbortsUnsubmittedFrameAndRunsTheNextFrame) {
    MockDevice device;
    auto runtime = MakeTestRenderRuntime(TestRenderPathFailureConfig{
        .recoverableTickFailure = true,
    });
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto recovered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(recovered.IsOk()) << recovered.GetError().Message();
    const auto* notPresented = std::get_if<duct::app::RenderFrameNotPresented>(&recovered.Unwrap());
    ASSERT_NE(notPresented, nullptr);
    EXPECT_EQ(notPresented->reason,
              duct::app::FrameNotPresentedReason::RecoverableRenderPathFailure);
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.PhysicalizedAbortAttempts(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::Idle);

    auto next = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);
    ASSERT_TRUE(next.IsOk()) << next.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<duct::app::RenderFramePresented>(next.Unwrap()));
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle, RecoverableFrameFailureStillExposesCleanupFailure) {
    MockDevice device;
    auto runtime = MakeTestRenderRuntime(TestRenderPathFailureConfig{
        .recoverableTickFailure = true,
        .failEarlyLifecycleAbort = true,
    });
    auto context = MakeProductContext(device);

    auto recovered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(recovered.IsErr());
    EXPECT_EQ(recovered.GetError().Message(), "test recoverable tick failure");
    ASSERT_EQ(recovered.GetError().RelatedErrors().size(), 1U);
    EXPECT_EQ(recovered.GetError().RelatedErrors()[0].Message(),
              "test early lifecycle abort failed");
}

TEST(ApplicationRenderPathLifecycle, EarlyFailurePreservesSingleLifecycleCleanupFailure) {
    MockDevice device;
    auto runtime = MakeTestRenderRuntime(TestRenderPathFailureConfig{
        .failTick = true,
        .failEarlyLifecycleAbort = true,
    });
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Message(), "test tick failed");
    ASSERT_EQ(rendered.GetError().RelatedErrors().size(), 1U);
    EXPECT_EQ(rendered.GetError().RelatedErrors()[0].Message(),
              "test early lifecycle abort failed");
    ASSERT_EQ(rendered.GetError().RelatedErrors()[0].Contexts().size(), 1U);
    EXPECT_EQ(rendered.GetError().RelatedErrors()[0].Contexts()[0].message,
              "Render lifecycle abort during early render cleanup failed");
}

TEST(ApplicationRenderPathLifecycle,
     EarlyFailurePreservesPhysicalizedAndLifecycleCleanupFailureOrder) {
    MockDevice device;
    auto runtime = MakeTestRenderRuntime(TestRenderPathFailureConfig{
        .failPrepareSubmission = true,
        .failEarlyLifecycleAbort = true,
        .physicalizeFrame = true,
        .failPhysicalizedAbort = true,
    });
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Message(), "test submission preparation failed");
    ASSERT_EQ(rendered.GetError().RelatedErrors().size(), 2U);
    EXPECT_EQ(rendered.GetError().RelatedErrors()[0].Message(),
              "test physicalized frame abort failed");
    ASSERT_EQ(rendered.GetError().RelatedErrors()[0].Contexts().size(), 1U);
    EXPECT_EQ(rendered.GetError().RelatedErrors()[0].Contexts()[0].message,
              "Physicalized frame abort after lifecycle prepare failure failed");
    EXPECT_EQ(rendered.GetError().RelatedErrors()[1].Message(),
              "test early lifecycle abort failed");
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 1U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.PhysicalizedAbortAttempts(), 1U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle, ProductDriverNotSubmittedFailureCancelsPreparedFrame) {
    MockDevice device;
    device.SetSubmitAndPresentBehavior(
        duct::tests::rendering::MockSubmitAndPresentBehavior::NotSubmittedFailure);
    auto runtime = MakeTestRenderRuntime(TestRenderPathFailureConfig{
        .physicalizeFrame = true,
    });
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    EXPECT_TRUE(rendered.IsErr());
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U)
        << "SubmitAndPresent consumes the active RHI frame even when no GPU work was submitted";
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(path.PhysicalizedAbortAttempts(), 1U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::Idle);
    EXPECT_EQ(path.InFlightCount(), 0U);
    EXPECT_EQ(path.RuntimeFrameEnds(), (std::vector<bool>{false}));
    EXPECT_TRUE(path.BeginRenderFrame(context).IsOk());
    EXPECT_TRUE(path.AbortRenderFrame(RenderFrameAbortReason::ValidationFailed).IsOk());
}

TEST(ApplicationRenderPathLifecycle, ManagedImportedContractRejectsTransientGraphBeforeExecution) {
    MockDevice device;
    auto runtime = MakeTestImportedRuntime(TestRenderPathFailureConfig{
        .buildTransientBuffer = true,
    });
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Message(),
              "Managed imported render path built a FrameGraph that requires physicalization");
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 1U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle, RollbackTokenFailureAbortsLifecycleBeforeRhiFrame) {
    MockDevice device;
    device.SetFailNextCompletedToken(true);
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Message(), "mock completed token creation failed");
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle, RhiBeginFailureDoesNotAbortFrameThatNeverBegan) {
    MockDevice device;
    device.SetFailNextBeginPresentationBatch(true);
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Message(), "mock begin presentation batch failed");
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle,
     PrimaryUnavailableBeforeSubmissionReturnsTypedCompletionWithoutRhiAbort) {
    MockDevice device;
    device.SetPrimaryPresentationTarget(0, 0, duct::rhi::Format::B8G8R8A8_UNorm);
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsOk());
    const auto* completion = std::get_if<duct::app::RenderFrameNotPresented>(&rendered.Unwrap());
    ASSERT_NE(completion, nullptr);
    EXPECT_EQ(completion->reason,
              duct::app::FrameNotPresentedReason::PresentationUnavailableBeforeSubmission);
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U)
        << "an inactive batch has no live RHI frame to abort";
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::Idle);
    EXPECT_EQ(path.InFlightCount(), 0U);
    EXPECT_TRUE(path.RuntimeFrameEnds().empty())
        << "the unavailable target is detected before runtime/UI frame acquisition";
}

TEST(ApplicationRenderPathLifecycle,
     PrimaryRestoreAfterInactiveFrameKeepsLifecycleAndRhiResourceDomainsAligned) {
    MockDevice device;
    device.SetPrimaryPresentationTarget(0, 0, duct::rhi::Format::B8G8R8A8_UNorm);
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto inactive = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);
    ASSERT_TRUE(inactive.IsOk()) << inactive.GetError().Message();
    ASSERT_TRUE(std::holds_alternative<duct::app::RenderFrameNotPresented>(inactive.Unwrap()));

    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    auto restored = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(restored.IsOk()) << restored.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<duct::app::RenderFramePresented>(restored.Unwrap()));
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle, InvalidBatchFrameContextAbortsActiveRhiAndLifecycleFrames) {
    MockDevice device;
    device.SetFrameConfig(0);
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 1U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle, CommandListCreationFailureUsesSingleEarlyAbort) {
    MockDevice device;
    device.SetFailNextBeginCommandList(true);
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 1U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle, PhysicalizeFailureDoesNotAbortPhysicalizedResources) {
    MockDevice device;
    auto runtime = MakeTestRenderRuntime(TestRenderPathFailureConfig{
        .failPhysicalize = true,
    });
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Message(), "test physicalize failed");
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 1U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.PhysicalizedAbortAttempts(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle, ExecuteFailureAbortsPhysicalizedResourcesOnce) {
    MockDevice device;
    auto runtime = MakeTestRenderRuntime(TestRenderPathFailureConfig{
        .physicalizeFrame = true,
        .failExecute = true,
    });
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Message(), "test frame graph execute failed");
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 1U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.PhysicalizedAbortAttempts(), 1U);
    EXPECT_EQ(path.PhysicalizedSubmitAttempts(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle, CommandEndFailureAbortsRhiPhysicalizationAndLifecycleOnce) {
    MockDevice device;
    device.SetFailNextCommandListEnd(true);
    auto runtime = MakeTestRenderRuntime(TestRenderPathFailureConfig{
        .physicalizeFrame = true,
    });
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 1U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.PhysicalizedAbortAttempts(), 1U);
    EXPECT_EQ(path.PhysicalizedSubmitAttempts(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle,
     CommandEndFailureWithoutTransientResourcesSkipsPhysicalizedAbort) {
    MockDevice device;
    device.SetFailNextCommandListEnd(true);
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 1U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.PhysicalizedAbortAttempts(), 0U);
    EXPECT_EQ(path.PhysicalizedSubmitAttempts(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle,
     SubmittedConfirmationFailureEntersDeviceLostWithoutUnsubmittedCleanup) {
    MockDevice device;
    auto runtime = MakeTestRenderRuntime(TestRenderPathFailureConfig{
        .physicalizeFrame = true,
        .failConfirmSubmission = true,
    });
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(path.PhysicalizedAbortAttempts(), 0U);
    EXPECT_EQ(path.PhysicalizedSubmitAttempts(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::DeviceLost);
}

TEST(ApplicationRenderPathLifecycle,
     PhysicalizedSubmitTrackingFailureEntersDeviceLostWithoutRollback) {
    MockDevice device;
    auto runtime = MakeTestRenderRuntime(TestRenderPathFailureConfig{
        .physicalizeFrame = true,
        .failPhysicalizedSubmit = true,
    });
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(path.PhysicalizedAbortAttempts(), 0U);
    EXPECT_EQ(path.PhysicalizedSubmitAttempts(), 1U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::DeviceLost);
}

TEST(ApplicationRenderPathLifecycle, LifecyclePresentFailureStillAttemptsRetirement) {
    MockDevice device;
    auto runtime = MakeTestRenderRuntime(TestRenderPathFailureConfig{
        .failPresent = true,
    });
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(path.PresentAttempts(), 1U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle,
     PreparedCleanupFailuresEnterTerminalSafetyAndPreserveErrorChain) {
    TestSceneRuntimeLifecyclePath path(TestRenderPathFailureConfig{
        .failUiDiscard = true,
        .failRuntimeEnd = true,
    });
    EngineContext context{};

    ASSERT_TRUE(path.BeginRenderFrame(context).IsOk());
    ASSERT_TRUE(path.AcquireFrameOutputs(context).IsOk());
    ASSERT_TRUE(path.BeginFrameGraphBuild(context).IsOk());
    ASSERT_TRUE(path.PrepareRenderFrameSubmission().IsOk());

    auto cleanup = path.AbortPreparedFrame(RenderFrameAbortReason::DeviceLost);

    ASSERT_TRUE(cleanup.IsErr());
    EXPECT_EQ(cleanup.GetError().Message(), "test UI discard failed");
    ASSERT_EQ(cleanup.GetError().RelatedErrors().size(), 1U);
    EXPECT_EQ(cleanup.GetError().RelatedErrors()[0].Message(), "test runtime EndFrame failed");
    EXPECT_EQ(path.UiDiscardAttempts(), 1U);
    EXPECT_EQ(path.RuntimeEndAttempts(), 1U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::DeviceLost);
    EXPECT_EQ(path.InFlightCount(), 1U);
    EXPECT_TRUE(path.BeginRenderFrame(context).IsErr());
}

TEST(ApplicationRenderPathLifecycle, ProductDriverUntrackableSubmissionConfirmsBeforeDeviceLost) {
    MockDevice device;
    device.SetSubmitAndPresentBehavior(
        duct::tests::rendering::MockSubmitAndPresentBehavior::Untrackable);
    auto runtime = MakeTestRenderRuntime(TestRenderPathFailureConfig{
        .physicalizeFrame = true,
    });
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    EXPECT_TRUE(rendered.IsErr());
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(path.PhysicalizedAbortAttempts(), 0U)
        << "submitted untrackable work must never be released through the unsubmitted path";
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::DeviceLost);
    EXPECT_EQ(path.InFlightCount(), 1U);
    EXPECT_EQ(path.RuntimeFrameEnds(), (std::vector<bool>{true}));
    EXPECT_TRUE(path.MarkGpuFenceRetired(RenderFrameSerial{1}).IsOk());
}

TEST(ApplicationRenderPathLifecycle, ProductDriverPresentationOutOfDateRetiresAndContinues) {
    MockDevice device;
    device.SetSubmitAndPresentBehavior(
        duct::tests::rendering::MockSubmitAndPresentBehavior::PresentationOutOfDate);
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsOk());
    const auto* completion = std::get_if<duct::app::RenderFrameNotPresented>(&rendered.Unwrap());
    ASSERT_NE(completion, nullptr);
    EXPECT_EQ(completion->reason,
              duct::app::FrameNotPresentedReason::PresentationOutOfDateAfterSubmission);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::Idle);
    EXPECT_EQ(path.InFlightCount(), 1U);
    EXPECT_EQ(path.RuntimeFrameEnds(), (std::vector<bool>{true}));
    EXPECT_EQ(path.PresentAttempts(), 0U);
    EXPECT_TRUE(path.MarkGpuFenceRetired(RenderFrameSerial{1}).IsOk());
    EXPECT_TRUE(path.BeginRenderFrame(context).IsOk());
    EXPECT_TRUE(path.AbortRenderFrame(RenderFrameAbortReason::ValidationFailed).IsOk());
}

TEST(ApplicationRenderPathLifecycle, ProductDriverPresentedCarriesSubmittedPrimaryExtent) {
    MockDevice device;
    device.SetPrimaryPresentationTarget(1600, 900, duct::rhi::Format::B8G8R8A8_UNorm);
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsOk());
    const auto* completion = std::get_if<duct::app::RenderFramePresented>(&rendered.Unwrap());
    ASSERT_NE(completion, nullptr);
    EXPECT_EQ(completion->presentedExtent.width, 1600U);
    EXPECT_EQ(completion->presentedExtent.height, 900U);
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(path.PresentAttempts(), 1U);
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::Idle);
    EXPECT_EQ(path.InFlightCount(), 1U);
    EXPECT_TRUE(path.MarkGpuFenceRetired(RenderFrameSerial{1}).IsOk());
}

TEST(ApplicationRenderPathLifecycle, ProductDriverTrackedPresentFailureRetiresThenReturnsError) {
    MockDevice device;
    device.SetSubmitAndPresentBehavior(
        duct::tests::rendering::MockSubmitAndPresentBehavior::PresentFailed);
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Code(), ErrorCode::BackendFailure);
    EXPECT_EQ(rendered.GetError().Message(), "mock present failed");
    ASSERT_EQ(rendered.GetError().Contexts().size(), 1U);
    EXPECT_EQ(rendered.GetError().Contexts()[0].message,
              "Primary presentation target failed after GPU submission");
    EXPECT_EQ(path.LifecycleState(), duct::render::RenderFrameLifecycleState::Idle);
    EXPECT_EQ(path.InFlightCount(), 1U);
    EXPECT_EQ(path.RuntimeFrameEnds(), (std::vector<bool>{true}));
    EXPECT_EQ(path.PresentAttempts(), 0U);
    EXPECT_TRUE(path.MarkGpuFenceRetired(RenderFrameSerial{1}).IsOk());
}

TEST(ApplicationRenderPathLifecycle, FrameSlotComesFromBoundRhiFrameContext) {
    TestSceneRuntimeLifecyclePath path;
    EngineContext context{};

    ASSERT_TRUE(path.BeginRenderFrame(context).IsOk());
    EXPECT_TRUE(path.CurrentRenderFrameSlot().IsErr());
    ASSERT_TRUE(path.BindFrameResourceContext(RenderFrameResourceContext{
                                                  .frameSlot = 0,
                                                  .framesInFlight = 2,
                                                  .frameSerial = 1,
                                              })
                    .IsOk());
    auto slot = path.CurrentRenderFrameSlot();
    ASSERT_TRUE(slot.IsOk()) << slot.GetError().Message();
    EXPECT_EQ(slot.Unwrap(), 0U);
    ASSERT_TRUE(path.AbortRenderFrame(RenderFrameAbortReason::ValidationFailed).IsOk());
    EXPECT_TRUE(path.CurrentRenderFrameSlot().IsErr());
}

TEST(ApplicationRenderPathLifecycle, RejectsMismatchedRhiSlotButAllowsDistinctSerialDomain) {
    TestSceneRuntimeLifecyclePath path;
    EngineContext context{};

    ASSERT_TRUE(path.BeginRenderFrame(context).IsOk());
    EXPECT_TRUE(path.BindFrameResourceContext(RenderFrameResourceContext{
                                                  .frameSlot = 1,
                                                  .framesInFlight = 2,
                                                  .frameSerial = 1,
                                              })
                    .IsErr());
    EXPECT_TRUE(path.BindFrameResourceContext(RenderFrameResourceContext{
                                                  .frameSlot = 0,
                                                  .framesInFlight = 2,
                                                  .frameSerial = 2,
                                              })
                    .IsOk());
    ASSERT_TRUE(path.AbortRenderFrame(RenderFrameAbortReason::ValidationFailed).IsOk());
}

TEST(ApplicationRenderPathLifecycle, SharedFrameResourceBindingRejectsMismatchedFramesInFlight) {
    auto lifecycleResult = RenderFrameLifecycle::Create(RenderFrameLifecycleDesc{
        .framesInFlight = FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kOwner,
    });
    ASSERT_TRUE(lifecycleResult.IsOk()) << lifecycleResult.GetError().Message();
    auto lifecycle = std::move(lifecycleResult).Unwrap();

    auto tokenResult = lifecycle.BeginFrame(RenderFrameBeginDesc{
        .kind = RenderFrameKind::UiOnly,
        .ownerToken = kOwner,
        .outputSet = MakeOutputSet(),
    });
    ASSERT_TRUE(tokenResult.IsOk()) << tokenResult.GetError().Message();
    auto token = std::move(tokenResult).Unwrap();

    EXPECT_TRUE(
        duct::app::ValidateRenderFrameResourceBinding(duct::app::FrameResourceBindingDesc{
                                                          .ownerName = "test lifecycle",
                                                          .activeToken = &token,
                                                          .expectedFramesInFlight = 2,
                                                          .context =
                                                              RenderFrameResourceContext{
                                                                  .frameSlot = 0,
                                                                  .framesInFlight = 3,
                                                                  .frameSerial = 1,
                                                              },
                                                      })
            .IsErr());
}

TEST(ApplicationRenderPathLifecycle, SharedFrameResourceBindingAcceptsExactTokenMatch) {
    auto lifecycleResult = RenderFrameLifecycle::Create(RenderFrameLifecycleDesc{
        .framesInFlight = FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kOwner,
    });
    ASSERT_TRUE(lifecycleResult.IsOk()) << lifecycleResult.GetError().Message();
    auto lifecycle = std::move(lifecycleResult).Unwrap();

    auto tokenResult = lifecycle.BeginFrame(RenderFrameBeginDesc{
        .kind = RenderFrameKind::SceneWithUiComposite,
        .ownerToken = kOwner,
        .outputSet = MakeOutputSet(),
    });
    ASSERT_TRUE(tokenResult.IsOk()) << tokenResult.GetError().Message();
    auto token = std::move(tokenResult).Unwrap();

    EXPECT_TRUE(
        duct::app::ValidateRenderFrameResourceBinding(duct::app::FrameResourceBindingDesc{
                                                          .ownerName = "test lifecycle",
                                                          .activeToken = &token,
                                                          .expectedFramesInFlight = 2,
                                                          .context =
                                                              RenderFrameResourceContext{
                                                                  .frameSlot = 0,
                                                                  .framesInFlight = 2,
                                                                  .frameSerial = 1,
                                                              },
                                                      })
            .IsOk());
}

TEST(ApplicationRenderPathLifecycle, SharedFrameResourceBindingAcceptsDistinctRhiSerialDomain) {
    auto lifecycleResult = RenderFrameLifecycle::Create(RenderFrameLifecycleDesc{
        .framesInFlight = FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kOwner,
    });
    ASSERT_TRUE(lifecycleResult.IsOk()) << lifecycleResult.GetError().Message();
    auto lifecycle = std::move(lifecycleResult).Unwrap();

    auto tokenResult = lifecycle.BeginFrame(RenderFrameBeginDesc{
        .kind = RenderFrameKind::SceneWithUiComposite,
        .ownerToken = kOwner,
        .outputSet = MakeOutputSet(),
    });
    ASSERT_TRUE(tokenResult.IsOk()) << tokenResult.GetError().Message();
    auto token = std::move(tokenResult).Unwrap();

    EXPECT_TRUE(
        duct::app::ValidateRenderFrameResourceBinding(duct::app::FrameResourceBindingDesc{
                                                          .ownerName = "test lifecycle",
                                                          .activeToken = &token,
                                                          .expectedFramesInFlight = 2,
                                                          .context =
                                                              RenderFrameResourceContext{
                                                                  .frameSlot = 0,
                                                                  .framesInFlight = 2,
                                                                  .frameSerial = 2,
                                                              },
                                                      })
            .IsOk());
}

TEST(ApplicationRenderPathLifecycle, SharedFrameResourceBindingRejectsInvalidRhiSerial) {
    auto lifecycleResult = RenderFrameLifecycle::Create(RenderFrameLifecycleDesc{
        .framesInFlight = FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kOwner,
    });
    ASSERT_TRUE(lifecycleResult.IsOk()) << lifecycleResult.GetError().Message();
    auto lifecycle = std::move(lifecycleResult).Unwrap();

    auto tokenResult = lifecycle.BeginFrame(RenderFrameBeginDesc{
        .kind = RenderFrameKind::SceneWithUiComposite,
        .ownerToken = kOwner,
        .outputSet = MakeOutputSet(),
    });
    ASSERT_TRUE(tokenResult.IsOk()) << tokenResult.GetError().Message();
    auto token = std::move(tokenResult).Unwrap();

    EXPECT_TRUE(
        duct::app::ValidateRenderFrameResourceBinding(duct::app::FrameResourceBindingDesc{
                                                          .ownerName = "test lifecycle",
                                                          .activeToken = &token,
                                                          .expectedFramesInFlight = 2,
                                                          .context =
                                                              RenderFrameResourceContext{
                                                                  .frameSlot = 0,
                                                                  .framesInFlight = 2,
                                                                  .frameSerial = 0,
                                                              },
                                                      })
            .IsErr());
}

TEST(ApplicationRenderPathLifecycle, SharedFrameResourceBindingRejectsMismatchedSlot) {
    auto lifecycleResult = RenderFrameLifecycle::Create(RenderFrameLifecycleDesc{
        .framesInFlight = FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kOwner,
    });
    ASSERT_TRUE(lifecycleResult.IsOk()) << lifecycleResult.GetError().Message();
    auto lifecycle = std::move(lifecycleResult).Unwrap();

    auto tokenResult = lifecycle.BeginFrame(RenderFrameBeginDesc{
        .kind = RenderFrameKind::UiOnly,
        .ownerToken = kOwner,
        .outputSet = MakeOutputSet(),
    });
    ASSERT_TRUE(tokenResult.IsOk()) << tokenResult.GetError().Message();
    auto token = std::move(tokenResult).Unwrap();

    EXPECT_TRUE(
        duct::app::ValidateRenderFrameResourceBinding(duct::app::FrameResourceBindingDesc{
                                                          .ownerName = "test lifecycle",
                                                          .activeToken = &token,
                                                          .expectedFramesInFlight = 2,
                                                          .context =
                                                              RenderFrameResourceContext{
                                                                  .frameSlot = 1,
                                                                  .framesInFlight = 2,
                                                                  .frameSerial = 1,
                                                              },
                                                      })
            .IsErr());
}

TEST(ApplicationRenderPathLifecycle,
     EditorCompositeBackpressureWaitsForRhiFrameCompletionBeforeSlotRelease) {
    MockDevice device;
    duct::app::RhiFrameRetirementWaiter retirementWaiter;
    retirementWaiter.SetDevice(&device);

    auto lifecycleResult = RenderFrameLifecycle::Create(RenderFrameLifecycleDesc{
        .framesInFlight = FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = FrameBackPressurePolicy::WaitForRetirement,
        .ownerThreadPolicy = OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kOwner,
        .retirementWaiter = &retirementWaiter,
    });
    ASSERT_TRUE(lifecycleResult.IsOk()) << lifecycleResult.GetError().Message();
    auto lifecycle = std::move(lifecycleResult).Unwrap();

    auto tokenResult = lifecycle.BeginFrame(RenderFrameBeginDesc{
        .kind = RenderFrameKind::SceneWithUiComposite,
        .ownerToken = kOwner,
        .outputSet = MakeOutputSet(),
    });
    ASSERT_TRUE(tokenResult.IsOk()) << tokenResult.GetError().Message();
    auto token = std::move(tokenResult).Unwrap();
    ASSERT_TRUE(lifecycle.AcquireOutputs(token).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(token).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(token).IsOk());
    ASSERT_TRUE(lifecycle.ConfirmGpuSubmission(RenderFrameSerial{1}).IsOk());
    ASSERT_TRUE(lifecycle.Present().IsOk());
    auto serial = token.GetFrameSerial();
    ASSERT_TRUE(serial.IsErr()) << "submitted tokens must be expired";
    const RenderFrameSerial submittedSerial{1};
    ASSERT_TRUE(retirementWaiter
                    .TrackSubmittedFrame(submittedSerial,
                                         RenderFrameResourceContext{
                                             .frameSlot = 0,
                                             .framesInFlight = 2,
                                             .frameSerial = 91,
                                         })
                    .IsOk());
    ASSERT_TRUE(lifecycle.RetireFrame(submittedSerial).IsOk());

    device.SetFailNextWaitForFrameCompletion(true);
    EXPECT_TRUE(lifecycle
                    .BeginFrame(RenderFrameBeginDesc{
                        .kind = RenderFrameKind::SceneWithUiComposite,
                        .ownerToken = kOwner,
                        .outputSet = MakeOutputSet(),
                    })
                    .IsErr())
        << "editor composite must not release lifecycle backpressure before the RHI "
           "completion boundary";
    EXPECT_EQ(device.GetWaitForFrameCompletionCount(), 1U);

    auto nextToken = lifecycle.BeginFrame(RenderFrameBeginDesc{
        .kind = RenderFrameKind::SceneWithUiComposite,
        .ownerToken = kOwner,
        .outputSet = MakeOutputSet(),
    });
    ASSERT_TRUE(nextToken.IsOk()) << nextToken.GetError().Message();
    EXPECT_EQ(device.GetWaitForFrameCompletionCount(), 2U);
    const auto waitedContext = device.GetLastWaitForFrameCompletionContext();
    EXPECT_EQ(waitedContext.frameSlot, 0U);
    EXPECT_EQ(waitedContext.framesInFlight, 2U);
    EXPECT_EQ(waitedContext.frameSerial, 91U);
}

TEST(ApplicationRenderPathLifecycle,
     ProjectManagerUiOnlyBackpressureWaitsForRhiFrameCompletionBeforeSlotRelease) {
    MockDevice device;
    duct::app::RhiFrameRetirementWaiter retirementWaiter;
    retirementWaiter.SetDevice(&device);

    auto lifecycleResult = RenderFrameLifecycle::Create(RenderFrameLifecycleDesc{
        .framesInFlight = FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = FrameBackPressurePolicy::WaitForRetirement,
        .ownerThreadPolicy = OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kOwner,
        .retirementWaiter = &retirementWaiter,
    });
    ASSERT_TRUE(lifecycleResult.IsOk()) << lifecycleResult.GetError().Message();
    auto lifecycle = std::move(lifecycleResult).Unwrap();

    auto tokenResult = lifecycle.BeginFrame(RenderFrameBeginDesc{
        .kind = RenderFrameKind::UiOnly,
        .ownerToken = kOwner,
        .outputSet = MakeOutputSet(),
    });
    ASSERT_TRUE(tokenResult.IsOk()) << tokenResult.GetError().Message();
    auto token = std::move(tokenResult).Unwrap();
    ASSERT_TRUE(lifecycle.AcquireOutputs(token).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(token).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(token).IsOk());
    ASSERT_TRUE(lifecycle.ConfirmGpuSubmission(RenderFrameSerial{1}).IsOk());
    ASSERT_TRUE(lifecycle.Present().IsOk());
    const RenderFrameSerial submittedSerial{1};
    ASSERT_TRUE(retirementWaiter
                    .TrackSubmittedFrame(submittedSerial,
                                         RenderFrameResourceContext{
                                             .frameSlot = 0,
                                             .framesInFlight = 2,
                                             .frameSerial = 121,
                                         })
                    .IsOk());
    ASSERT_TRUE(lifecycle.RetireFrame(submittedSerial).IsOk());

    device.SetFailNextWaitForFrameCompletion(true);
    EXPECT_TRUE(lifecycle
                    .BeginFrame(RenderFrameBeginDesc{
                        .kind = RenderFrameKind::UiOnly,
                        .ownerToken = kOwner,
                        .outputSet = MakeOutputSet(),
                    })
                    .IsErr())
        << "manager UI-only frames must not release lifecycle backpressure before the "
           "RHI completion boundary";
    EXPECT_EQ(device.GetWaitForFrameCompletionCount(), 1U);

    auto nextToken = lifecycle.BeginFrame(RenderFrameBeginDesc{
        .kind = RenderFrameKind::UiOnly,
        .ownerToken = kOwner,
        .outputSet = MakeOutputSet(),
    });
    ASSERT_TRUE(nextToken.IsOk()) << nextToken.GetError().Message();
    EXPECT_EQ(device.GetWaitForFrameCompletionCount(), 2U);
    const auto waitedContext = device.GetLastWaitForFrameCompletionContext();
    EXPECT_EQ(waitedContext.frameSlot, 0U);
    EXPECT_EQ(waitedContext.framesInFlight, 2U);
    EXPECT_EQ(waitedContext.frameSerial, 121U);
}

TEST(ApplicationRenderPathLifecycle,
     PrimaryUnavailableStillBuildsAndSubmitsOneFrameForAcquiredSupplementalTarget) {
    MockDevice device;
    device.SetPrimaryPresentationTarget(0, 0, duct::rhi::Format::B8G8R8A8_UNorm);
    const auto supplementalTarget =
        device.AddSupplementalPresentationTargetForTest(duct::platform::WindowId{2, 1});
    auto runtime = MakeSupplementalRuntime(supplementalTarget);
    duct::platform::Platform platform;
    auto context = MakeSupplementalProductContext(device, platform);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsOk()) << rendered.GetError().Message();
    const auto* completion = std::get_if<duct::app::RenderFrameNotPresented>(&rendered.Unwrap());
    ASSERT_NE(completion, nullptr);
    EXPECT_EQ(completion->reason,
              duct::app::FrameNotPresentedReason::PresentationUnavailableBeforeSubmission);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(runtime.path->buildCount, 1U);
    EXPECT_FALSE(runtime.path->primaryWasAcquired);
    EXPECT_EQ(runtime.path->acquired,
              (std::vector<duct::rhi::PresentationTargetHandle>{supplementalTarget}));
    ASSERT_EQ(runtime.path->reports.size(), 1U);
    const auto* report = std::get_if<duct::app::SupplementalFrameSubmitted>(
        &runtime.path->reports.front());
    ASSERT_NE(report, nullptr);
    EXPECT_TRUE(report->progress.IsValid());
    EXPECT_TRUE(report->unavailable.empty()) << "primary facts are not owner-local";
    ASSERT_EQ(report->outcomes.size(), 1U);
    EXPECT_EQ(std::get<duct::rhi::PresentedTarget>(report->outcomes.front()).target,
              supplementalTarget);
    EXPECT_EQ(runtime.path->retirementSafePointCount, 1U);
    EXPECT_EQ(runtime.path->callOrder,
              (std::vector<std::string>{"report", "retirement-safe-point"}));
}

TEST(ApplicationRenderPathLifecycle,
     AllUnavailableDispatchesInactiveSupplementalReportWithoutSubmit) {
    MockDevice device;
    device.SetPrimaryPresentationTarget(0, 0, duct::rhi::Format::B8G8R8A8_UNorm);
    const auto supplementalTarget =
        device.AddSupplementalPresentationTargetForTest(duct::platform::WindowId{2, 1}, 0, 0);
    auto runtime = MakeSupplementalRuntime(supplementalTarget);
    duct::platform::Platform platform;
    auto context = MakeSupplementalProductContext(device, platform);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsOk()) << rendered.GetError().Message();
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(runtime.path->buildCount, 0U);
    ASSERT_EQ(runtime.path->reports.size(), 1U);
    const auto* report = std::get_if<duct::app::SupplementalFrameInactive>(
        &runtime.path->reports.front());
    ASSERT_NE(report, nullptr);
    ASSERT_EQ(report->unavailable.size(), 1U);
    EXPECT_EQ(report->unavailable.front().target, supplementalTarget);
    EXPECT_EQ(runtime.path->retirementSafePointCount, 1U);
    EXPECT_EQ(runtime.path->callOrder,
              (std::vector<std::string>{"report", "retirement-safe-point"}));
}

TEST(ApplicationRenderPathLifecycle,
     SupplementalRetirementSafePointFailurePropagatesAfterTerminalFrame) {
    MockDevice device;
    const auto supplementalTarget =
        device.AddSupplementalPresentationTargetForTest(duct::platform::WindowId{2, 1});
    auto runtime = MakeSupplementalRuntime(supplementalTarget);
    runtime.path->failRetirementSafePoint = true;
    duct::platform::Platform platform;
    auto context = MakeSupplementalProductContext(device, platform);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Code(), ErrorCode::BackendFailure);
    EXPECT_NE(std::string(rendered.GetError().Message())
                  .find("test supplemental retirement safe point failed"),
              std::string::npos);
    ASSERT_EQ(rendered.GetError().Contexts().size(), 1U);
    EXPECT_EQ(rendered.GetError().Contexts()[0].message,
              "Supplemental presentation runtime retirement safe point failed");
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(runtime.path->reportCount, 1U);
    EXPECT_EQ(runtime.path->retirementSafePointCount, 1U);
    EXPECT_EQ(runtime.path->callOrder,
              (std::vector<std::string>{"report", "retirement-safe-point"}));
}

TEST(ApplicationRenderPathLifecycle, SupplementalPresentFailureDoesNotPollutePrimaryCompletion) {
    MockDevice device;
    const auto supplementalTarget =
        device.AddSupplementalPresentationTargetForTest(duct::platform::WindowId{2, 1});
    device.SetTargetPresentBehaviorForTest(
        supplementalTarget, duct::tests::rendering::MockTargetPresentBehavior::PresentFailed);
    auto runtime = MakeSupplementalRuntime(supplementalTarget);
    duct::platform::Platform platform;
    auto context = MakeSupplementalProductContext(device, platform);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsOk()) << rendered.GetError().Message();
    EXPECT_NE(std::get_if<duct::app::RenderFramePresented>(&rendered.Unwrap()), nullptr);
    ASSERT_EQ(runtime.path->reports.size(), 1U);
    const auto* report = std::get_if<duct::app::SupplementalFrameSubmitted>(
        &runtime.path->reports.front());
    ASSERT_NE(report, nullptr);
    ASSERT_EQ(report->outcomes.size(), 1U);
    EXPECT_NE(std::get_if<duct::rhi::FailedPresentationTarget>(&report->outcomes.front()), nullptr);
}

TEST(ApplicationRenderPathLifecycle,
     SupplementalPostSubmitReportFailureStillLeavesSubmissionAndFrameTerminalized) {
    MockDevice device;
    const auto supplementalTarget =
        device.AddSupplementalPresentationTargetForTest(duct::platform::WindowId{2, 1});
    auto runtime = MakeSupplementalRuntime(supplementalTarget);
    runtime.path->failReport = true;
    duct::platform::Platform platform;
    auto context = MakeSupplementalProductContext(device, platform);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(runtime.path->reportCount, 1U);
    EXPECT_EQ(runtime.path->retirementSafePointCount, 0U);
}

TEST(ApplicationRenderPathLifecycle, DuplicateSupplementalTargetCollectionFailsBeforeRhiBegin) {
    MockDevice device;
    const auto supplementalTarget =
        device.AddSupplementalPresentationTargetForTest(duct::platform::WindowId{2, 1});
    auto runtime = MakeSupplementalRuntime(supplementalTarget);
    runtime.path->collectedTargets.push_back(supplementalTarget);
    duct::platform::Platform platform;
    auto context = MakeSupplementalProductContext(device, platform);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(runtime.path->buildCount, 0U);
    EXPECT_EQ(runtime.path->retirementSafePointCount, 0U);
}

TEST(ApplicationRenderPathLifecycle, SupplementalTargetWindowMustBelongToCapturedOwner) {
    MockDevice device;
    const auto foreignTarget =
        device.AddSupplementalPresentationTargetForTest(duct::platform::WindowId{8, 1});
    auto runtime = MakeSupplementalRuntime(foreignTarget);
    duct::platform::Platform platform;
    auto context = MakeSupplementalProductContext(device, platform);

    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
}

TEST(ApplicationRenderPathLifecycle, ProductFramesReuseCompletedGpuRuntimeAllocationRecords) {
    MockDevice device;
    auto gpu = duct::gpu_runtime::GpuRuntime::Create({.device = &device});
    ASSERT_TRUE(gpu.IsOk()) << gpu.GetError().Message();
    auto runtime = MakeTestRenderRuntime();
    auto context = MakeProductContext(device);
    context.gpuRuntime = &gpu.Unwrap();
    const duct::gpu_runtime::GpuAllocationDesc desc{
        .size = 4096,
        .alignment = 256,
        .usage = duct::gpu_runtime::GpuAllocationUsage::ShaderRead,
        .resourceKind = duct::gpu_runtime::GpuAllocationResourceKind::PlacedTransientBuffer,
        .debugName = "frame allocation",
    };
    std::uint32_t previousGeneration = 0;
    for (std::uint32_t frame = 0; frame < 1000; ++frame) {
        device.SetFrameConfig(2, frame % 2);
        auto allocation = gpu.Unwrap().TrackAllocation(desc);
        ASSERT_TRUE(allocation.IsOk()) << allocation.GetError().Message();
        ASSERT_EQ(allocation.Unwrap().index, 0U);
        ASSERT_GT(allocation.Unwrap().generation, previousGeneration);
        previousGeneration = allocation.Unwrap().generation;
        auto completed = device.IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
            duct::rhi::GpuQueueClass::Graphics, "completed frame allocation");
        ASSERT_TRUE(completed.IsOk()) << completed.GetError().Message();
        ASSERT_TRUE(gpu.Unwrap().ReleaseAllocation(allocation.Unwrap(), completed.Unwrap()).IsOk());
        auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
            device, runtime.contract, context);
        ASSERT_TRUE(rendered.IsOk()) << rendered.GetError().Message();
        EXPECT_EQ(gpu.Unwrap().CaptureLedgerSnapshot().runtimeAllocationCount, 0U);
        runtime.path->CompleteGpuFrame(RenderFrameSerial{frame + 1});
    }
}

TEST(ApplicationRenderPathLifecycle, ProductFrameKeepsPendingGpuRuntimeAllocationUntilCompletion) {
    MockDevice device;
    auto gpu = duct::gpu_runtime::GpuRuntime::Create({.device = &device});
    ASSERT_TRUE(gpu.IsOk()) << gpu.GetError().Message();
    auto runtime = MakeTestRenderRuntime();
    auto context = MakeProductContext(device);
    context.gpuRuntime = &gpu.Unwrap();
    auto allocation = gpu.Unwrap().TrackAllocation({
        .size = 4096,
        .alignment = 256,
        .usage = duct::gpu_runtime::GpuAllocationUsage::ShaderRead,
        .resourceKind = duct::gpu_runtime::GpuAllocationResourceKind::PlacedTransientBuffer,
        .debugName = "pending frame allocation",
    });
    ASSERT_TRUE(allocation.IsOk()) << allocation.GetError().Message();
    const duct::rhi::GpuRetirementToken pending{
        .queue = duct::rhi::GpuQueueClass::Graphics,
        .progress = duct::rhi::GpuProgressValue{1000000},
        .frameSerial = 1,
    };
    ASSERT_TRUE(gpu.Unwrap().ReleaseAllocation(allocation.Unwrap(), pending).IsOk());
    device.MarkCompletedGpuProgressForTest(duct::rhi::GpuProgressValue{100});
    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);
    ASSERT_TRUE(rendered.IsOk()) << rendered.GetError().Message();
    EXPECT_EQ(gpu.Unwrap().CaptureLedgerSnapshot().runtimeAllocationCount, 1U);
    device.MarkCompletedGpuProgressForTest(pending.progress);
    runtime.path->CompleteGpuFrame(RenderFrameSerial{1});
    device.SetFrameConfig(2, 1);
    rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);
    ASSERT_TRUE(rendered.IsOk()) << rendered.GetError().Message();
    EXPECT_EQ(gpu.Unwrap().CaptureLedgerSnapshot().runtimeAllocationCount, 0U);
}

TEST(ApplicationRenderPathLifecycle, ProductFrameCollectsCompletedResourcesBeforeTickFailure) {
    MockDevice device;
    auto gpu = duct::gpu_runtime::GpuRuntime::Create({.device = &device});
    ASSERT_TRUE(gpu.IsOk()) << gpu.GetError().Message();
    auto buffer = gpu.Unwrap().CreateBuffer({
        .size = 256,
        .usage = duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
        .debugName = "completed buffer",
    });
    ASSERT_TRUE(buffer.IsOk()) << buffer.GetError().Message();
    auto completed = device.IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
        duct::rhi::GpuQueueClass::Graphics, "completed buffer");
    ASSERT_TRUE(completed.IsOk()) << completed.GetError().Message();
    ASSERT_TRUE(gpu.Unwrap().RetireBuffer(buffer.Unwrap(), completed.Unwrap()).IsOk());
    auto runtime = MakeTestRenderRuntime({.failTick = true});
    auto context = MakeProductContext(device);
    context.gpuRuntime = &gpu.Unwrap();
    auto rendered = duct::app::product_render_runtime::detail::RunProductRenderFrame(
        device, runtime.contract, context);
    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Message(), "test tick failed");
    EXPECT_TRUE(device.GetBufferDestroyed(buffer.Unwrap().index));
}
