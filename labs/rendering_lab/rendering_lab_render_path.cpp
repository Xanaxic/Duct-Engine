#include "labs/rendering_lab/rendering_lab_render_path.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "labs/rendering_lab/screens/clear_screen.h"
#include "labs/rendering_lab/screens/grid_line_pipeline.h"
#include "labs/rendering_lab/screens/pbr_material_spheres.h"

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace duct::rendering_lab {

namespace {

constexpr log::Category kLogCategory{"RenderingLab"};

constexpr std::array<RenderingLabScreenDesc, 3> kScreens{{
    MakeClearScreenDesc(),
    MakePbrMaterialSpheresDesc(),
    MakeGridLinePipelineDesc(),
}};

} // namespace

struct RenderingLabRenderPath::Impl {
    RenderingLabScreen activeScreen = RenderingLabScreen::ClearScreen;

    [[nodiscard]] auto ActiveDesc() const
        -> Result<std::reference_wrapper<const RenderingLabScreenDesc>> {
        return FindRenderingLabScreen(activeScreen);
    }
};

auto RenderingLabScreens() noexcept -> std::span<const RenderingLabScreenDesc> {
    return kScreens;
}

auto FindRenderingLabScreen(RenderingLabScreen screen)
    -> Result<std::reference_wrapper<const RenderingLabScreenDesc>> {
    for (const auto& desc : kScreens) {
        if (desc.screen == screen) {
            return Result<std::reference_wrapper<const RenderingLabScreenDesc>>::Ok(
                std::cref(desc));
        }
    }
    return Result<std::reference_wrapper<const RenderingLabScreenDesc>>::Err(
        ErrorCode::InvalidData, "RenderingLab screen is not registered",
        duct::ErrorSubsystem::Rendering);
}

RenderingLabRenderPath::RenderingLabRenderPath() noexcept = default;
RenderingLabRenderPath::~RenderingLabRenderPath() = default;

auto RenderingLabRenderPath::Create(app::EngineContext& context, const std::string&)
    -> Result<std::unique_ptr<RenderingLabRenderPath>> {
    auto contextResult = app::ValidateRenderDeviceContext(context);
    if (contextResult.IsErr()) {
        return Result<std::unique_ptr<RenderingLabRenderPath>>::Err(
            std::move(contextResult).TakeError());
    }

    auto path = std::make_unique<RenderingLabRenderPath>();
    path->impl_ = std::make_unique<Impl>();

    auto activeResult = path->impl_->ActiveDesc();
    if (activeResult.IsErr()) {
        return Result<std::unique_ptr<RenderingLabRenderPath>>::Err(
            std::move(activeResult).TakeError());
    }
    const auto& active = activeResult.Unwrap().get();
    DUCT_LOG_INFO(kLogCategory, "Rendering Lab render path created: %.*s",
                  static_cast<int>(active.name.size()), active.name.data());
    return Result<std::unique_ptr<RenderingLabRenderPath>>::Ok(std::move(path));
}

auto RenderingLabRenderPath::Name() const noexcept -> std::string_view {
    return "rendering_lab";
}

auto RenderingLabRenderPath::Tick(app::EngineContext&) -> Result<void> {
    return Result<void>::Ok();
}

auto RenderingLabRenderPath::BuildFrameGraph(app::RenderPathFrameContext& context) -> Result<void> {
    auto activeResult = impl_->ActiveDesc();
    if (activeResult.IsErr()) {
        return Result<void>::Err(std::move(activeResult).TakeError());
    }
    const auto& active = activeResult.Unwrap().get();
    auto& builder = context.frameGraph.GetBuilder();
    if (context.engine.rhiDevice == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "RenderingLab requires an RHI device",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!context.renderFrameResource.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderingLab requires a render frame resource context",
                                 duct::ErrorSubsystem::Rendering);
    }
    const auto* primaryTarget =
        context.FindAcquiredPresentationTarget(context.engine.primaryPresentationTarget);
    if (primaryTarget == nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "RenderingLab requires the explicitly acquired primary presentation target",
            duct::ErrorSubsystem::Rendering);
    }
    const rhi::FrameResourceContext frameResource{
        .frameSlot = context.renderFrameResource->frameSlot,
        .framesInFlight = context.renderFrameResource->framesInFlight,
        .frameSerial = context.renderFrameResource->frameSerial,
    };
    auto importedTarget =
        builder.ImportPresentationTarget("rendering_lab.primary_presentation_target",
                                         primaryTarget->target, primaryTarget->info, frameResource);
    if (importedTarget.IsErr()) {
        return Result<void>::Err(std::move(importedTarget).TakeError());
    }
    const auto backbuffer = importedTarget.Unwrap();
    const auto acquiredInfo = primaryTarget->info;

    auto passResult = builder.BeginPass(
        "rendering_lab_swapchain", frame_graph::PassType::Graphics,
        [active, backbuffer, acquiredInfo](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto presentationTarget =
                ctx.ResolvePresentationTarget(backbuffer, frame_graph::FrameAccessIntent::Write);
            if (presentationTarget.IsErr()) {
                return duct::PropagateError(std::move(presentationTarget).TakeError(),
                                            "RenderingLab presentation target resolve failed");
            }

            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind =
                rhi::RenderingAttachmentTargetKind::PresentationTarget;
            renderingInfo.colorAttachment.target.presentationTarget = presentationTarget.Unwrap();
            renderingInfo.colorAttachment.format = acquiredInfo.colorFormat;
            renderingInfo.colorAttachment.clearColor = active.clearColor;
            renderingInfo.colorAttachment.loadOp = rhi::LoadOp::Clear;
            renderingInfo.colorAttachment.storeOp = rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState = rhi::ResourceState::Present;
            renderingInfo.renderWidth = acquiredInfo.width;
            renderingInfo.renderHeight = acquiredInfo.height;
            renderingInfo.transitionPolicy = rhi::RenderingTransitionPolicy::External;

            auto beginResult = ctx.commandList.BeginRendering(renderingInfo);
            if (beginResult.IsErr()) {
                return duct::PropagateError(std::move(beginResult).TakeError(),
                                            "RenderingLab begin rendering");
            }

            auto endResult = ctx.commandList.EndRendering();
            if (endResult.IsErr()) {
                return duct::PropagateError(std::move(endResult).TakeError(),
                                            "RenderingLab end rendering");
            }
            return Result<void>::Ok();
        });
    if (passResult.IsErr()) {
        return passResult;
    }

    return builder.SetColorAttachment(backbuffer, rhi::LoadOp::Clear, rhi::StoreOp::Store);
}

void RenderingLabRenderPath::OnFramebufferResized(app::EngineContext&, std::uint32_t,
                                                  std::uint32_t) {}

void RenderingLabRenderPath::Shutdown(app::RenderPathShutdownContext) {
    DUCT_LOG_INFO(kLogCategory, "Rendering Lab render path shut down");
}

auto RenderingLabRenderPath::ActiveScreen() const noexcept -> RenderingLabScreen {
    return impl_->activeScreen;
}

auto RenderingLabRenderPath::SetActiveScreen(RenderingLabScreen screen) -> Result<void> {
    auto screenResult = FindRenderingLabScreen(screen);
    if (screenResult.IsErr()) {
        return Result<void>::Err(std::move(screenResult).TakeError());
    }
    impl_->activeScreen = screen;
    return Result<void>::Ok();
}

} // namespace duct::rendering_lab
