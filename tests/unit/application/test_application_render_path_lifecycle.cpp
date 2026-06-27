#include "engine/application/app_scene_render_path_adapter.h"
#include "engine/application/render_path.h"
#include "engine/core/error/error_code.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace {

using duct::ErrorCode;
using duct::Result;
using duct::app::EngineContext;
using duct::app::IRenderFrameLifecyclePath;
using duct::app::RenderFrameResourceContext;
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

class TestLifecyclePath final : public IRenderFrameLifecyclePath {
  public:
    TestLifecyclePath() {
        auto created = RenderFrameLifecycle::Create(RenderFrameLifecycleDesc{
            .framesInFlight = FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
            .backPressurePolicy = FrameBackPressurePolicy::RejectWhenUnsafe,
            .ownerThreadPolicy = OwnerThreadAccessPolicy::SingleOwnerThread,
            .ownerToken = kOwner,
        });
        lifecycle_ = std::move(created).Unwrap();
    }

    auto BeginRenderFrame(EngineContext&) -> Result<void> override {
        auto token = lifecycle_->BeginFrame(RenderFrameBeginDesc{
            .kind = RenderFrameKind::Scene,
            .ownerToken = kOwner,
            .outputSet = MakeOutputSet(),
        });
        if (token.IsErr()) {
            return Result<void>::Err(token.GetError(), std::string(token.GetMessage()));
        }
        activeToken_ = std::move(token).Unwrap();
        auto serial = activeToken_->GetFrameSerial();
        if (serial.IsErr()) {
            return Result<void>::Err(serial.GetError(), std::string(serial.GetMessage()));
        }
        activeSerial_ = serial.Unwrap();
        return Result<void>::Ok();
    }

    auto BindFrameResourceContext(RenderFrameResourceContext context) -> Result<void> override {
        if (!activeToken_.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidData, "missing active token");
        }
        if (context.framesInFlight == 0) {
            return Result<void>::Err(ErrorCode::InvalidData, "invalid frames in flight");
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
        auto fence = lifecycle_->MarkGpuFenceRetired(activeSerial_);
        if (aborted.IsErr()) {
            return aborted;
        }
        if (retired.IsErr()) {
            return retired;
        }
        return fence;
    }

    auto SubmitRenderFrame() -> Result<void> override { return lifecycle_->Submit(*activeToken_); }

    auto PresentRenderFrame() -> Result<void> override { return lifecycle_->Present(); }

    auto RetireRenderFrame() -> Result<void> override {
        auto retired = lifecycle_->RetireFrame(activeSerial_);
        auto fence = lifecycle_->MarkGpuFenceRetired(activeSerial_);
        activeToken_.reset();
        activeFrameResource_.reset();
        if (retired.IsErr()) {
            return retired;
        }
        return fence;
    }

    auto CurrentRenderFrameSlot() const -> Result<std::uint32_t> override {
        if (!activeToken_.has_value()) {
            return Result<std::uint32_t>::Err(ErrorCode::InvalidData, "missing active token");
        }
        if (!activeFrameResource_.has_value()) {
            return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                              "missing frame resource binding");
        }
        return Result<std::uint32_t>::Ok(activeFrameResource_->frameSlot);
    }

  private:
    std::optional<RenderFrameLifecycle> lifecycle_;
    std::optional<FrameToken> activeToken_;
    std::optional<RenderFrameResourceContext> activeFrameResource_;
    RenderFrameSerial activeSerial_{};
};

} // namespace

TEST(ApplicationRenderPathLifecycle, SceneProductSetupFailsWithoutRhiInsteadOfFallbackClear) {
    EngineContext context{};
    auto result = duct::app::ValidateSceneProductRenderSetup(context);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
}

TEST(ApplicationRenderPathLifecycle, AbortAfterGraphBuildFailureRetiresTokenAndSlot) {
    TestLifecyclePath path;
    EngineContext context{};

    ASSERT_TRUE(path.BeginRenderFrame(context).IsOk());
    ASSERT_TRUE(path.BindFrameResourceContext(RenderFrameResourceContext{
                    .frameSlot = 0,
                    .framesInFlight = 2,
                    .frameSerial = 1,
                }).IsOk());
    ASSERT_TRUE(path.AcquireFrameOutputs(context).IsOk());
    ASSERT_TRUE(path.BeginFrameGraphBuild(context).IsOk());
    ASSERT_TRUE(path.CurrentRenderFrameSlot().IsOk());
    ASSERT_TRUE(path.AbortRenderFrame(RenderFrameAbortReason::ValidationFailed).IsOk());
    EXPECT_TRUE(path.CurrentRenderFrameSlot().IsErr());

    ASSERT_TRUE(path.BeginRenderFrame(context).IsOk())
        << "Abort must retire the migration lifecycle frame slot before the next frame";
    ASSERT_TRUE(path.BindFrameResourceContext(RenderFrameResourceContext{
                    .frameSlot = 1,
                    .framesInFlight = 2,
                    .frameSerial = 2,
                }).IsOk());
    ASSERT_TRUE(path.AcquireFrameOutputs(context).IsOk());
    ASSERT_TRUE(path.BeginFrameGraphBuild(context).IsOk());
    ASSERT_TRUE(path.AbortRenderFrame(RenderFrameAbortReason::ValidationFailed).IsOk());
}

TEST(ApplicationRenderPathLifecycle, FrameSlotComesFromBoundRhiFrameContext) {
    TestLifecyclePath path;
    EngineContext context{};

    ASSERT_TRUE(path.BeginRenderFrame(context).IsOk());
    EXPECT_TRUE(path.CurrentRenderFrameSlot().IsErr());
    ASSERT_TRUE(path.BindFrameResourceContext(RenderFrameResourceContext{
                    .frameSlot = 7,
                    .framesInFlight = 3,
                    .frameSerial = 99,
                }).IsOk());
    auto slot = path.CurrentRenderFrameSlot();
    ASSERT_TRUE(slot.IsOk()) << slot.GetMessage();
    EXPECT_EQ(slot.Unwrap(), 7U);
    ASSERT_TRUE(path.AbortRenderFrame(RenderFrameAbortReason::ValidationFailed).IsOk());
    EXPECT_TRUE(path.CurrentRenderFrameSlot().IsErr());
}
