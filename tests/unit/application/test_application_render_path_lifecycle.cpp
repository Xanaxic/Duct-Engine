#include "engine/application/application.h"
#include "engine/application/gpu_frame_timer.h"
#include "engine/application/internal/render_frame_transaction.h"
#include "engine/application/prepared_render_frame_cleanup.h"
#include "engine/application/product_render_frame_driver_detail.h"
#include "engine/application/render_frame_resource_binding.h"
#include "engine/application/render_path.h"
#include "engine/application/render_path_runtime_contract.h"
#include "engine/application/rhi_frame_retirement_waiter.h"
#include "engine/application/scene_render_path_adapter.h"
#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/core/log/log_sinks.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/platform/platform.h"
#include "engine/platform/timer.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifndef DUCT_SHADER_PACKAGE_ROOT
#define DUCT_SHADER_PACKAGE_ROOT "../../../../shaders"
#endif

namespace {

using duct::ErrorCode;
using duct::Result;
using duct::app::EngineContext;
using duct::app::FrameResourceContext;
using duct::app::IFrameLifecyclePath;
using duct::app::IFramePhysicalizationPath;
using duct::app::IRenderPath;
using duct::app::RenderPathRuntimeContract;
using duct::app::RenderPathShutdownContext;
using duct::render::Extent2D;
using duct::render::FrameAbortReason;
using duct::render::FrameBackPressurePolicy;
using duct::render::FrameBeginDesc;
using duct::render::FrameKind;
using duct::render::FrameLifecycle;
using duct::render::FrameLifecycleDesc;
using duct::render::FrameSerial;
using duct::render::FramesInFlightConfig;
using duct::render::FrameToken;
using duct::render::OutputDesc;
using duct::render::OutputId;
using duct::render::OutputKind;
using duct::render::OutputSetDesc;
using duct::render::OwnerThreadAccessPolicy;
using duct::render::OwnerThreadToken;
using duct::render::SurfaceId;
using duct::render::ViewportExtentPolicy;
using duct::tests::rendering::MockDevice;

constexpr OwnerThreadToken kOwner{1};

[[nodiscard]] auto MakeOutputSet() -> OutputSetDesc {
    OutputSetDesc outputSet;
    outputSet.outputs.push_back(OutputDesc{
        .outputId = OutputId{"test.swapchain"},
        .surfaceId = SurfaceId{"test.surface"},
        .kind = OutputKind::Swapchain,
        .format = duct::rhi::Format::B8G8R8A8_UNorm,
        .extent = Extent2D{.width = 1280, .height = 720},
        .extentPolicy = ViewportExtentPolicy::SameFrameLayoutResolved,
    });
    return outputSet;
}

class TestRetirementWaiter final : public duct::render::IFrameRetirementWaiter {
  public:
    auto WaitForFrameRetirement(FrameSerial serial) -> Result<void> override {
        ++waitCount_;
        lastWaitedSerial_ = serial;
        if (!completedSerial_.has_value() || completedSerial_->value != serial.value) {
            return Result<void>::Err(ErrorCode::InvalidData, "test GPU frame has not completed yet",
                                     duct::ErrorSubsystem::Application);
        }
        completedSerial_.reset();
        return Result<void>::Ok();
    }

    void CompleteGpuFrame(FrameSerial serial) { completedSerial_ = serial; }

    [[nodiscard]] auto WaitCount() const noexcept -> std::uint32_t { return waitCount_; }
    [[nodiscard]] auto LastWaitedSerial() const noexcept -> FrameSerial {
        return lastWaitedSerial_;
    }

  private:
    std::optional<FrameSerial> completedSerial_;
    FrameSerial lastWaitedSerial_{};
    std::uint32_t waitCount_ = 0;
};

class CapturingLogSink final : public duct::log::Sink {
  public:
    auto Write(const duct::log::Entry& entry) -> Result<void> override {
        entries.push_back(duct::log::OwnedEntry::From(entry));
        return Result<void>::Ok();
    }

    auto Flush() -> Result<void> override { return Result<void>::Ok(); }

    std::vector<duct::log::OwnedEntry> entries;
};

class LogSessionGuard {
  public:
    LogSessionGuard() { (void)duct::log::Shutdown(); }
    ~LogSessionGuard() { (void)duct::log::Shutdown(); }

    LogSessionGuard(const LogSessionGuard&) = delete;
    auto operator=(const LogSessionGuard&) -> LogSessionGuard& = delete;
};

[[nodiscard]] auto CaptureApplicationLogs() -> const CapturingLogSink* {
    auto init = duct::log::Init({.enableConsoleSink = false, .enableFileSink = false});
    if (init.IsErr()) {
        ADD_FAILURE() << init.GetError().Message();
        return nullptr;
    }
    duct::log::SetLevel(duct::log::Level::Verbose);
    auto sink = std::make_unique<CapturingLogSink>();
    const auto* capture = sink.get();
    auto added = duct::log::AddSink(std::move(sink));
    if (added.IsErr()) {
        ADD_FAILURE() << added.GetError().Message();
        return nullptr;
    }
    return capture;
}

struct TestRenderPathFailureConfig {
    bool loseDeviceBeforeToken = false;
    bool failUiDiscard = false;
    bool failRuntimeEnd = false;
    bool failTick = false;
    bool recoverableTickFailure = false;
    std::optional<ErrorCode> recoverableGraphFailure;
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
        auto created = FrameLifecycle::Create(FrameLifecycleDesc{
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
        if (cleanupFailures_.loseDeviceBeforeToken)
            return Result<void>::Err(ErrorCode::DeviceLost, "device removed before frame token",
                                     duct::ErrorSubsystem::Rendering);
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
        graphRollbackToken_ = context.unsubmittedRetirementToken;
        if (cleanupFailures_.recoverableGraphFailure && !recoverableGraphFailureEmitted_) {
            recoverableGraphFailureEmitted_ = true;
            recoverableFrameFailure_.emplace(*cleanupFailures_.recoverableGraphFailure,
                                             "test recoverable graph failure",
                                             duct::ErrorSubsystem::Application);
            return Result<void>::Ok();
        }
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
            duct::frame_graph::BufferDesc desc;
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
                [](duct::frame_graph::ExecuteContext&) { return Result<void>::Ok(); },
                duct::frame_graph::Builder::PassOptions{.hasSideEffects = true});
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

    auto BeginFrame(EngineContext&) -> Result<void> override {
        if (cleanupFailures_.loseDeviceBeforeToken)
            return Result<void>::Ok(); // Editor begins its scene token during Tick, after layout.
        auto token = lifecycle_->BeginFrame(FrameBeginDesc{
            .kind = FrameKind::Scene,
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

    auto BindFrameResourceContext(FrameResourceContext context) -> Result<void> override {
        auto valid = duct::app::ValidateFrameResourceBinding(duct::app::FrameResourceBindingDesc{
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

    void AnnotateFrameFailure(duct::Error& error, duct::app::FrameFailureKind kind) override {
        observedFailures.emplace_back(kind, activeToken_.has_value());
        error = std::move(error).WithContext("test frame failure observed");
    }
    std::vector<std::pair<duct::app::FrameFailureKind, bool>> observedFailures;

    auto AbortFrame(FrameAbortReason reason) -> Result<void> override {
        if (!activeToken_ && cleanupFailures_.loseDeviceBeforeToken)
            return Result<void>::Ok();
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

    auto AbortPreparedFrame(FrameAbortReason reason) -> Result<void> override {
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
        auto cleanup = duct::app::detail::CompletePreparedFrameAbort(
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

    auto PrepareFrameSubmission() -> Result<void> override {
        if (cleanupFailures_.failPrepareSubmission) {
            return Result<void>::Err(ErrorCode::BackendFailure,
                                     "test submission preparation failed",
                                     duct::ErrorSubsystem::Application);
        }
        return lifecycle_->PrepareSubmission(*activeToken_);
    }

    auto PhysicalizeFrameGraph(duct::frame_graph::Graph&, FrameResourceContext,
                               duct::rhi::GpuRetirementToken)
        -> Result<duct::frame_graph::Physicalization> override {
        if (cleanupFailures_.failPhysicalize) {
            return Result<duct::frame_graph::Physicalization>::Err(
                ErrorCode::BackendFailure, "test physicalize failed",
                duct::ErrorSubsystem::Application);
        }
        duct::frame_graph::Physicalization physicalization;
        if (cleanupFailures_.physicalizeFrame) {
            physicalization.textureHandles.emplace(1U, duct::rhi::TextureHandle{1U, 1U});
        }
        return Result<duct::frame_graph::Physicalization>::Ok(std::move(physicalization));
    }

    auto SubmitPhysicalizedFrame(FrameResourceContext, duct::rhi::GpuRetirementToken)
        -> Result<void> override {
        ++physicalizedSubmitAttempts_;
        if (cleanupFailures_.failPhysicalizedSubmit) {
            return Result<void>::Err(ErrorCode::BackendFailure,
                                     "test physicalized frame submit failed",
                                     duct::ErrorSubsystem::Application);
        }
        return Result<void>::Ok();
    }

    auto AbortPhysicalizedFrame(FrameResourceContext, duct::rhi::GpuRetirementToken)
        -> Result<void> override {
        ++physicalizedAbortAttempts_;
        if (cleanupFailures_.failPhysicalizedAbort) {
            return Result<void>::Err(ErrorCode::BackendFailure,
                                     "test physicalized frame abort failed",
                                     duct::ErrorSubsystem::Application);
        }
        return Result<void>::Ok();
    }

    auto ConfirmFrameGpuSubmission() -> Result<void> override {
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

    auto PresentFrame() -> Result<void> override {
        ++presentAttempts_;
        if (cleanupFailures_.failPresent) {
            return Result<void>::Err(ErrorCode::BackendFailure, "test lifecycle present failed",
                                     duct::ErrorSubsystem::Application);
        }
        return lifecycle_->Present();
    }

    auto RetireFrame() -> Result<void> override {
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

    auto CurrentFrameSlot() const -> Result<std::uint32_t> override {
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

    void CompleteGpuFrame(FrameSerial serial) { retirementWaiter_.CompleteGpuFrame(serial); }

    [[nodiscard]] auto WaitCount() const noexcept -> std::uint32_t {
        return retirementWaiter_.WaitCount();
    }

    [[nodiscard]] auto LifecycleState() const noexcept -> duct::render::FrameLifecycleState {
        return lifecycle_->State();
    }

    [[nodiscard]] auto InFlightCount() const noexcept -> std::uint32_t {
        return lifecycle_->InFlightCount();
    }

    [[nodiscard]] auto MarkGpuFenceRetired(FrameSerial serial) -> Result<void> {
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

    [[nodiscard]] auto GraphRollbackToken() const noexcept
        -> std::optional<duct::rhi::GpuRetirementToken> {
        return graphRollbackToken_;
    }

  private:
    TestRenderPathFailureConfig cleanupFailures_;
    std::optional<duct::rhi::GpuRetirementToken> graphRollbackToken_;
    std::optional<duct::Error> recoverableFrameFailure_;
    bool recoverableTickFailureEmitted_ = false;
    bool recoverableGraphFailureEmitted_ = false;
    TestRetirementWaiter retirementWaiter_;
    std::optional<FrameLifecycle> lifecycle_;
    std::optional<FrameToken> activeToken_;
    std::optional<FrameResourceContext> activeFrameResource_;
    FrameSerial activeSerial_{};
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
    auto OnSupplementalFrameOutcome(EngineContext&,
                                    const duct::app::SupplementalFrameOutcome& result)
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
    auto ServiceSupplementalRetirements(EngineContext&) -> Result<void> override {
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

TEST(ApplicationRenderPathLifecycle, MovingRuntimePreservesItsBorrowedServices) {
    MockDevice device;
    auto source = MakeTestRenderRuntime();
    auto* path = source.path;
    auto contract = std::move(source.contract);
    EXPECT_EQ(&contract.Path(), path);
    const auto* services =
        std::get_if<duct::app::ManagedPhysicalizedFrameServices>(&contract.Services());
    ASSERT_NE(services, nullptr);
    EXPECT_EQ(&services->lifecycle.get(), static_cast<IFrameLifecyclePath*>(path));
    EXPECT_EQ(&services->physicalization.get(), static_cast<IFramePhysicalizationPath*>(path));
    auto context = MakeProductContext(device);
    ASSERT_TRUE(
        duct::app::product_render_runtime::detail::RunFrame(device, contract, context).IsOk());
    EXPECT_EQ(path->LifecycleState(), duct::render::FrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle, UnsupportedTimestampsLeaveProductSubmissionUsable) {
    MockDevice device;
    EXPECT_FALSE(device.GetFeatureProfile().limits.timestampQueries);
    auto timerResult = duct::app::GpuFrameTimer::Create(device, 2);
    ASSERT_TRUE(timerResult.IsOk()) << duct::FormatError(timerResult.GetError());
    auto timer = std::move(timerResult).Unwrap();
    EXPECT_EQ(timer.get(), nullptr);
    auto runtime = MakeTestRenderRuntime();
    auto context = MakeProductContext(device);
    auto frame = duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract,
                                                                     context, timer.get());
    ASSERT_TRUE(frame.IsOk()) << duct::FormatError(frame.GetError());
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(runtime.path->LifecycleState(), duct::render::FrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle, MovingTransactionTransfersSingleTerminalization) {
    using duct::app::product_render_runtime::detail::RenderFrameTransaction;
    MockDevice device;
    auto runtime = MakeTestRenderRuntime();
    auto context = MakeProductContext(device);
    auto begun = RenderFrameTransaction::Begin(device, runtime.contract, context);
    ASSERT_TRUE(begun.IsOk());
    auto original = std::move(begun).Unwrap();
    {
        auto moved = std::move(original);
        EXPECT_EQ(original.Run().GetError().Code(), ErrorCode::InvalidState);
        ASSERT_TRUE(moved.Run().IsOk());
        EXPECT_EQ(moved.Run().GetError().Code(), ErrorCode::InvalidState);
    }
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(runtime.path->LifecycleState(), duct::render::FrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle, MoveAssignmentReusesTerminalTransactionStorage) {
    using duct::app::product_render_runtime::detail::RenderFrameTransaction;
    MockDevice device;
    auto first = MakeTestRenderRuntime();
    auto second = MakeTestRenderRuntime({.failTick = true});
    auto context = MakeProductContext(device);
    auto begun = RenderFrameTransaction::Begin(device, first.contract, context);
    ASSERT_TRUE(begun.IsOk());
    auto terminal = std::move(begun).Unwrap();
    ASSERT_TRUE(terminal.Run().IsOk());
    auto next = RenderFrameTransaction::Begin(device, second.contract, context);
    ASSERT_TRUE(next.IsOk());
    auto active = std::move(next).Unwrap();
    terminal = std::move(active);
    EXPECT_EQ(active.Run().GetError().Code(), ErrorCode::InvalidState);
    ASSERT_TRUE(terminal.Run().IsErr());
    EXPECT_EQ(terminal.Run().GetError().Code(), ErrorCode::InvalidState);
    EXPECT_EQ(first.path->LifecycleState(), duct::render::FrameLifecycleState::Idle);
    EXPECT_EQ(second.path->LifecycleState(), duct::render::FrameLifecycleState::Idle);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
}

TEST(ApplicationRenderPathLifecycle, SceneProductSetupFailsWithoutRhiInsteadOfFallbackClear) {
    EngineContext context{};
    auto result = duct::app::ValidateSceneRenderSetup(context);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(ApplicationRenderPathLifecycle, AbortBeforeRhiFrameBindingRetiresTokenAndSlotImmediately) {
    TestSceneRuntimeLifecyclePath path;
    EngineContext context{};

    ASSERT_TRUE(path.BeginFrame(context).IsOk());
    ASSERT_TRUE(path.AbortFrame(FrameAbortReason::ValidationFailed).IsOk());

    ASSERT_TRUE(path.BeginFrame(context).IsOk())
        << "CPU-only abort has no submitted GPU frame and may retire immediately";
    ASSERT_TRUE(path.AbortFrame(FrameAbortReason::ValidationFailed).IsOk());
}

TEST(ApplicationRenderPathLifecycle, AbortAfterRhiFrameBindingCancelsWithoutGpuRetirement) {
    TestSceneRuntimeLifecyclePath path;
    EngineContext context{};

    ASSERT_TRUE(path.BeginFrame(context).IsOk());
    ASSERT_TRUE(path.BindFrameResourceContext(FrameResourceContext{
                                                  .frameSlot = 0,
                                                  .framesInFlight = 2,
                                                  .frameSerial = 1,
                                              })
                    .IsOk());
    ASSERT_TRUE(path.AcquireFrameOutputs(context).IsOk());
    ASSERT_TRUE(path.BeginFrameGraphBuild(context).IsOk());
    ASSERT_TRUE(path.CurrentFrameSlot().IsOk());
    ASSERT_TRUE(path.AbortFrame(FrameAbortReason::ValidationFailed).IsOk());
    EXPECT_TRUE(path.CurrentFrameSlot().IsErr());

    ASSERT_TRUE(path.BeginFrame(context).IsOk())
        << "Binding a frame slot does not imply that GPU work was submitted";
    EXPECT_EQ(path.WaitCount(), 0U);
    ASSERT_TRUE(path.BindFrameResourceContext(FrameResourceContext{
                                                  .frameSlot = 1,
                                                  .framesInFlight = 2,
                                                  .frameSerial = 2,
                                              })
                    .IsOk());
    ASSERT_TRUE(path.AcquireFrameOutputs(context).IsOk());
    ASSERT_TRUE(path.BeginFrameGraphBuild(context).IsOk());
    ASSERT_TRUE(path.AbortFrame(FrameAbortReason::ValidationFailed).IsOk());
}

TEST(ApplicationRenderPathLifecycle, EarlyFailurePreservesRootWhenCleanupSucceeds) {
    MockDevice device;
    auto runtime = MakeTestRenderRuntime(TestRenderPathFailureConfig{
        .failTick = true,
    });
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Message(), "test tick failed");
    EXPECT_TRUE(rendered.GetError().RelatedErrors().empty());
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle,
     RecoverableFrameFailureAbortsUnsubmittedFrameAndRunsTheNextFrame) {
    MockDevice device;
    auto runtime = MakeTestRenderRuntime(TestRenderPathFailureConfig{
        .recoverableTickFailure = true,
    });
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto recovered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(recovered.IsOk()) << recovered.GetError().Message();
    const auto* notPresented = std::get_if<duct::app::FrameNotPresented>(&recovered.Unwrap());
    ASSERT_NE(notPresented, nullptr);
    EXPECT_EQ(notPresented->reason,
              duct::app::FrameNotPresentedReason::RecoverableRenderPathFailure);
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.PhysicalizedAbortAttempts(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);

    auto next =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);
    ASSERT_TRUE(next.IsOk()) << next.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<duct::app::FramePresented>(next.Unwrap()));
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle, RecoverableFrameFailureStillExposesCleanupFailure) {
    MockDevice device;
    auto runtime = MakeTestRenderRuntime(TestRenderPathFailureConfig{
        .recoverableTickFailure = true,
        .failEarlyLifecycleAbort = true,
    });
    auto context = MakeProductContext(device);

    auto recovered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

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

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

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

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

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
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);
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

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    EXPECT_TRUE(rendered.IsErr());
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U)
        << "SubmitAndPresent consumes the active RHI frame even when no GPU work was submitted";
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(path.PhysicalizedAbortAttempts(), 1U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);
    EXPECT_EQ(path.InFlightCount(), 0U);
    EXPECT_EQ(path.RuntimeFrameEnds(), (std::vector<bool>{false}));
    EXPECT_TRUE(path.BeginFrame(context).IsOk());
    EXPECT_TRUE(path.AbortFrame(FrameAbortReason::ValidationFailed).IsOk());
}

TEST(ApplicationRenderPathLifecycle, ManagedImportedContractRejectsTransientGraphBeforeExecution) {
    MockDevice device;
    auto runtime = MakeTestImportedRuntime(TestRenderPathFailureConfig{
        .buildTransientBuffer = true,
    });
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Message(),
              "Managed imported render path built a FrameGraph that requires physicalization");
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 1U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle, RollbackTokenFailureAbortsLifecycleBeforeRhiFrame) {
    MockDevice device;
    device.SetFailNextCompletedToken(true);
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Message(), "mock completed token creation failed");
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle, RhiBeginFailureDoesNotAbortFrameThatNeverBegan) {
    MockDevice device;
    device.SetFailNextBeginPresentationBatch(true);
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Message(), "mock begin presentation batch failed");
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle,
     PrimaryUnavailableBeforeSubmissionReturnsTypedCompletionWithoutRhiAbort) {
    MockDevice device;
    device.SetPrimaryPresentationTarget(0, 0, duct::rhi::Format::B8G8R8A8_UNorm);
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsOk());
    const auto* completion = std::get_if<duct::app::FrameNotPresented>(&rendered.Unwrap());
    ASSERT_NE(completion, nullptr);
    EXPECT_EQ(completion->reason,
              duct::app::FrameNotPresentedReason::PresentationUnavailableBeforeSubmission);
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U)
        << "an inactive batch has no live RHI frame to abort";
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);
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

    auto inactive =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);
    ASSERT_TRUE(inactive.IsOk()) << inactive.GetError().Message();
    ASSERT_TRUE(std::holds_alternative<duct::app::FrameNotPresented>(inactive.Unwrap()));

    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    auto restored =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(restored.IsOk()) << restored.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<duct::app::FramePresented>(restored.Unwrap()));
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);
}

// Covers the malformed-inactive fact-count path. The sibling missing-primary-fact branch is
// unreachable under the current RHI contract (an inactive batch carries no acquired targets) and
// stays defensive; this test does not exercise it.
TEST(ApplicationRenderPathLifecycle,
     InactiveBatchFactCountMismatchFailsAndStillEndsLifecycleFrame) {
    MockDevice device;
    device.SetForcedInactiveBatchForTest({}, {});
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Code(), ErrorCode::InvalidState);
    EXPECT_EQ(rendered.GetError().Message(),
              "Presentation batch fact count does not match the requested target count");
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U)
        << "an inactive batch has no live RHI frame to abort";
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle)
        << "the malformed inactive batch must still terminate the lifecycle frame";
    EXPECT_EQ(path.InFlightCount(), 0U);

    device.ClearForcedInactiveBatchForTest();
    auto restored =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);
    ASSERT_TRUE(restored.IsOk()) << restored.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<duct::app::FramePresented>(restored.Unwrap()))
        << "the aborted lifecycle frame must not block the next frame's BeginFrame";
}

TEST(ApplicationRenderPathLifecycle, InvalidBatchFrameContextAbortsActiveRhiAndLifecycleFrames) {
    MockDevice device;
    device.SetFrameConfig(0);
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 1U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle, CommandListCreationFailureUsesSingleEarlyAbort) {
    MockDevice device;
    device.SetFailNextBeginCommandList(true);
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 1U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle, PhysicalizeFailureDoesNotAbortPhysicalizedResources) {
    MockDevice device;
    auto runtime = MakeTestRenderRuntime(TestRenderPathFailureConfig{
        .failPhysicalize = true,
    });
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Message(), "test physicalize failed");
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 1U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.PhysicalizedAbortAttempts(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle,
     UnsubmittedDeviceLossPreservesOriginalErrorWithOrWithoutToken) {
    for (const bool beforeToken : {true, false}) {
        MockDevice device;
        auto runtime = MakeTestRenderRuntime({.loseDeviceBeforeToken = beforeToken,
                                              .recoverableGraphFailure = ErrorCode::DeviceLost});
        auto context = MakeProductContext(device);
        auto failed =
            duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);
        ASSERT_TRUE(failed.IsErr());
        EXPECT_EQ(failed.GetError().Code(), ErrorCode::DeviceLost);
        ASSERT_EQ(runtime.path->observedFailures.size(), 1U);
        EXPECT_EQ(runtime.path->observedFailures.front().first,
                  duct::app::FrameFailureKind::DeviceRemoved);
        EXPECT_EQ(runtime.path->observedFailures.front().second, !beforeToken);
        EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
        EXPECT_EQ(runtime.path->PhysicalizedSubmitAttempts(), 0U);
    }
}

TEST(ApplicationRenderPathLifecycle, ExecuteFailureAbortsPhysicalizedResourcesOnce) {
    MockDevice device;
    auto runtime = MakeTestRenderRuntime(TestRenderPathFailureConfig{
        .physicalizeFrame = true,
        .failExecute = true,
    });
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Message(), "test frame graph execute failed");
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 1U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.PhysicalizedAbortAttempts(), 1U);
    EXPECT_EQ(path.PhysicalizedSubmitAttempts(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle, CommandEndFailureAbortsRhiPhysicalizationAndLifecycleOnce) {
    MockDevice device;
    device.SetFailNextCommandListEnd(true);
    auto runtime = MakeTestRenderRuntime(TestRenderPathFailureConfig{
        .physicalizeFrame = true,
    });
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 1U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.PhysicalizedAbortAttempts(), 1U);
    EXPECT_EQ(path.PhysicalizedSubmitAttempts(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle,
     CommandEndFailureWithoutTransientResourcesStillAbortsPhysicalizedFrame) {
    MockDevice device;
    device.SetFailNextCommandListEnd(true);
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 1U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(path.PhysicalizedAbortAttempts(), 1U);
    EXPECT_EQ(path.PhysicalizedSubmitAttempts(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle, SuccessfulFrameWithoutTransientsSettlesPhysicalizationOnce) {
    MockDevice device;
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsOk()) << rendered.GetError().Message();
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(path.PhysicalizedAbortAttempts(), 0U);
    EXPECT_EQ(path.PhysicalizedSubmitAttempts(), 1U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);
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

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(path.PhysicalizedAbortAttempts(), 0U);
    EXPECT_EQ(path.PhysicalizedSubmitAttempts(), 0U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::DeviceLost);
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

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(path.PhysicalizedAbortAttempts(), 0U);
    EXPECT_EQ(path.PhysicalizedSubmitAttempts(), 1U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::DeviceLost);
}

TEST(ApplicationRenderPathLifecycle, LifecyclePresentFailureStillAttemptsRetirement) {
    MockDevice device;
    auto runtime = MakeTestRenderRuntime(TestRenderPathFailureConfig{
        .failPresent = true,
    });
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(path.PresentAttempts(), 1U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle,
     PreparedCleanupFailuresEnterTerminalSafetyAndPreserveErrorChain) {
    TestSceneRuntimeLifecyclePath path(TestRenderPathFailureConfig{
        .failUiDiscard = true,
        .failRuntimeEnd = true,
    });
    EngineContext context{};

    ASSERT_TRUE(path.BeginFrame(context).IsOk());
    ASSERT_TRUE(path.AcquireFrameOutputs(context).IsOk());
    ASSERT_TRUE(path.BeginFrameGraphBuild(context).IsOk());
    ASSERT_TRUE(path.PrepareFrameSubmission().IsOk());

    auto cleanup = path.AbortPreparedFrame(FrameAbortReason::DeviceLost);

    ASSERT_TRUE(cleanup.IsErr());
    EXPECT_EQ(cleanup.GetError().Message(), "test UI discard failed");
    ASSERT_EQ(cleanup.GetError().RelatedErrors().size(), 1U);
    EXPECT_EQ(cleanup.GetError().RelatedErrors()[0].Message(), "test runtime EndFrame failed");
    EXPECT_EQ(path.UiDiscardAttempts(), 1U);
    EXPECT_EQ(path.RuntimeEndAttempts(), 1U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::DeviceLost);
    EXPECT_EQ(path.InFlightCount(), 1U);
    EXPECT_TRUE(path.BeginFrame(context).IsErr());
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

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    EXPECT_TRUE(rendered.IsErr());
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(path.PhysicalizedAbortAttempts(), 0U)
        << "submitted untrackable work must never be released through the unsubmitted path";
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::DeviceLost);
    EXPECT_EQ(path.InFlightCount(), 1U);
    EXPECT_EQ(path.RuntimeFrameEnds(), (std::vector<bool>{true}));
    EXPECT_TRUE(path.MarkGpuFenceRetired(FrameSerial{1}).IsOk());
}

TEST(ApplicationRenderPathLifecycle, ProductDriverPresentationOutOfDateRetiresAndContinues) {
    MockDevice device;
    device.SetSubmitAndPresentBehavior(
        duct::tests::rendering::MockSubmitAndPresentBehavior::PresentationOutOfDate);
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsOk());
    const auto* completion = std::get_if<duct::app::FrameNotPresented>(&rendered.Unwrap());
    ASSERT_NE(completion, nullptr);
    EXPECT_EQ(completion->reason,
              duct::app::FrameNotPresentedReason::PresentationOutOfDateAfterSubmission);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);
    EXPECT_EQ(path.InFlightCount(), 1U);
    EXPECT_EQ(path.RuntimeFrameEnds(), (std::vector<bool>{true}));
    EXPECT_EQ(path.PresentAttempts(), 0U);
    EXPECT_TRUE(path.MarkGpuFenceRetired(FrameSerial{1}).IsOk());
    EXPECT_TRUE(path.BeginFrame(context).IsOk());
    EXPECT_TRUE(path.AbortFrame(FrameAbortReason::ValidationFailed).IsOk());
}

TEST(ApplicationRenderPathLifecycle, ProductDriverPresentedCarriesSubmittedPrimaryExtent) {
    MockDevice device;
    device.SetPrimaryPresentationTarget(1600, 900, duct::rhi::Format::B8G8R8A8_UNorm);
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsOk());
    const auto* completion = std::get_if<duct::app::FramePresented>(&rendered.Unwrap());
    ASSERT_NE(completion, nullptr);
    EXPECT_EQ(completion->presentedExtent.width, 1600U);
    EXPECT_EQ(completion->presentedExtent.height, 900U);
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(path.PresentAttempts(), 1U);
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);
    EXPECT_EQ(path.InFlightCount(), 1U);
    EXPECT_TRUE(path.MarkGpuFenceRetired(FrameSerial{1}).IsOk());
}

TEST(ApplicationRenderPathLifecycle, ProductDriverTrackedPresentFailureRetiresThenReturnsError) {
    MockDevice device;
    device.SetSubmitAndPresentBehavior(
        duct::tests::rendering::MockSubmitAndPresentBehavior::PresentFailed);
    auto runtime = MakeTestRenderRuntime();
    auto& path = *runtime.path;
    auto context = MakeProductContext(device);

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Code(), ErrorCode::BackendFailure);
    EXPECT_EQ(rendered.GetError().Message(), "mock present failed");
    ASSERT_EQ(rendered.GetError().Contexts().size(), 1U);
    EXPECT_EQ(rendered.GetError().Contexts()[0].message,
              "Primary presentation target failed after GPU submission");
    EXPECT_EQ(path.LifecycleState(), duct::render::FrameLifecycleState::Idle);
    EXPECT_EQ(path.InFlightCount(), 1U);
    EXPECT_EQ(path.RuntimeFrameEnds(), (std::vector<bool>{true}));
    EXPECT_EQ(path.PresentAttempts(), 0U);
    EXPECT_TRUE(path.MarkGpuFenceRetired(FrameSerial{1}).IsOk());
}

TEST(ApplicationRenderPathLifecycle, FrameSlotComesFromBoundRhiFrameContext) {
    TestSceneRuntimeLifecyclePath path;
    EngineContext context{};

    ASSERT_TRUE(path.BeginFrame(context).IsOk());
    EXPECT_TRUE(path.CurrentFrameSlot().IsErr());
    ASSERT_TRUE(path.BindFrameResourceContext(FrameResourceContext{
                                                  .frameSlot = 0,
                                                  .framesInFlight = 2,
                                                  .frameSerial = 1,
                                              })
                    .IsOk());
    auto slot = path.CurrentFrameSlot();
    ASSERT_TRUE(slot.IsOk()) << slot.GetError().Message();
    EXPECT_EQ(slot.Unwrap(), 0U);
    ASSERT_TRUE(path.AbortFrame(FrameAbortReason::ValidationFailed).IsOk());
    EXPECT_TRUE(path.CurrentFrameSlot().IsErr());
}

TEST(ApplicationRenderPathLifecycle, RejectsMismatchedRhiSlotButAllowsDistinctSerialDomain) {
    TestSceneRuntimeLifecyclePath path;
    EngineContext context{};

    ASSERT_TRUE(path.BeginFrame(context).IsOk());
    EXPECT_TRUE(path.BindFrameResourceContext(FrameResourceContext{
                                                  .frameSlot = 1,
                                                  .framesInFlight = 2,
                                                  .frameSerial = 1,
                                              })
                    .IsErr());
    EXPECT_TRUE(path.BindFrameResourceContext(FrameResourceContext{
                                                  .frameSlot = 0,
                                                  .framesInFlight = 2,
                                                  .frameSerial = 2,
                                              })
                    .IsOk());
    ASSERT_TRUE(path.AbortFrame(FrameAbortReason::ValidationFailed).IsOk());
}

TEST(ApplicationRenderPathLifecycle, SharedFrameResourceBindingRejectsMismatchedFramesInFlight) {
    auto lifecycleResult = FrameLifecycle::Create(FrameLifecycleDesc{
        .framesInFlight = FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kOwner,
    });
    ASSERT_TRUE(lifecycleResult.IsOk()) << lifecycleResult.GetError().Message();
    auto lifecycle = std::move(lifecycleResult).Unwrap();

    auto tokenResult = lifecycle.BeginFrame(FrameBeginDesc{
        .kind = FrameKind::UiOnly,
        .ownerToken = kOwner,
        .outputSet = MakeOutputSet(),
    });
    ASSERT_TRUE(tokenResult.IsOk()) << tokenResult.GetError().Message();
    auto token = std::move(tokenResult).Unwrap();

    EXPECT_TRUE(duct::app::ValidateFrameResourceBinding(duct::app::FrameResourceBindingDesc{
                                                            .ownerName = "test lifecycle",
                                                            .activeToken = &token,
                                                            .expectedFramesInFlight = 2,
                                                            .context =
                                                                FrameResourceContext{
                                                                    .frameSlot = 0,
                                                                    .framesInFlight = 3,
                                                                    .frameSerial = 1,
                                                                },
                                                        })
                    .IsErr());
}

TEST(ApplicationRenderPathLifecycle, SharedFrameResourceBindingAcceptsExactTokenMatch) {
    auto lifecycleResult = FrameLifecycle::Create(FrameLifecycleDesc{
        .framesInFlight = FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kOwner,
    });
    ASSERT_TRUE(lifecycleResult.IsOk()) << lifecycleResult.GetError().Message();
    auto lifecycle = std::move(lifecycleResult).Unwrap();

    auto tokenResult = lifecycle.BeginFrame(FrameBeginDesc{
        .kind = FrameKind::SceneWithUiComposite,
        .ownerToken = kOwner,
        .outputSet = MakeOutputSet(),
    });
    ASSERT_TRUE(tokenResult.IsOk()) << tokenResult.GetError().Message();
    auto token = std::move(tokenResult).Unwrap();

    EXPECT_TRUE(duct::app::ValidateFrameResourceBinding(duct::app::FrameResourceBindingDesc{
                                                            .ownerName = "test lifecycle",
                                                            .activeToken = &token,
                                                            .expectedFramesInFlight = 2,
                                                            .context =
                                                                FrameResourceContext{
                                                                    .frameSlot = 0,
                                                                    .framesInFlight = 2,
                                                                    .frameSerial = 1,
                                                                },
                                                        })
                    .IsOk());
}

TEST(ApplicationRenderPathLifecycle, SharedFrameResourceBindingAcceptsDistinctRhiSerialDomain) {
    auto lifecycleResult = FrameLifecycle::Create(FrameLifecycleDesc{
        .framesInFlight = FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kOwner,
    });
    ASSERT_TRUE(lifecycleResult.IsOk()) << lifecycleResult.GetError().Message();
    auto lifecycle = std::move(lifecycleResult).Unwrap();

    auto tokenResult = lifecycle.BeginFrame(FrameBeginDesc{
        .kind = FrameKind::SceneWithUiComposite,
        .ownerToken = kOwner,
        .outputSet = MakeOutputSet(),
    });
    ASSERT_TRUE(tokenResult.IsOk()) << tokenResult.GetError().Message();
    auto token = std::move(tokenResult).Unwrap();

    EXPECT_TRUE(duct::app::ValidateFrameResourceBinding(duct::app::FrameResourceBindingDesc{
                                                            .ownerName = "test lifecycle",
                                                            .activeToken = &token,
                                                            .expectedFramesInFlight = 2,
                                                            .context =
                                                                FrameResourceContext{
                                                                    .frameSlot = 0,
                                                                    .framesInFlight = 2,
                                                                    .frameSerial = 2,
                                                                },
                                                        })
                    .IsOk());
}

TEST(ApplicationRenderPathLifecycle, SharedFrameResourceBindingRejectsInvalidRhiSerial) {
    auto lifecycleResult = FrameLifecycle::Create(FrameLifecycleDesc{
        .framesInFlight = FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kOwner,
    });
    ASSERT_TRUE(lifecycleResult.IsOk()) << lifecycleResult.GetError().Message();
    auto lifecycle = std::move(lifecycleResult).Unwrap();

    auto tokenResult = lifecycle.BeginFrame(FrameBeginDesc{
        .kind = FrameKind::SceneWithUiComposite,
        .ownerToken = kOwner,
        .outputSet = MakeOutputSet(),
    });
    ASSERT_TRUE(tokenResult.IsOk()) << tokenResult.GetError().Message();
    auto token = std::move(tokenResult).Unwrap();

    EXPECT_TRUE(duct::app::ValidateFrameResourceBinding(duct::app::FrameResourceBindingDesc{
                                                            .ownerName = "test lifecycle",
                                                            .activeToken = &token,
                                                            .expectedFramesInFlight = 2,
                                                            .context =
                                                                FrameResourceContext{
                                                                    .frameSlot = 0,
                                                                    .framesInFlight = 2,
                                                                    .frameSerial = 0,
                                                                },
                                                        })
                    .IsErr());
}

TEST(ApplicationRenderPathLifecycle, SharedFrameResourceBindingRejectsMismatchedSlot) {
    auto lifecycleResult = FrameLifecycle::Create(FrameLifecycleDesc{
        .framesInFlight = FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kOwner,
    });
    ASSERT_TRUE(lifecycleResult.IsOk()) << lifecycleResult.GetError().Message();
    auto lifecycle = std::move(lifecycleResult).Unwrap();

    auto tokenResult = lifecycle.BeginFrame(FrameBeginDesc{
        .kind = FrameKind::UiOnly,
        .ownerToken = kOwner,
        .outputSet = MakeOutputSet(),
    });
    ASSERT_TRUE(tokenResult.IsOk()) << tokenResult.GetError().Message();
    auto token = std::move(tokenResult).Unwrap();

    EXPECT_TRUE(duct::app::ValidateFrameResourceBinding(duct::app::FrameResourceBindingDesc{
                                                            .ownerName = "test lifecycle",
                                                            .activeToken = &token,
                                                            .expectedFramesInFlight = 2,
                                                            .context =
                                                                FrameResourceContext{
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

    auto lifecycleResult = FrameLifecycle::Create(FrameLifecycleDesc{
        .framesInFlight = FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = FrameBackPressurePolicy::WaitForRetirement,
        .ownerThreadPolicy = OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kOwner,
        .retirementWaiter = &retirementWaiter,
    });
    ASSERT_TRUE(lifecycleResult.IsOk()) << lifecycleResult.GetError().Message();
    auto lifecycle = std::move(lifecycleResult).Unwrap();

    auto tokenResult = lifecycle.BeginFrame(FrameBeginDesc{
        .kind = FrameKind::SceneWithUiComposite,
        .ownerToken = kOwner,
        .outputSet = MakeOutputSet(),
    });
    ASSERT_TRUE(tokenResult.IsOk()) << tokenResult.GetError().Message();
    auto token = std::move(tokenResult).Unwrap();
    ASSERT_TRUE(lifecycle.AcquireOutputs(token).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(token).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(token).IsOk());
    ASSERT_TRUE(lifecycle.ConfirmGpuSubmission(FrameSerial{1}).IsOk());
    ASSERT_TRUE(lifecycle.Present().IsOk());
    auto serial = token.GetFrameSerial();
    ASSERT_TRUE(serial.IsErr()) << "submitted tokens must be expired";
    const FrameSerial submittedSerial{1};
    ASSERT_TRUE(retirementWaiter
                    .TrackSubmittedFrame(submittedSerial,
                                         FrameResourceContext{
                                             .frameSlot = 0,
                                             .framesInFlight = 2,
                                             .frameSerial = 91,
                                         })
                    .IsOk());
    ASSERT_TRUE(lifecycle.RetireFrame(submittedSerial).IsOk());

    device.SetFailNextWaitForFrameCompletion(true);
    EXPECT_TRUE(lifecycle
                    .BeginFrame(FrameBeginDesc{
                        .kind = FrameKind::SceneWithUiComposite,
                        .ownerToken = kOwner,
                        .outputSet = MakeOutputSet(),
                    })
                    .IsErr())
        << "editor composite must not release lifecycle backpressure before the RHI "
           "completion boundary";
    EXPECT_EQ(device.GetWaitForFrameCompletionCount(), 1U);

    auto nextToken = lifecycle.BeginFrame(FrameBeginDesc{
        .kind = FrameKind::SceneWithUiComposite,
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

    auto lifecycleResult = FrameLifecycle::Create(FrameLifecycleDesc{
        .framesInFlight = FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = FrameBackPressurePolicy::WaitForRetirement,
        .ownerThreadPolicy = OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kOwner,
        .retirementWaiter = &retirementWaiter,
    });
    ASSERT_TRUE(lifecycleResult.IsOk()) << lifecycleResult.GetError().Message();
    auto lifecycle = std::move(lifecycleResult).Unwrap();

    auto tokenResult = lifecycle.BeginFrame(FrameBeginDesc{
        .kind = FrameKind::UiOnly,
        .ownerToken = kOwner,
        .outputSet = MakeOutputSet(),
    });
    ASSERT_TRUE(tokenResult.IsOk()) << tokenResult.GetError().Message();
    auto token = std::move(tokenResult).Unwrap();
    ASSERT_TRUE(lifecycle.AcquireOutputs(token).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(token).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(token).IsOk());
    ASSERT_TRUE(lifecycle.ConfirmGpuSubmission(FrameSerial{1}).IsOk());
    ASSERT_TRUE(lifecycle.Present().IsOk());
    const FrameSerial submittedSerial{1};
    ASSERT_TRUE(retirementWaiter
                    .TrackSubmittedFrame(submittedSerial,
                                         FrameResourceContext{
                                             .frameSlot = 0,
                                             .framesInFlight = 2,
                                             .frameSerial = 121,
                                         })
                    .IsOk());
    ASSERT_TRUE(lifecycle.RetireFrame(submittedSerial).IsOk());

    device.SetFailNextWaitForFrameCompletion(true);
    EXPECT_TRUE(lifecycle
                    .BeginFrame(FrameBeginDesc{
                        .kind = FrameKind::UiOnly,
                        .ownerToken = kOwner,
                        .outputSet = MakeOutputSet(),
                    })
                    .IsErr())
        << "manager UI-only frames must not release lifecycle backpressure before the "
           "RHI completion boundary";
    EXPECT_EQ(device.GetWaitForFrameCompletionCount(), 1U);

    auto nextToken = lifecycle.BeginFrame(FrameBeginDesc{
        .kind = FrameKind::UiOnly,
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

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsOk()) << rendered.GetError().Message();
    const auto* completion = std::get_if<duct::app::FrameNotPresented>(&rendered.Unwrap());
    ASSERT_NE(completion, nullptr);
    EXPECT_EQ(completion->reason,
              duct::app::FrameNotPresentedReason::PresentationUnavailableBeforeSubmission);
    EXPECT_TRUE(completion->supplementalPresented)
        << "a presented supplemental target must keep the game loop pacing from presentation";
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
    EXPECT_EQ(runtime.path->buildCount, 1U);
    EXPECT_FALSE(runtime.path->primaryWasAcquired);
    EXPECT_EQ(runtime.path->acquired,
              (std::vector<duct::rhi::PresentationTargetHandle>{supplementalTarget}));
    ASSERT_EQ(runtime.path->reports.size(), 1U);
    const auto* report =
        std::get_if<duct::app::SupplementalFrameSubmitted>(&runtime.path->reports.front());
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

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsOk()) << rendered.GetError().Message();
    const auto* completion = std::get_if<duct::app::FrameNotPresented>(&rendered.Unwrap());
    ASSERT_NE(completion, nullptr);
    EXPECT_FALSE(completion->supplementalPresented)
        << "no target presented, so the game loop may idle-wait";
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(runtime.path->buildCount, 0U);
    ASSERT_EQ(runtime.path->reports.size(), 1U);
    const auto* report =
        std::get_if<duct::app::SupplementalFrameInactive>(&runtime.path->reports.front());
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

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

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

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsOk()) << rendered.GetError().Message();
    EXPECT_NE(std::get_if<duct::app::FramePresented>(&rendered.Unwrap()), nullptr);
    ASSERT_EQ(runtime.path->reports.size(), 1U);
    const auto* report =
        std::get_if<duct::app::SupplementalFrameSubmitted>(&runtime.path->reports.front());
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

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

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

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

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

    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);

    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
}

TEST(ApplicationRenderPathLifecycle, ProductFramesReuseCompletedGpuRuntimeAllocationRecords) {
    MockDevice device;
    auto gpu = duct::gpu_runtime::Runtime::Create({.device = &device});
    ASSERT_TRUE(gpu.IsOk()) << gpu.GetError().Message();
    auto runtime = MakeTestRenderRuntime();
    auto context = MakeProductContext(device);
    context.gpuRuntime = &gpu.Unwrap();
    const duct::gpu_runtime::AllocationDesc desc{
        .size = 4096,
        .alignment = 256,
        .usage = duct::gpu_runtime::AllocationUsage::ShaderRead,
        .resourceKind = duct::gpu_runtime::AllocationResourceKind::PlacedTransientBuffer,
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
        auto completed = device.IssueCompletedRetirementToken(duct::rhi::GpuQueueClass::Graphics,
                                                              "completed frame allocation");
        ASSERT_TRUE(completed.IsOk()) << completed.GetError().Message();
        ASSERT_TRUE(gpu.Unwrap().ReleaseAllocation(allocation.Unwrap(), completed.Unwrap()).IsOk());
        auto rendered =
            duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);
        ASSERT_TRUE(rendered.IsOk()) << rendered.GetError().Message();
        EXPECT_EQ(gpu.Unwrap().CaptureLedgerSnapshot().runtimeAllocationCount, 0U);
        runtime.path->CompleteGpuFrame(FrameSerial{frame + 1});
    }
}

TEST(ApplicationRenderPathLifecycle, ProductFrameKeepsPendingGpuRuntimeAllocationUntilCompletion) {
    MockDevice device;
    auto gpu = duct::gpu_runtime::Runtime::Create({.device = &device});
    ASSERT_TRUE(gpu.IsOk()) << gpu.GetError().Message();
    auto runtime = MakeTestRenderRuntime();
    auto context = MakeProductContext(device);
    context.gpuRuntime = &gpu.Unwrap();
    auto allocation = gpu.Unwrap().TrackAllocation({
        .size = 4096,
        .alignment = 256,
        .usage = duct::gpu_runtime::AllocationUsage::ShaderRead,
        .resourceKind = duct::gpu_runtime::AllocationResourceKind::PlacedTransientBuffer,
        .debugName = "pending frame allocation",
    });
    ASSERT_TRUE(allocation.IsOk()) << allocation.GetError().Message();
    const duct::rhi::GpuRetirementToken pending =
        device.GraphicsRetirementToken(duct::rhi::GpuProgressValue{1000000}, 1);
    ASSERT_TRUE(gpu.Unwrap().ReleaseAllocation(allocation.Unwrap(), pending).IsOk());
    device.MarkCompletedGpuProgressForTest(duct::rhi::GpuProgressValue{100});
    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);
    ASSERT_TRUE(rendered.IsOk()) << rendered.GetError().Message();
    EXPECT_EQ(gpu.Unwrap().CaptureLedgerSnapshot().runtimeAllocationCount, 1U);
    device.MarkCompletedGpuProgressForTest({pending.frontier.values[0]});
    runtime.path->CompleteGpuFrame(FrameSerial{1});
    device.SetFrameConfig(2, 1);
    rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);
    ASSERT_TRUE(rendered.IsOk()) << rendered.GetError().Message();
    EXPECT_EQ(gpu.Unwrap().CaptureLedgerSnapshot().runtimeAllocationCount, 0U);
}

TEST(ApplicationRenderPathLifecycle, ProductFrameCollectsCompletedResourcesBeforeTickFailure) {
    MockDevice device;
    auto gpu = duct::gpu_runtime::Runtime::Create({.device = &device});
    ASSERT_TRUE(gpu.IsOk()) << gpu.GetError().Message();
    auto buffer = gpu.Unwrap().CreateBuffer({
        .size = 256,
        .usage = duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
        .debugName = "completed buffer",
    });
    ASSERT_TRUE(buffer.IsOk()) << buffer.GetError().Message();
    auto completed = device.IssueCompletedRetirementToken(duct::rhi::GpuQueueClass::Graphics,
                                                          "completed buffer");
    ASSERT_TRUE(completed.IsOk()) << completed.GetError().Message();
    ASSERT_TRUE(gpu.Unwrap().RetireBuffer(buffer.Unwrap(), completed.Unwrap()).IsOk());
    auto runtime = MakeTestRenderRuntime({.failTick = true});
    auto context = MakeProductContext(device);
    context.gpuRuntime = &gpu.Unwrap();
    auto rendered =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);
    ASSERT_TRUE(rendered.IsErr());
    EXPECT_EQ(rendered.GetError().Message(), "test tick failed");
    EXPECT_TRUE(device.GetBufferDestroyed(buffer.Unwrap().index));
}

namespace {

constexpr duct::core::AssetId kSceneAdapterEnvironmentAssetId{0x7A11, 1};

[[nodiscard]] auto MakeTestEnvironmentResource() -> duct::resource::EnvironmentResource {
    duct::resource::EnvironmentResourceDesc desc;
    desc.envCubemapSize = 1;
    desc.envCubemapMipLevels = 1;
    desc.irradianceSize = 1;
    desc.prefilterSize = 1;
    desc.prefilterMipLevels = 1;
    desc.maxPrefilterLod = 0.0F;
    desc.envCubemapPixels = std::vector<std::byte>(6U * 8U, std::byte{0});
    desc.irradiancePixels = std::vector<std::byte>(6U * 8U, std::byte{0});
    desc.prefilterPixels = std::vector<std::byte>(6U * 8U, std::byte{0});
    auto created = duct::resource::CreateEnvironmentResource(std::move(desc));
    EXPECT_TRUE(created.IsOk()) << created.GetError().Message();
    return std::move(created).Unwrap();
}

struct SceneAdapterHarness {
    SceneAdapterHarness()
        : resources(vfs), sceneWorld(world), transforms(world), cameraSystem(world) {}

    [[nodiscard]] auto Create(OutputKind outputKind = OutputKind::Swapchain) -> bool {
        device.EnableIndexedMaterials();
        device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
        if (!jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk()) {
            ADD_FAILURE() << "JobSystem initialize failed";
            return false;
        }
        auto gpu =
            duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
        if (!gpu.IsOk()) {
            ADD_FAILURE() << gpu.GetError().Message();
            return false;
        }
        gpuRuntime = std::move(gpu).Unwrap();

        const auto environmentType =
            duct::resource::Traits<duct::resource::EnvironmentResource>::GetTypeHash();
        auto registeredAsset = assets.RegisterAsset(kSceneAdapterEnvironmentAssetId,
                                                    "/adapter/environment.env", environmentType);
        if (registeredAsset.IsErr()) {
            ADD_FAILURE() << registeredAsset.GetError().Message();
            return false;
        }
        auto loadedEnvironment =
            resources.RegisterLoaded("/adapter/environment.env", MakeTestEnvironmentResource());
        if (loadedEnvironment.IsErr()) {
            ADD_FAILURE() << loadedEnvironment.GetError().Message();
            return false;
        }

        auto mountedEngineResources = vfs.Mount(duct::io::MountDesc{
            .virtualRoot = "/engine",
            .physicalRoot = DUCT_ENGINE_RESOURCE_DIR,
            .priority = 200,
        });
        if (mountedEngineResources.IsErr()) {
            ADD_FAILURE() << mountedEngineResources.GetError().Message();
            return false;
        }
        auto registeredBrdfLut = assets.RegisterAsset(
            duct::scene_renderer::kBrdfLutAssetId, duct::scene_renderer::kBrdfLutVfsPath,
            duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash());
        if (registeredBrdfLut.IsErr()) {
            ADD_FAILURE() << registeredBrdfLut.GetError().Message();
            return false;
        }

        auto environmentEntity = sceneWorld.CreateEntity();
        if (environmentEntity.IsErr()) {
            ADD_FAILURE() << environmentEntity.GetError().Message();
            return false;
        }
        auto environmentComponent =
            world.AddComponent<duct::scene::EnvironmentComponent>(environmentEntity.Unwrap());
        if (environmentComponent.IsErr()) {
            ADD_FAILURE() << environmentComponent.GetError().Message();
            return false;
        }
        environmentComponent.Unwrap().get().environment.assetId = kSceneAdapterEnvironmentAssetId;
        environmentComponent.Unwrap().get().isActive = true;

        auto cameraEntity = sceneWorld.CreateEntity();
        if (cameraEntity.IsErr()) {
            ADD_FAILURE() << cameraEntity.GetError().Message();
            return false;
        }
        auto cameraComponent =
            world.AddComponent<duct::camera::CameraComponent>(cameraEntity.Unwrap());
        if (cameraComponent.IsErr()) {
            ADD_FAILURE() << cameraComponent.GetError().Message();
            return false;
        }
        cameraComponent.Unwrap().get().active = true;

        context = EngineContext{
            .rhiDevice = &device,
            .primaryPresentationTarget = device.PrimaryPresentationTarget(),
            .vfs = &vfs,
            .assetRegistry = &assets,
            .resourceRegistry = &resources,
            .world = &world,
            .sceneWorld = &sceneWorld,
            .computeWorldTransforms = &transforms,
            .cameraSystem = &cameraSystem,
            .gpuRuntime = &*gpuRuntime,
            .jobSystem = &jobs,
        };
        auto created = duct::app::BuildSceneRenderSetupDesc(context).AndThen([&](auto setup) {
            if (outputKind == OutputKind::ViewportTexture) {
                auto& output = setup.outputSet.outputs.front();
                output.kind = OutputKind::ViewportTexture;
                output.extent = {640, 360};
                output.extentPolicy = ViewportExtentPolicy::Fixed;
                setup.capabilityRequest.required.push_back(
                    duct::render::Capability::ViewportTextureOutput);
            }
            return duct::app::SceneRenderPathAdapter::Create(context, DUCT_SHADER_PACKAGE_ROOT,
                                                             std::move(setup));
        });
        if (created.IsErr()) {
            ADD_FAILURE() << created.GetError().Message();
            return false;
        }
        adapter = std::move(created).Unwrap();
        return true;
    }

    [[nodiscard]] auto BindFrame(std::uint32_t slot, std::uint64_t serial) -> bool {
        auto bound = adapter->BindFrameResourceContext(FrameResourceContext{
            .frameSlot = slot,
            .framesInFlight = 2,
            .frameSerial = serial,
        });
        if (bound.IsErr()) {
            ADD_FAILURE() << bound.GetError().Message();
            return false;
        }
        return true;
    }

    void Shutdown() {
        if (adapter) {
            adapter->Shutdown(duct::app::RenderPathShutdownContext{
                context, duct::app::RenderPathShutdownDisposition::NormalExit});
            adapter.reset();
        }
        EXPECT_TRUE(jobs.Shutdown().IsOk());
    }

    MockDevice device;
    duct::io::VFS vfs;
    duct::resource::Registry resources;
    duct::resource::AssetRegistry assets;
    duct::ecs::World world;
    duct::scene::World sceneWorld;
    duct::scene::ComputeWorldTransforms transforms;
    duct::camera::CameraSystem cameraSystem;
    duct::jobs::JobSystem jobs;
    std::optional<duct::gpu_runtime::Runtime> gpuRuntime;
    EngineContext context;
    std::unique_ptr<duct::app::SceneRenderPathAdapter> adapter;
};

} // namespace

TEST(ApplicationRenderPathLifecycle,
     SceneAdapterResizeDuringAcquireAbortsOldSceneThenPresentsNewExtent) {
    const LogSessionGuard logSession;
    const auto* logs = CaptureApplicationLogs();
    ASSERT_NE(logs, nullptr);
    SceneAdapterHarness harness;
    ASSERT_TRUE(harness.Create());
    auto created = RenderPathRuntimeContract::CreateManagedPhysicalized(std::move(harness.adapter));
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto runtime = std::move(created).Unwrap();

    harness.device.ResizePrimaryOnNextAcquireForTest(1011, 683);
    auto transition = duct::app::product_render_runtime::detail::RunFrame(harness.device, runtime,
                                                                          harness.context);
    EXPECT_EQ(harness.device.GetAbortPresentationBatchCount(), 1U);
    EXPECT_EQ(harness.device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(harness.device.GetCreatePlacedTextureCount(), 0U);
    EXPECT_EQ(harness.device.GetWaitIdleCount(), 0U);
    constexpr std::string_view resize =
        "Scene swapchain resized after extraction: 1280x720 -> 1011x683";
    const auto matching = [resize](const auto& entry) {
        return entry.category == "RenderFrameTransaction" &&
               entry.message.find(resize) != std::string::npos;
    };
    const auto diagnostic = std::ranges::find_if(logs->entries, matching);
    EXPECT_EQ(std::ranges::count_if(logs->entries, matching), 1);
    if (diagnostic != logs->entries.end()) {
        EXPECT_EQ(diagnostic->level, duct::log::Level::Debug);
    }
    EXPECT_TRUE(transition.IsOk()) << transition.GetError().Message();
    if (transition.IsOk()) {
        const auto* skipped = std::get_if<duct::app::FrameNotPresented>(&transition.Unwrap());
        EXPECT_NE(skipped, nullptr);
        if (skipped) {
            EXPECT_EQ(skipped->reason,
                      duct::app::FrameNotPresentedReason::RecoverableRenderPathFailure);
        }
    }

    harness.device.SetFrameConfig(2, 1);
    auto next = duct::app::product_render_runtime::detail::RunFrame(harness.device, runtime,
                                                                    harness.context);
    EXPECT_TRUE(next.IsOk()) << next.GetError().Message();
    if (next.IsOk()) {
        const auto* presented = std::get_if<duct::app::FramePresented>(&next.Unwrap());
        EXPECT_NE(presented, nullptr);
        if (presented) {
            EXPECT_EQ(presented->presentedExtent.width, 1011U);
            EXPECT_EQ(presented->presentedExtent.height, 683U);
        }
    }
    EXPECT_EQ(harness.device.GetAbortPresentationBatchCount(), 1U);
    EXPECT_EQ(harness.device.GetSubmitAndPresentCount(), 1U);
    const auto& textures = harness.device.GetPlacedTextureDescs();
    EXPECT_TRUE(std::ranges::any_of(textures, [](const auto& placed) {
        return placed.texture.width == 1011 && placed.texture.height == 683;
    }));
    EXPECT_EQ(harness.device.GetWaitIdleCount(), 0U);
    runtime.Path().Shutdown(
        {harness.context, duct::app::RenderPathShutdownDisposition::NormalExit});
    harness.Shutdown();
}

TEST(ApplicationRenderPathLifecycle, SceneResizeTransitionDoesNotHideAbortFailureOrDeviceLoss) {
    const LogSessionGuard logSession;
    const auto* logs = CaptureApplicationLogs();
    ASSERT_NE(logs, nullptr);
    for (const bool losesDevice : {false, true}) {
        SCOPED_TRACE(losesDevice);
        SceneAdapterHarness harness;
        ASSERT_TRUE(harness.Create());
        auto created =
            RenderPathRuntimeContract::CreateManagedPhysicalized(std::move(harness.adapter));
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        auto runtime = std::move(created).Unwrap();
        harness.device.ResizePrimaryOnNextAcquireForTest(1011, 683);
        harness.device.SetPresentationAbortHookForTest([&]() -> Result<void> {
            if (losesDevice) {
                harness.device.NotifyDeviceLost();
                return Result<void>::Ok();
            }
            return Result<void>::Err(ErrorCode::BackendFailure, "test image return failed",
                                     duct::ErrorSubsystem::Rendering);
        });

        auto result = duct::app::product_render_runtime::detail::RunFrame(harness.device, runtime,
                                                                          harness.context);
        EXPECT_TRUE(result.IsErr());
        if (result.IsErr()) {
            const auto& error = result.GetError();
            EXPECT_EQ(error.Code(),
                      losesDevice ? ErrorCode::DeviceLost : ErrorCode::SwapchainOutOfDate);
            const auto details = duct::FormatError(error);
            EXPECT_NE(details.find("1280x720 -> 1011x683"), std::string::npos);
            if (!losesDevice) {
                EXPECT_NE(details.find("test image return failed"), std::string::npos);
            }
        }
        EXPECT_FALSE(std::ranges::any_of(logs->entries, [](const auto& entry) {
            return entry.level == duct::log::Level::Debug &&
                   entry.message.find("Scene swapchain resized after extraction") !=
                       std::string::npos;
        }));
        EXPECT_EQ(harness.device.GetAbortPresentationBatchCount(), 1U);
        EXPECT_EQ(harness.device.GetSubmitAndPresentCount(), 0U);
        runtime.Path().Shutdown(
            {harness.context, duct::app::RenderPathShutdownDisposition::RuntimeFailure});
        harness.Shutdown();
    }
}

TEST(ApplicationRenderPathLifecycle, SceneAdapterFixedViewportIgnoresHostResizeDuringAcquire) {
    SceneAdapterHarness harness;
    ASSERT_TRUE(harness.Create(OutputKind::ViewportTexture));
    auto created = RenderPathRuntimeContract::CreateManagedPhysicalized(std::move(harness.adapter));
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto runtime = std::move(created).Unwrap();
    harness.device.ResizePrimaryOnNextAcquireForTest(1011, 683);
    auto frame = duct::app::product_render_runtime::detail::RunFrame(harness.device, runtime,
                                                                     harness.context);
    EXPECT_TRUE(frame.IsOk()) << frame.GetError().Message();
    if (frame.IsOk()) {
        const auto* presented = std::get_if<duct::app::FramePresented>(&frame.Unwrap());
        EXPECT_NE(presented, nullptr);
        if (presented) {
            EXPECT_EQ(presented->presentedExtent.width, 1011U);
            EXPECT_EQ(presented->presentedExtent.height, 683U);
        }
    }
    EXPECT_EQ(harness.device.GetAbortPresentationBatchCount(), 0U);
    EXPECT_EQ(harness.device.GetSubmitAndPresentCount(), 1U);
    const auto& textures = harness.device.GetPlacedTextureDescs();
    EXPECT_TRUE(std::ranges::any_of(textures, [](const auto& placed) {
        return placed.texture.width == 640 && placed.texture.height == 360;
    }));
    EXPECT_FALSE(std::ranges::any_of(textures, [](const auto& placed) {
        return placed.texture.width == 1011 || placed.texture.height == 683;
    }));
    runtime.Path().Shutdown(
        {harness.context, duct::app::RenderPathShutdownDisposition::NormalExit});
    harness.Shutdown();
}

TEST(ApplicationRenderPathLifecycle, SceneRenderPathAdapterDirectFrameBuildsGraphAndAborts) {
    SceneAdapterHarness harness;
    ASSERT_TRUE(harness.Create());

    ASSERT_TRUE(harness.adapter->BeginFrame(harness.context).IsOk());
    ASSERT_TRUE(harness.BindFrame(0, 1));
    ASSERT_TRUE(harness.adapter->AcquireFrameOutputs(harness.context).IsOk());
    ASSERT_TRUE(harness.adapter->BeginFrameGraphBuild(harness.context).IsOk());
    ASSERT_TRUE(harness.adapter->Tick(harness.context).IsOk());

    auto primary =
        harness.device.GetPresentationTargetInfo(harness.device.PrimaryPresentationTarget());
    ASSERT_TRUE(primary.IsOk()) << primary.GetError().Message();
    const duct::rhi::AcquiredPresentationTarget acquired[]{
        {.target = harness.device.PrimaryPresentationTarget(), .info = primary.Unwrap()},
    };
    duct::frame_graph::Graph graph;
    duct::app::RenderPathFrameContext graphContext{
        .engine = harness.context,
        .frameGraph = graph,
        .renderFrameResource =
            FrameResourceContext{.frameSlot = 0, .framesInFlight = 2, .frameSerial = 1},
        .acquiredPresentationTargets = acquired,
    };
    auto built = harness.adapter->BuildFrameGraph(graphContext);
    ASSERT_TRUE(built.IsOk()) << built.GetError().Message();

    ASSERT_TRUE(harness.adapter->PrepareFrameSubmission().IsOk());
    ASSERT_TRUE(
        harness.adapter->AbortPreparedFrame(duct::render::FrameAbortReason::ValidationFailed)
            .IsOk());
    EXPECT_TRUE(harness.adapter->CurrentFrameSlot().IsErr());

    ASSERT_TRUE(harness.adapter->BeginFrame(harness.context).IsOk());
    ASSERT_TRUE(harness.BindFrame(1, 2));
    ASSERT_TRUE(harness.adapter->AcquireFrameOutputs(harness.context).IsOk());
    ASSERT_TRUE(harness.adapter->BeginFrameGraphBuild(harness.context).IsOk());
    ASSERT_TRUE(harness.adapter->Tick(harness.context).IsOk());
    ASSERT_TRUE(
        harness.adapter->AbortFrame(duct::render::FrameAbortReason::ValidationFailed).IsOk());
    EXPECT_TRUE(harness.adapter->CurrentFrameSlot().IsErr());
    harness.Shutdown();
}

TEST(ApplicationRenderPathLifecycle,
     SceneRenderPathAdapterAbortAfterPreparedSubmissionFailsWithoutStaleTokenAdvance) {
    SceneAdapterHarness harness;
    ASSERT_TRUE(harness.Create());

    ASSERT_TRUE(harness.adapter->BeginFrame(harness.context).IsOk());
    ASSERT_TRUE(harness.BindFrame(0, 1));
    ASSERT_TRUE(harness.adapter->AcquireFrameOutputs(harness.context).IsOk());
    ASSERT_TRUE(harness.adapter->BeginFrameGraphBuild(harness.context).IsOk());
    ASSERT_TRUE(harness.adapter->Tick(harness.context).IsOk());
    ASSERT_TRUE(harness.adapter->PrepareFrameSubmission().IsOk());

    auto aborted = harness.adapter->AbortFrame(duct::render::FrameAbortReason::ValidationFailed);
    ASSERT_TRUE(aborted.IsErr());
    EXPECT_EQ(aborted.GetError().Code(), duct::ErrorCode::InvalidState);

    EXPECT_TRUE(harness.adapter->Tick(harness.context).IsErr())
        << "the runtime/input layer must be invalidated even when the lifecycle abort fails";
    EXPECT_TRUE(harness.adapter->CurrentFrameSlot().IsErr());
    auto next = harness.adapter->BeginFrame(harness.context);
    ASSERT_TRUE(next.IsErr())
        << "the failed abort must terminate instead of advancing the stale frame token";
    EXPECT_EQ(next.GetError().Code(), duct::ErrorCode::DeviceLost);
    harness.Shutdown();
}

TEST(ApplicationRenderPathLifecycle,
     SceneAdapterLostShutdownAbandonsFramesAndKeepsDeviceLostRecord) {
    const LogSessionGuard logSession;
    ASSERT_TRUE(duct::log::Init({.enableConsoleSink = false,
                                 .enableFileSink = false,
                                 .filePath = "",
                                 .truncateFile = false})
                    .IsOk());
    duct::log::SetLevel(duct::log::Level::Verbose);
    auto sink = std::make_unique<CapturingLogSink>();
    const auto* capture = sink.get();
    ASSERT_TRUE(duct::log::AddSink(std::move(sink)).IsOk());

    const auto runScenario = [&](bool deviceReportsLost) {
        SceneAdapterHarness harness;
        ASSERT_TRUE(harness.Create());

        ASSERT_TRUE(harness.adapter->BeginFrame(harness.context).IsOk());
        ASSERT_TRUE(harness.BindFrame(0, 1));
        ASSERT_TRUE(harness.adapter->AcquireFrameOutputs(harness.context).IsOk());
        ASSERT_TRUE(harness.adapter->BeginFrameGraphBuild(harness.context).IsOk());
        ASSERT_TRUE(harness.adapter->Tick(harness.context).IsOk());
        ASSERT_TRUE(harness.adapter->PrepareFrameSubmission().IsOk());
        // The transaction's device-lost entry for a frame whose GPU completion can no longer be
        // proven; only the first scenario additionally marks the mock device itself lost.
        ASSERT_TRUE(
            harness.adapter->NotifySubmittedFrameDeviceLost("unit-test device loss").IsOk());
        if (deviceReportsLost) {
            harness.device.NotifyDeviceLost();
            harness.device.SetFailNextCompletedToken(true);
        }

        harness.adapter->Shutdown(duct::app::RenderPathShutdownContext{
            harness.context, duct::app::RenderPathShutdownDisposition::NormalExit});

        auto afterShutdown = harness.adapter->BeginFrame(harness.context);
        ASSERT_TRUE(afterShutdown.IsErr());
        EXPECT_NE(std::string(afterShutdown.GetError().Message()).find("Destroyed"),
                  std::string::npos)
            << afterShutdown.GetError().Message();

        EXPECT_EQ(harness.device.GetSubmitAndPresentCount(), 0U);
        EXPECT_EQ(harness.device.GetAbortPresentationBatchCount(), 0U);
        if (deviceReportsLost) {
            auto completed = harness.device.IssueCompletedRetirementToken(
                duct::rhi::GpuQueueClass::Graphics, "lost-shutdown probe");
            ASSERT_TRUE(completed.IsErr());
            EXPECT_NE(std::string(completed.GetError().Message())
                          .find("mock completed token creation failed"),
                      std::string::npos)
                << "a device-lost close must not request a completed retirement token";
        }

        harness.adapter.reset();
        EXPECT_TRUE(harness.jobs.Shutdown().IsOk());
    };
    runScenario(true);
    runScenario(false);

    ASSERT_TRUE(duct::log::Flush().IsOk());
    std::size_t lostRecords = 0;
    bool sawDeviceLostRecord = false;
    bool sawFrameLifecycleLostRecord = false;
    for (const auto& entry : capture->entries) {
        if (entry.category != "SceneRenderPathAdapter" || entry.level != duct::log::Level::Error ||
            entry.message.find("closed without GPU retirement") == std::string::npos) {
            continue;
        }
        ++lostRecords;
        EXPECT_NE(entry.message.find("abandoned in-flight frames=1"), std::string::npos)
            << entry.message;
        sawDeviceLostRecord =
            sawDeviceLostRecord || entry.message.find("device lost=yes") != std::string::npos;
        sawFrameLifecycleLostRecord = sawFrameLifecycleLostRecord ||
                                      entry.message.find("device lost=no") != std::string::npos;
    }
    EXPECT_EQ(lostRecords, 2U);
    EXPECT_TRUE(sawDeviceLostRecord);
    EXPECT_TRUE(sawFrameLifecycleLostRecord);
}

TEST(FrameTiming, WaitIsBothCallsAndWorkKeepsTheGap) {
    duct::app::FrameTiming frame{.frameSerial = 42, .startNs = 1000, .intervalNs = 100};
    EXPECT_FALSE(frame.WaitNs());
    EXPECT_FALSE(frame.WorkNs());
    frame.waits = std::array{duct::app::CpuWaitSpan{10, 20}, duct::app::CpuWaitSpan{70, 15}};
    EXPECT_EQ(frame.WaitNs(), 35U);
    EXPECT_EQ(frame.WorkNs(), 65U);
}

TEST(ApplicationRenderPathLifecycle, CpuTimingUsesRhiIdentityAndTwoSeparateWaitSpans) {
    MockDevice device;
    // Advance only the RHI domain. The product lifecycle still begins with serial 1.
    const duct::rhi::PresentationTargetRequest requests[]{{device.PrimaryPresentationTarget()}};
    auto prior = device.BeginPresentationBatch(requests);
    ASSERT_TRUE(prior.IsOk());
    auto active = std::get<duct::rhi::PresentationBatchActive>(std::move(prior).Unwrap());
    ASSERT_TRUE(device.AbortPresentationBatch(std::move(active.batch)).IsOk());
    auto runtime = MakeTestRenderRuntime();
    auto context = MakeProductContext(device);
    auto start = duct::platform::ReadMonotonicTimeNs();
    duct::app::FrameTiming timing{.startNs = start};
    auto result = duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract,
                                                                      context, nullptr, &timing);
    ASSERT_TRUE(result.IsOk()) << duct::FormatError(result.GetError());
    EXPECT_EQ(timing.frameSerial, 2U);
    const auto end = duct::platform::ReadMonotonicTimeNs();
    timing.intervalNs = end - timing.startNs;
    ASSERT_TRUE(timing.waits);
    const auto& waits = *timing.waits;
    EXPECT_LE(waits[0].offsetNs + waits[0].durationNs, waits[1].offsetNs);
    EXPECT_LE(waits[1].offsetNs + waits[1].durationNs, timing.intervalNs);
    EXPECT_LE(*timing.WaitNs(), timing.intervalNs);
    EXPECT_EQ(*timing.WorkNs() + *timing.WaitNs(), timing.intervalNs);
    EXPECT_EQ(runtime.path->LifecycleState(), duct::render::FrameLifecycleState::Idle);
}

TEST(ApplicationRenderPathLifecycle, CpuTimingDoesNotPublishFailedOrInactiveFrames) {
    for (const bool inactive : {false, true}) {
        SCOPED_TRACE(inactive);
        MockDevice device;
        if (inactive)
            device.SetPrimaryPresentationTarget(0, 0, duct::rhi::Format::B8G8R8A8_UNorm);
        auto runtime = MakeTestRenderRuntime({.failExecute = !inactive});
        auto context = MakeProductContext(device);
        duct::app::FrameTiming timing{.frameSerial = 99,
                                      .startNs = duct::platform::ReadMonotonicTimeNs()};
        auto result = duct::app::product_render_runtime::detail::RunFrame(
            device, runtime.contract, context, nullptr, &timing);
        EXPECT_EQ(result.IsOk(), inactive);
        EXPECT_EQ(timing.frameSerial, 0U);
        EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
        EXPECT_EQ(runtime.path->LifecycleState(), duct::render::FrameLifecycleState::Idle);
    }
}

class GpuFrameTimerReadback : public testing::Test {
  protected:
    void RecordFrame(double period, std::uint32_t validBits,
                     std::initializer_list<const char*> passes) {
        device_.EnableTimestamps(period, validBits);
        auto created = duct::app::GpuFrameTimer::Create(device_, 1);
        ASSERT_TRUE(created.IsOk());
        timer_ = std::move(created).Unwrap();
        auto capture = timer_->BeginFrame({0, 1, 1}, commands_);
        ASSERT_TRUE(capture.IsOk());
        for (const auto* name : passes)
            capture.Unwrap().passes->push_back({name, duct::profiler::Owner::Scene, name});
        ASSERT_TRUE(timer_->EndFrame({0, 1, 1}, commands_).IsOk());
        timer_->CommitFrame({0, 1, 1}, static_cast<std::uint32_t>(passes.size()), 0);
    }
    MockDevice device_;
    duct::tests::rendering::MockCommandList commands_;
    std::unique_ptr<duct::app::GpuFrameTimer> timer_;
};

TEST_F(GpuFrameTimerReadback, FractionalPeriodKeepsExactlyAttributedTicksValid) {
    constexpr double kPeriod = 1.0e9 / 24000000.0;
    ASSERT_NO_FATAL_FAILURE(RecordFrame(kPeriod, 64, {"first", "second"}));
    device_.timestampTicks = {0, 0, 1, 1, 7, 7};
    auto next = timer_->BeginFrame({0, 1, 2}, commands_);
    ASSERT_TRUE(next.IsOk()) << duct::FormatError(next.GetError());
    const auto& frame = timer_->Latest();
    EXPECT_EQ(frame.status, duct::app::GpuTimingStatus::Ready);
    EXPECT_DOUBLE_EQ(frame.frameGpuNs, 7 * kPeriod);
    EXPECT_DOUBLE_EQ(frame.unattributedGpuNs, 0);
    ASSERT_EQ(frame.passes.size(), 2U);
    EXPECT_DOUBLE_EQ(frame.passes[0].gpuNs, kPeriod);
    EXPECT_DOUBLE_EQ(frame.passes[1].gpuNs, 6 * kPeriod);
}

TEST_F(GpuFrameTimerReadback, CounterRolloverKeepsUnattributedTicks) {
    ASSERT_NO_FATAL_FAILURE(RecordFrame(2.5, 8, {"wrapped"}));
    device_.timestampTicks = {250, 252, 255, 5};
    ASSERT_TRUE(timer_->BeginFrame({0, 1, 2}, commands_).IsOk());
    EXPECT_DOUBLE_EQ(timer_->Latest().frameGpuNs, 27.5);
    EXPECT_DOUBLE_EQ(timer_->Latest().unattributedGpuNs, 20);
}

TEST_F(GpuFrameTimerReadback, RejectsPassTicksExceedingFrameWithoutPublishingInvalidTiming) {
    ASSERT_NO_FATAL_FAILURE(RecordFrame(1.0e9 / 24000000.0, 64, {"first", "second"}));
    device_.timestampTicks = {0, 0, 5, 5, 11, 10};
    auto next = timer_->BeginFrame({0, 1, 2}, commands_);
    ASSERT_TRUE(next.IsErr());
    EXPECT_EQ(next.GetError().Code(), duct::ErrorCode::BackendFailure);
    EXPECT_EQ(timer_->Latest().status, duct::app::GpuTimingStatus::Waiting);
    EXPECT_EQ(timer_->Latest().frameSerial, 0U);
}

TEST_F(GpuFrameTimerReadback, InvertedPassMarkersDoNotDiscardTheOtherSamples) {
    ASSERT_NO_FATAL_FAILURE(RecordFrame(1.0, 64, {"inverted", "valid"}));
    device_.timestampTicks = {100, 320, 300, 400, 500, 600};
    const auto next = timer_->BeginFrame({0, 1, 2}, commands_);
    ASSERT_TRUE(next.IsOk()) << duct::FormatError(next.GetError());
    const auto& frame = timer_->Latest();
    EXPECT_TRUE(frame.truncated);
    EXPECT_DOUBLE_EQ(frame.frameGpuNs, 500.0);
    EXPECT_DOUBLE_EQ(frame.unattributedGpuNs, 400.0);
    ASSERT_EQ(frame.passes.size(), 1U);
    EXPECT_EQ(frame.passes.front().name, "valid");
    EXPECT_DOUBLE_EQ(frame.passes.front().gpuNs, 100.0);
}

TEST_F(GpuFrameTimerReadback, OverlappingNativeMarkersAttributeTheUnion) {
    ASSERT_NO_FATAL_FAILURE(RecordFrame(1.0, 64, {"first", "second"}));
    device_.timestampTicks = {100, 250, 500, 150, 525, 600};
    const auto next = timer_->BeginFrame({0, 1, 2}, commands_);
    ASSERT_TRUE(next.IsOk()) << duct::FormatError(next.GetError());
    const auto& frame = timer_->Latest();
    EXPECT_FALSE(frame.truncated);
    EXPECT_DOUBLE_EQ(frame.frameGpuNs, 500.0);
    EXPECT_DOUBLE_EQ(frame.unattributedGpuNs, 125.0);
    ASSERT_EQ(frame.passes.size(), 2U);
    EXPECT_DOUBLE_EQ(frame.passes[0].gpuNs, 250.0);
    EXPECT_DOUBLE_EQ(frame.passes[1].gpuNs, 375.0);
}

TEST(GpuFrameTimer, RetiredSlotKeepsOwnerStartAndOriginalCalibrationAcrossRollover) {
    MockDevice device;
    device.EnableTimestamps(2.5, 8);
    device.timestampClock = duct::rhi::TimestampClock{240, 1000};
    auto created = duct::app::GpuFrameTimer::Create(device, 2);
    ASSERT_TRUE(created.IsOk());
    auto timer = std::move(created).Unwrap();
    ASSERT_NE(timer, nullptr);
    EXPECT_EQ(device.timestampPoolQueryCount, 2U * duct::rhi::TimestampSegmentLength(1024));
    duct::tests::rendering::MockCommandList commands;
    const duct::rhi::FrameResourceContext first{0, 2, 41};
    auto capture = timer->BeginFrame(first, commands);
    ASSERT_TRUE(capture.IsOk());
    capture.Unwrap().passes->push_back({"scene_color/editor.thumbnail.preview",
                                        duct::profiler::Owner::Editor, "Thumbnail · Scene color"});
    *capture.Unwrap().truncated = true;
    ASSERT_TRUE(timer->EndFrame(first, commands).IsOk());
    timer->CommitFrame(first, 1, 0);
    EXPECT_EQ(timer->Latest().status, duct::app::GpuTimingStatus::Waiting);
    device.timestampClock = duct::rhi::TimestampClock{50, 9000};
    device.timestampTicks = {250, 254, 2, 20};
    ASSERT_TRUE(timer->BeginFrame({0, 2, 43}, commands).IsOk());
    const auto& frame = timer->Latest();
    EXPECT_EQ(frame.frameSerial, 41U);
    EXPECT_EQ(frame.status, duct::app::GpuTimingStatus::Ready);
    EXPECT_TRUE(frame.truncated);
    EXPECT_EQ(frame.passLimit, 64U);
    EXPECT_EQ(frame.gpuStartCpuNs, 1025U);
    EXPECT_DOUBLE_EQ(frame.frameGpuNs, 65.0);
    EXPECT_DOUBLE_EQ(frame.unattributedGpuNs, 55.0);
    ASSERT_EQ(frame.passes.size(), 1U);
    EXPECT_EQ(frame.passes[0].name, "scene_color/editor.thumbnail.preview");
    EXPECT_EQ(frame.passes[0].owner, duct::profiler::Owner::Editor);
    EXPECT_EQ(frame.passes[0].displayName, "Thumbnail · Scene color");
    EXPECT_DOUBLE_EQ(frame.passes[0].startNs, 10.0);
    EXPECT_DOUBLE_EQ(frame.passes[0].gpuNs, 10.0);
    timer.reset();
    EXPECT_EQ(device.timestampDestroyedPools, 1U);
}

TEST(GpuFrameTimer, UnsupportedCalibrationKeepsRelativeTimingAndNotReadyDoesNotFabricateAFrame) {
    MockDevice device;
    device.EnableTimestamps();
    auto created = duct::app::GpuFrameTimer::Create(device, 1);
    ASSERT_TRUE(created.IsOk());
    auto timer = std::move(created).Unwrap();
    duct::tests::rendering::MockCommandList commands;
    ASSERT_TRUE(timer->BeginFrame({0, 1, 1}, commands).IsOk());
    ASSERT_TRUE(timer->EndFrame({0, 1, 1}, commands).IsOk());
    timer->CommitFrame({0, 1, 1}, 0, 0);
    ASSERT_TRUE(timer->BeginFrame({0, 1, 2}, commands).IsOk());
    EXPECT_EQ(timer->Latest().frameSerial, 0U);
    EXPECT_EQ(timer->Latest().status, duct::app::GpuTimingStatus::Waiting);
    ASSERT_TRUE(timer->EndFrame({0, 1, 2}, commands).IsOk());
    timer->CommitFrame({0, 1, 2}, 0, 0);
    device.timestampTicks = {100, 140};
    ASSERT_TRUE(timer->BeginFrame({0, 1, 3}, commands).IsOk());
    EXPECT_EQ(timer->Latest().frameSerial, 2U);
    EXPECT_FALSE(timer->Latest().gpuStartCpuNs);
    EXPECT_DOUBLE_EQ(timer->Latest().frameGpuNs, 40.0);
    EXPECT_DOUBLE_EQ(timer->Latest().unattributedGpuNs, 40.0);
}

TEST(GpuFrameTimer, CaptureFrameBeyond512PassesKeepsTheTailInTheSameRetiredSlot) {
    MockDevice device;
    device.EnableTimestamps();
    auto created = duct::app::GpuFrameTimer::Create(device, 2);
    ASSERT_TRUE(created.IsOk());
    auto timer = std::move(created).Unwrap();
    duct::tests::rendering::MockCommandList commands;
    auto recorder =
        duct::profiler::Recorder::Create([]() noexcept -> std::uint64_t { return 1; }, 1);
    ASSERT_TRUE(recorder.IsOk());
    recorder.Unwrap()->SetEnabled(true);
    (void)recorder.Unwrap()->BeginFrame(false);
    auto capture = timer->BeginFrame({1, 2, 71}, commands);
    ASSERT_TRUE(capture.IsOk());
    ASSERT_GE(capture.Unwrap().passLimit, 600U);
    for (std::uint32_t pass = 0; pass < 600; ++pass)
        capture.Unwrap().passes->push_back({"pass_" + std::to_string(pass)});
    ASSERT_TRUE(timer->EndFrame({1, 2, 71}, commands).IsOk());
    timer->CommitFrame({1, 2, 71}, 600, 0);
    device.timestampTicks.resize(1202);
    for (std::uint32_t tick = 0; tick < device.timestampTicks.size(); ++tick)
        device.timestampTicks[tick] = tick;
    recorder.Unwrap()->SetEnabled(false);
    (void)recorder.Unwrap()->BeginFrame(false);
    auto ordinary = timer->BeginFrame({1, 2, 73}, commands);
    ASSERT_TRUE(ordinary.IsOk());
    EXPECT_EQ(ordinary.Unwrap().passLimit, 64U);
    const auto& result = timer->Latest();
    EXPECT_EQ(result.frameSerial, 71U);
    EXPECT_EQ(result.passLimit, 1024U);
    EXPECT_FALSE(result.truncated);
    ASSERT_EQ(result.passes.size(), 600U);
    EXPECT_EQ(result.passes.back().name, "pass_599");
    EXPECT_DOUBLE_EQ(result.passes.back().startNs, 1199);
    EXPECT_DOUBLE_EQ(result.passes.back().gpuNs, 1);
    EXPECT_DOUBLE_EQ(result.frameGpuNs, 1201);
}

TEST(GpuFrameTimer, CalibrationAndReadbackDeviceLossKeepTheirFailureAndFrameCleanup) {
    for (const bool readback : {false, true}) {
        SCOPED_TRACE(readback);
        MockDevice device;
        device.EnableTimestamps();
        auto created = duct::app::GpuFrameTimer::Create(device, 1);
        ASSERT_TRUE(created.IsOk());
        auto timer = std::move(created).Unwrap();
        duct::tests::rendering::MockCommandList commands;
        const duct::Error failure{duct::ErrorCode::DeviceLost, "timestamp device lost",
                                  duct::ErrorSubsystem::Rendering};
        if (readback) {
            ASSERT_TRUE(timer->BeginFrame({0, 1, 10}, commands).IsOk());
            ASSERT_TRUE(timer->EndFrame({0, 1, 10}, commands).IsOk());
            timer->CommitFrame({0, 1, 10}, 0, 0);
            device.timestampReadFailure = failure;
        } else {
            device.timestampClockFailure = failure;
        }
        auto runtime = MakeTestRenderRuntime();
        auto context = MakeProductContext(device);
        auto result = duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract,
                                                                          context, timer.get());
        ASSERT_TRUE(result.IsErr());
        EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::DeviceLost);
        EXPECT_EQ(device.GetAbortPresentationBatchCount(), 1U);
        EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
        EXPECT_EQ(timer->Latest().frameSerial, 0U);
    }
}

TEST(GpuFrameTimer, GraphicsUnattributedIsIndependentOfConcurrentPasses) {
    using namespace duct;
    using enum rhi::GpuQueueClass;
    MockDevice device;
    device.EnableTimestamps(2.0, 8);
    device.timestampClock = rhi::TimestampClock{250, 1000, 2};
    const auto compute = rhi::QueueIndex(Compute);
    const auto copy = rhi::QueueIndex(Copy);
    device.timestampCapabilities[copy] = {true, 8, 5.0, true};
    device.timestampCapabilities[compute] = {true, 16, 1.0, true};
    device.queueClocks[copy] = rhi::TimestampClock{100, 1005, 2};
    device.queueClocks[compute] = rhi::TimestampClock{10, 1010, 2};
    auto created = app::GpuFrameTimer::Create(device, 1);
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    auto timer = std::move(created).Unwrap();
    tests::rendering::MockCommandList commands;
    const rhi::FrameResourceContext first{0, 1, 1};
    ASSERT_TRUE(timer->PrepareFrame(first).IsOk());
    for (const auto lane : {Copy, Compute}) {
        const auto id = lane == Copy ? 0U : 1U;
        auto begin =
            timer->BeginBatch(first, {.batchId = id, .queue = lane, .passes = {id}}, commands);
        ASSERT_TRUE(begin.IsOk()) << FormatError(begin.GetError());
        ASSERT_TRUE(begin.Unwrap());
        begin.Unwrap()->passes->push_back({"aux"});
        ASSERT_TRUE(timer->EndBatch(first, commands).IsOk());
        timer->CommitBatch(first, id, {lane, 1, device.QueueDeviceGeneration()}, 0);
    }
    auto main = timer->BeginFrame(first, commands);
    ASSERT_TRUE(main.IsOk()) << FormatError(main.GetError());
    main.Unwrap().passes->push_back({"graphics"});
    ASSERT_TRUE(timer->EndFrame(first, commands).IsOk());
    timer->CommitFrame(first, 1, 2);
    device.timestampTicks = {250, 255, 34, 44};
    device.queueTicks[copy] = {100, 100, 117, 118};
    device.queueTicks[compute] = {10, 11, 85, 90};
    ASSERT_TRUE(timer->PrepareFrame({0, 1, 2}).IsOk());
    const auto& frame = timer->Latest();
    ASSERT_TRUE(frame.multiQueueSpanNs && frame.overlapNs);
    EXPECT_DOUBLE_EQ(frame.frameGpuNs, 100);
    EXPECT_DOUBLE_EQ(frame.unattributedGpuNs, 30);
    EXPECT_DOUBLE_EQ(*frame.multiQueueSpanNs, 100);
    EXPECT_GT(*frame.overlapNs, 0);
    ASSERT_TRUE(frame.queues[copy].measuredPassNs && frame.queues[compute].measuredPassNs);
    EXPECT_DOUBLE_EQ(*frame.queues[copy].measuredPassNs, 85);
    EXPECT_DOUBLE_EQ(*frame.queues[compute].measuredPassNs, 74);
    EXPECT_EQ(frame.queues[0].timelineWaitCount, 2U);
    EXPECT_EQ(device.timestampPoolsCreated, (std::array{1U, 1U, 1U}));
}

TEST(GpuFrameTimer, UnsupportedCopyAndGraphicsOnlyFramesDoNotOpenAuxiliaryPools) {
    using namespace duct;
    MockDevice device;
    device.EnableTimestamps();
    auto created = app::GpuFrameTimer::Create(device, 1);
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    auto timer = std::move(created).Unwrap();
    tests::rendering::MockCommandList commands;
    const rhi::FrameResourceContext first{0, 1, 1}, second{0, 1, 2};
    ASSERT_TRUE(timer->BeginFrame(first, commands).IsOk());
    ASSERT_TRUE(timer->EndFrame(first, commands).IsOk());
    timer->CommitFrame(first, 1, 0);
    device.timestampTicks = {100, 120};
    ASSERT_TRUE(timer->PrepareFrame(second).IsOk());
    const auto copy = rhi::GpuQueueClass::Copy;
    auto unavailable =
        timer->BeginBatch(second, {.batchId = 0, .queue = copy, .passes = {0}}, commands);
    ASSERT_TRUE(unavailable.IsOk()) << FormatError(unavailable.GetError());
    EXPECT_FALSE(unavailable.Unwrap());
    ASSERT_TRUE(timer->EndBatch(second, commands).IsOk());
    timer->CommitBatch(second, 0, {copy, 1, device.QueueDeviceGeneration()}, 0);
    ASSERT_TRUE(timer->BeginFrame(second, commands).IsOk());
    ASSERT_TRUE(timer->EndFrame(second, commands).IsOk());
    timer->CommitFrame(second, 1, 1);
    ASSERT_TRUE(timer->PrepareFrame({0, 1, 3}).IsOk());
    const auto& frame = timer->Latest();
    EXPECT_EQ(frame.queues[rhi::QueueIndex(copy)].batchCount, 1U);
    EXPECT_FALSE(frame.queues[rhi::QueueIndex(copy)].measuredPassNs);
    EXPECT_FALSE(frame.multiQueueSpanNs);
    EXPECT_DOUBLE_EQ(frame.frameGpuNs, 20);
    EXPECT_EQ(device.timestampPoolsCreated, (std::array{1U, 0U, 0U}));
}

TEST(ApplicationRenderPathLifecycle,
     RecoverableGraphFailureAbortsBeforeSubmissionAndRunsNextFrame) {
    MockDevice device;
    auto runtime = MakeTestRenderRuntime({.recoverableGraphFailure = ErrorCode::OutOfMemory});
    auto context = MakeProductContext(device);
    auto first =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    const auto* outcome = std::get_if<duct::app::FrameNotPresented>(&first.Unwrap());
    ASSERT_NE(outcome, nullptr);
    EXPECT_EQ(outcome->reason, duct::app::FrameNotPresentedReason::RecoverableRenderPathFailure);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
    EXPECT_EQ(device.GetAbortPresentationBatchCount(), 1U);
    EXPECT_EQ(runtime.path->LifecycleState(), duct::render::FrameLifecycleState::Idle);
    // MockDevice slots are explicitly driven; an acquired then aborted RHI attempt used slot 0.
    ASSERT_TRUE(runtime.path->GraphRollbackToken());
    EXPECT_TRUE(runtime.path->GraphRollbackToken()->IsValid());
    EXPECT_TRUE(device.IsFrontierRetired(runtime.path->GraphRollbackToken()->frontier));
    device.SetFrameConfig(2, 1);
    auto second =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<duct::app::FramePresented>(second.Unwrap()));
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 1U);
}

TEST(ApplicationRenderPathLifecycle, RecoverableGraphFailureDoesNotHideCleanupFailure) {
    MockDevice device;
    auto runtime = MakeTestRenderRuntime(
        {.recoverableGraphFailure = ErrorCode::OutOfMemory, .failEarlyLifecycleAbort = true});
    auto context = MakeProductContext(device);
    auto failed =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(failed.GetError().Code(), ErrorCode::OutOfMemory);
    EXPECT_EQ(failed.GetError().Message(), "test recoverable graph failure");
    EXPECT_FALSE(failed.GetError().RelatedErrors().empty());
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
}

TEST(ApplicationRenderPathLifecycle, UnmarkedRecoverableSwapchainErrorKeepsErrorLogAndOutcome) {
    const LogSessionGuard logSession;
    const auto* logs = CaptureApplicationLogs();
    ASSERT_NE(logs, nullptr);
    MockDevice device;
    auto runtime =
        MakeTestRenderRuntime({.recoverableGraphFailure = ErrorCode::SwapchainOutOfDate});
    auto context = MakeProductContext(device);
    auto result =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto* skipped = std::get_if<duct::app::FrameNotPresented>(&result.Unwrap());
    ASSERT_NE(skipped, nullptr);
    EXPECT_EQ(skipped->reason, duct::app::FrameNotPresentedReason::RecoverableRenderPathFailure);
    const auto entry = std::ranges::find_if(logs->entries, [](const auto& item) {
        return item.category == "RenderFrameTransaction" &&
               item.message.find("test recoverable graph failure") != std::string::npos;
    });
    ASSERT_NE(entry, logs->entries.end());
    EXPECT_EQ(entry->level, duct::log::Level::Error);
}

TEST(ApplicationRenderPathLifecycle, GraphDeviceLossCannotBeReportedAsRecoverable) {
    MockDevice device;
    auto runtime = MakeTestRenderRuntime({.recoverableGraphFailure = ErrorCode::DeviceLost});
    auto context = MakeProductContext(device);
    auto failed =
        duct::app::product_render_runtime::detail::RunFrame(device, runtime.contract, context);
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(failed.GetError().Code(), ErrorCode::DeviceLost);
    EXPECT_EQ(device.GetSubmitAndPresentCount(), 0U);
}
