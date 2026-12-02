#include "editor_render_path_internal.h"

#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_lighting_bake.h"
#include "editor-app/app/workbench/editor_workbench.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "editor_asset_thumbnails.h"
#include "editor_lighting_bake_trace.h"
#include "editor_product_ui_host.h"
#include "editor_thumbnail_preview.h"
#include "engine/application/application.h"
#include "engine/application/engine_context.h"
#include "engine/application/prepared_render_frame_cleanup.h"
#include "engine/application/render_frame_resource_binding.h"
#include "engine/application/rhi_frame_retirement_waiter.h"
#include "engine/core/error/assert.h"
#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/core/profiler/profiler.h"
#include "engine/platform/window.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_core/render_setup.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor {

using render_path_detail::BuildEditorCompositeOutputSet;
using render_path_detail::EditorCompositeCapabilities;
using render_path_detail::kEditorRenderOwner;
using render_path_detail::ResolvePresentationTargetInfo;

namespace {

[[nodiscard]] auto ToRhiFrameResource(app::FrameResourceContext frame) noexcept
    -> rhi::FrameResourceContext {
    return {.frameSlot = frame.frameSlot,
            .framesInFlight = frame.framesInFlight,
            .frameSerial = frame.frameSerial};
}

} // namespace

auto EditorRenderPath::Impl::BeginSceneFrameAfterLayout(app::EngineContext& engine)
    -> Result<void> {
    if (!renderFramePreparationActive || activeToken.has_value() ||
        !fallbackViewportSize.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "EditorRenderPath scene frame requires active same-frame UI layout preparation",
            duct::ErrorSubsystem::Editor);
    }
    auto targetInfo = ResolvePresentationTargetInfo(engine);
    if (targetInfo.IsErr()) {
        return Result<void>::Err(std::move(targetInfo).TakeError());
    }
    auto requestedViews = renderViews;
    if (thumbnailView)
        requestedViews.push_back(*thumbnailView);
    for (const auto& view : lightingCaptureViews)
        requestedViews.push_back(view.request);
    auto outputSet =
        BuildEditorCompositeOutputSet(scene.get(), requestedViews, targetInfo.Unwrap());
    if (outputSet.IsErr()) {
        return Result<void>::Err(std::move(outputSet).TakeError());
    }
    for (auto& output : outputSet.Unwrap().outputs)
        if (output.outputId == ThumbnailPreview::OutputId()) {
            output.kind = render::OutputKind::Offscreen;
            output.surfaceId = {};
            output.extentPolicy = render::ViewportExtentPolicy::Fixed;
        }
    setupDesc.outputSet = std::move(outputSet).Unwrap();
    auto validation = render::ValidateSetupDesc(setupDesc, EditorCompositeCapabilities());
    if (validation.IsErr()) {
        return duct::PropagateError(std::move(validation).TakeError(),
                                    "EditorRenderPath per-frame RenderSetup validation");
    }

    auto token = lifecycle->BeginFrame(render::FrameBeginDesc{
        .kind = render::FrameKind::SceneWithUiComposite,
        .ownerToken = kEditorRenderOwner,
        .outputSet = setupDesc.outputSet,
    });
    if (token.IsErr()) {
        return Result<void>::Err(std::move(token).TakeError());
    }
    activeToken = std::move(token).Unwrap();
    auto serial = activeToken->GetFrameSerial();
    if (serial.IsErr()) {
        return Result<void>::Err(std::move(serial).TakeError());
    }
    activeSerial = serial.Unwrap();
    auto snapshot = render::CreateFrameSnapshot(render::FrameKind::SceneWithUiComposite,
                                                activeSerial, setupDesc.outputSet, 0.0, 0.0);
    if (snapshot.IsErr()) {
        return duct::PropagateError(std::move(snapshot).TakeError(),
                                    "EditorRenderPath frame snapshot creation failed");
    }
    activeSnapshot = std::move(snapshot).Unwrap();
    auto pipelineBegin = scene->BeginFrame(*activeSnapshot, *activeToken);
    if (pipelineBegin.IsErr()) {
        return duct::PropagateError(std::move(pipelineBegin).TakeError(),
                                    "EditorRenderPath forward BeginFrame failed");
    }
    fallbackViewportSize.reset();
    return Result<void>::Ok();
}

void EditorRenderPath::Impl::ClearActiveFrame() noexcept {
    preparedPreviewEnvironment.reset();
    activeToken.reset();
    activeSnapshot.reset();
    activeFrameResource.reset();
    renderFramePreparationActive = false;
    fallbackViewportSize.reset();
}

auto EditorRenderPath::BuildFrameGraph(app::RenderPathFrameContext& context) -> Result<void> {
    if (impl_->uiHost == nullptr || !impl_->uiHost->HasFinalizedFrame()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorRenderPath requires a finalized UI frame token",
                                 duct::ErrorSubsystem::Editor);
    }
    const auto discardFinalizedUiFrameError = [this](Error error) -> Result<void> {
        auto discarded = impl_->uiHost->DiscardFinalizedFrame();
        if (discarded.IsErr()) {
            error = std::move(error).WithRelated(std::move(discarded).TakeError().WithContext(
                "Editor UI finalized frame discard failed"));
        }
        return Result<void>::Err(std::move(error));
    };
    const auto discardFinalizedUiFrame = [&](ErrorCode code, std::string message) -> Result<void> {
        return discardFinalizedUiFrameError(
            Error(code, std::move(message), ErrorSubsystem::Editor));
    };
    // Let the inner scene path add its two passes first:
    //   pass 1 — scene geometry  → SceneColor HDR
    //   pass 2 — tonemap         → ViewportColor LDR (finalState ShaderRead)
    std::optional<rhi::FrameResourceContext> sceneFrameResource;
    if (context.renderFrameResource.has_value()) {
        sceneFrameResource = rhi::FrameResourceContext{
            .frameSlot = context.renderFrameResource->frameSlot,
            .framesInFlight = context.renderFrameResource->framesInFlight,
            .frameSerial = context.renderFrameResource->frameSerial,
        };
    }
    render_runtime::FrameGraphContext sceneContext{
        .frameGraph = context.frameGraph,
        .frameResource = sceneFrameResource,
        .acquiredPresentationTargets = context.acquiredPresentationTargets,
        .unavailablePresentationTargets = context.unavailablePresentationTargets,
        .failedPresentationTargets = context.failedPresentationTargets,
    };
    if (!impl_->activeSnapshot.has_value()) {
        return discardFinalizedUiFrame(
            ErrorCode::InvalidData, "EditorRenderPath BuildFrameGraph requires an active snapshot");
    }
    auto sceneResult =
        impl_->scene->BuildFrameGraph(*impl_->activeSnapshot, impl_->frameContext, sceneContext);
    if (sceneResult.IsErr()) {
        return discardFinalizedUiFrameError(
            std::move(sceneResult)
                .TakeError()
                .WithContext("EditorRenderPath scene frame graph failed"));
    }
    if (auto* bake = impl_->workbench->Domain().Lighting())
        if (auto* capture = bake->Capture()) {
            if (!sceneFrameResource || !context.unsubmittedRetirementToken)
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Lighting capture requires a bound frame resource and "
                                         "pre-batch rollback token",
                                         ErrorSubsystem::Editor);
            auto appended = capture->AppendCommands(context.frameGraph, *sceneFrameResource,
                                                    *context.unsubmittedRetirementToken);
            if (appended.IsErr()) {
                auto error = std::move(appended).TakeError();
                if (error.Code() == ErrorCode::DeviceLost ||
                    context.engine.rhiDevice->IsDeviceLost())
                    return Result<void>::Err(std::move(error));
                bake->Fail(error);
                impl_->recoverableFrameFailure = std::move(error);
                return Result<void>::Ok();
            }
        }
    if (auto* bake = impl_->workbench->Domain().Lighting();
        bake && sceneFrameResource && context.unsubmittedRetirementToken) {
        auto encoding = bake->AppendEncoding(context.frameGraph, *sceneFrameResource,
                                             *context.unsubmittedRetirementToken);
        if (encoding.IsErr()) {
            auto error = std::move(encoding).TakeError();
            if (error.Code() == ErrorCode::DeviceLost || context.engine.rhiDevice->IsDeviceLost())
                return Result<void>::Err(std::move(error));
            bake->Fail(error);
            impl_->recoverableFrameFailure = std::move(error);
            return Result<void>::Ok();
        }
    }
    std::vector<frame_graph::ResourceHandle> viewportColorResources;
    impl_->preparedSceneLoading = false;
    const auto observeEnvironment = [&](const render::OutputId& id,
                                        const std::optional<render::OutputContent>& output) {
        if (!impl_->preparedPreviewEnvironment && output && !output->fallbackEnvironment.IsNull() &&
            output->fallbackEnvironment == impl_->previewEnvironment.environmentAssetId) {
            impl_->preparedPreviewEnvironment =
                PreviewEnvironmentUse{id, output->fallbackEnvironment};
        }
    };
    if (impl_->thumbnailView) {
        auto content = impl_->scene->GetOutputContent(impl_->thumbnailView->outputId);
        if (content.IsErr())
            return discardFinalizedUiFrameError(std::move(content).TakeError());
        observeEnvironment(impl_->thumbnailView->outputId, content.Unwrap());
    }
    for (const auto& view : impl_->renderViews) {
        auto content = impl_->scene->GetOutputContent(view.outputId);
        if (content.IsErr())
            return discardFinalizedUiFrameError(std::move(content).TakeError());
        const auto& output = content.Unwrap();
        observeEnvironment(view.outputId, output);
        impl_->preparedSceneLoading |=
            output && output->completeness == render::OutputCompleteness::Loading;
        const auto publishedDisplay = impl_->scene->GetPublishedDisplayColor(view.outputId);
        if (!publishedDisplay.has_value() ||
            publishedDisplay->texture.resource == frame_graph::kInvalidResourceHandle) {
            return discardFinalizedUiFrame(
                ErrorCode::InvalidData,
                "EditorRenderPath: scene viewport frame graph resource missing");
        }
        viewportColorResources.push_back(publishedDisplay->texture.resource);
    }
    auto& builder = context.frameGraph.GetBuilder();
    if (!context.renderFrameResource.has_value()) {
        return discardFinalizedUiFrame(
            ErrorCode::InvalidData,
            "EditorRenderPath requires frame resource context for UI descriptors");
    }
    const auto* primaryTarget =
        context.FindAcquiredPresentationTarget(context.engine.primaryPresentationTarget);
    const rhi::FrameResourceContext& rhiFrameResource = *sceneFrameResource;
    const std::uint32_t renderFrameSlot = rhiFrameResource.frameSlot;
    if (primaryTarget != nullptr) {
        const auto acquiredInfo = primaryTarget->info;
        auto& presentationOutput = impl_->setupDesc.outputSet.outputs.back();
        presentationOutput.format = acquiredInfo.colorFormat;
        presentationOutput.extent = {
            .width = acquiredInfo.width,
            .height = acquiredInfo.height,
        };
    }

    // The scene output can be recreated by same-frame dock geometry. Refresh the stable UI
    // texture descriptor before the backend snapshots draw data for every platform viewport.
    for (std::size_t slot = 0; slot < impl_->renderViews.size(); ++slot) {
        if (impl_->viewportTextures[slot].IsValid()) {
            const auto persistentOutput =
                impl_->scene->GetPersistentOutput(impl_->renderViews[slot].outputId);
            if (!persistentOutput.has_value() || !persistentOutput->texture.IsValid()) {
                return discardFinalizedUiFrame(
                    ErrorCode::InvalidData,
                    "EditorRenderPath: persistent viewport texture missing");
            }
            auto updateResult = impl_->uiHost->UpdateTextureForCurrentFrame(
                impl_->viewportTextures[slot], persistentOutput->texture, impl_->viewportSampler,
                renderFrameSlot);
            if (updateResult.IsErr()) {
                return discardFinalizedUiFrameError(
                    std::move(updateResult)
                        .TakeError()
                        .WithContext("Editor viewport texture update failed"));
            }
        }
    }

    DUCT_TRY_ASSIGN(auto thumbnailAtlas,
                    impl_->thumbnails.BuildFrameGraph(builder, rhiFrameResource));
    viewportColorResources.push_back(thumbnailAtlas);
    if (impl_->uiHost->IsMultiViewportRequired()) {
        auto built = impl_->uiHost->BuildMultiViewportFrameGraph(
            context.frameGraph, context.acquiredPresentationTargets, rhiFrameResource,
            impl_->activeSerial, rhi::ClearColor{0.0F, 0.0F, 0.0F, 1.0F}, viewportColorResources);
        if (built.IsErr()) {
            return duct::PropagateError(std::move(built).TakeError(),
                                        "Editor multi-viewport UI frame graph failed");
        }
        return Result<void>::Ok();
    }

    if (primaryTarget == nullptr) {
        return discardFinalizedUiFrame(
            ErrorCode::InvalidState,
            "EditorRenderPath requires the explicitly acquired primary presentation target");
    }
    const auto acquiredInfo = primaryTarget->info;

    auto importedTarget = builder.ImportPresentationTarget("editor.primary_presentation_target",
                                                           primaryTarget->target,
                                                           primaryTarget->info, rhiFrameResource);
    if (importedTarget.IsErr()) {
        return discardFinalizedUiFrameError(std::move(importedTarget).TakeError());
    }
    const auto backbuffer = importedTarget.Unwrap();
    // Add pass 3 — clear the swapchain and record ImGui draw data into it.
    // frameSlot is queried inside the execute callback because that is the
    // correct time (the callback runs in the same frame as the BeginFrame that
    // advanced the slot, but after the graph has been built).
    auto passResult = builder.BeginPass(
        "editor_swapchain", frame_graph::PassType::Graphics,
        [this, renderFrameSlot, backbuffer,
         acquiredInfo](frame_graph::ExecuteContext& ctx) -> Result<void> {
            const auto discardFinalizedUiFrameError = [this](Error error) -> Result<void> {
                auto discarded = impl_->uiHost->DiscardFinalizedFrame();
                if (discarded.IsErr()) {
                    error =
                        std::move(error).WithRelated(std::move(discarded).TakeError().WithContext(
                            "Editor UI finalized frame discard failed"));
                }
                return Result<void>::Err(std::move(error));
            };
            auto presentationTarget =
                ctx.ResolvePresentationTarget(backbuffer, frame_graph::FrameAccessIntent::Write);
            if (presentationTarget.IsErr()) {
                return discardFinalizedUiFrameError(
                    std::move(presentationTarget)
                        .TakeError()
                        .WithContext("Editor presentation target resolve failed"));
            }

            // Build a swapchain RenderingInfo: clear to black, finalState Present.
            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind =
                rhi::RenderingAttachmentTargetKind::PresentationTarget;
            renderingInfo.colorAttachment.target.presentationTarget = presentationTarget.Unwrap();
            renderingInfo.colorAttachment.format = acquiredInfo.colorFormat;
            renderingInfo.colorAttachment.clearColor = {0.0F, 0.0F, 0.0F, 1.0F};
            renderingInfo.colorAttachment.loadOp = rhi::LoadOp::Clear;
            renderingInfo.colorAttachment.storeOp = rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState = rhi::ResourceState::Present;
            renderingInfo.renderWidth = acquiredInfo.width;
            renderingInfo.renderHeight = acquiredInfo.height;
            renderingInfo.transitionPolicy = rhi::RenderingTransitionPolicy::External;

            auto beginResult = ctx.commandList.BeginRendering(renderingInfo);
            if (beginResult.IsErr()) {
                return discardFinalizedUiFrameError(
                    std::move(beginResult)
                        .TakeError()
                        .WithContext("Editor swapchain BeginRendering failed"));
            }

            auto renderResult = impl_->uiHost->RenderFinalizedFrame(
                ctx.commandList, renderFrameSlot, impl_->activeSerial);
            if (renderResult.IsErr()) {
                // Close the rendering scope before propagating the error.
                (void)ctx.commandList.EndRendering();
                return renderResult;
            }

            return ctx.commandList.EndRendering();
        },
        {.owner = profiler::Owner::Editor});
    if (passResult.IsErr()) {
        return discardFinalizedUiFrameError(std::move(passResult).TakeError());
    }

    for (const auto resource : viewportColorResources) {
        auto viewportRead = builder.Read(resource, rhi::ResourceState::ShaderRead,
                                         frame_graph::FrameAccessStage::FragmentShader,
                                         frame_graph::FrameQueueIntent::Graphics);
        if (viewportRead.IsErr()) {
            return discardFinalizedUiFrameError(std::move(viewportRead).TakeError());
        }
    }
    auto attachment =
        builder.SetColorAttachment(backbuffer, rhi::LoadOp::Clear, rhi::StoreOp::Store);
    if (attachment.IsErr()) {
        return discardFinalizedUiFrameError(std::move(attachment).TakeError());
    }
    return Result<void>::Ok();
}

auto EditorRenderPath::BeginFrame(app::EngineContext& engine) -> Result<void> {
    if (!impl_->lifecycle.has_value()) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "EditorRenderPath lifecycle is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (impl_->activeToken.has_value() || impl_->renderFramePreparationActive) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorRenderPath already has an active lifecycle frame",
                                 duct::ErrorSubsystem::Editor);
    }
    auto transitions = impl_->PrepareUiTransitionsBeforeRenderFrame(engine);
    if (transitions.IsErr()) {
        return transitions;
    }
    impl_->retirementWaiter.SetDevice(engine.rhiDevice);
    impl_->activeFrameResource.reset();
    impl_->activeSnapshot.reset();
    impl_->frameContext = render::FrameContext{};

    auto targetInfo = ResolvePresentationTargetInfo(engine);
    if (targetInfo.IsErr()) {
        return Result<void>::Err(std::move(targetInfo).TakeError());
    }
    const auto resolvedTarget = targetInfo.Unwrap();
    impl_->fallbackViewportSize = ViewportSize{
        .width = resolvedTarget.width,
        .height = resolvedTarget.height,
    };
    impl_->renderFramePreparationActive = true;
    return Result<void>::Ok();
}

auto EditorRenderPath::BindFrameResourceContext(app::FrameResourceContext context) -> Result<void> {
    const auto validation = app::ValidateFrameResourceBinding(app::FrameResourceBindingDesc{
        .ownerName = "EditorRenderPath",
        .activeToken = impl_->activeToken.has_value() ? &*impl_->activeToken : nullptr,
        .expectedFramesInFlight = impl_->setupDesc.framesInFlight.maxFramesInFlight,
        .context = context,
    });
    if (validation.IsErr()) {
        return validation;
    }
    impl_->activeFrameResource = context;
    return Result<void>::Ok();
}

auto EditorRenderPath::AcquireFrameOutputs(app::EngineContext&) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorRenderPath AcquireOutputs without active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    return impl_->lifecycle->AcquireOutputs(*impl_->activeToken);
}

auto EditorRenderPath::BeginFrameGraphBuild(app::EngineContext&) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorRenderPath BeginGraphBuild without active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    return impl_->lifecycle->BeginGraphBuild(*impl_->activeToken);
}

void EditorRenderPath::AnnotateFrameFailure(Error& error, app::FrameFailureKind kind) {
    if (!impl_->workbench)
        return;
    auto& viewport = impl_->workbench->Domain().Viewport();
    const auto& diagnostic = viewport.PreviewDiagnostic();
    const bool terminal = kind != app::FrameFailureKind::SubmissionRejected;
    if (terminal && diagnostic.previewEnvironmentInvalidated)
        return;
    const auto& use = impl_->preparedPreviewEnvironment ? impl_->preparedPreviewEnvironment
                                                        : diagnostic.lastSubmittedEnvironment;
    if (!terminal && !impl_->preparedPreviewEnvironment)
        return;
    const char* cause = kind == app::FrameFailureKind::DeviceRemoved ? "DeviceRemoved"
                        : kind == app::FrameFailureKind::SubmissionUntrackable
                            ? "SubmittedUntrackable"
                            : "SubmissionRejected";
    error = std::move(error).WithContext(
        std::string("Preview environment submission/tracking cause=") + cause +
        " device=" + std::to_string(impl_->deviceGeneration) +
        " output=" + (use ? use->output.value : "<none>") + " asset=" +
        core::FormatGuid(use ? use->asset : impl_->previewEnvironment.environmentAssetId));
    if (terminal)
        viewport.RecordPreviewDeviceLost(FormatError(error));
}

auto EditorRenderPath::AbortFrame(render::FrameAbortReason reason) -> Result<void> {
    impl_->preparedPreviewEnvironment.reset();
    Result<void> bakeCleanup = Result<void>::Ok();
    if (impl_->workbench)
        if (auto* bake = impl_->workbench->Domain().Lighting()) {
            bakeCleanup = bake->FinishFrame({}, std::nullopt);
            impl_->lightingPreview.reset();
            impl_->irradiancePreview.reset();
        }
    impl_->thumbnails.AbortFrame();
    impl_->uiFrameErrorBannerDrawnThisFrame = false;
    if (!impl_->activeToken.has_value()) {
        impl_->renderFramePreparationActive = false;
        impl_->fallbackViewportSize.reset();
        return bakeCleanup;
    }
    Result<void> discard = Result<void>::Ok();
    if (impl_->uiHost != nullptr && impl_->uiHost->HasFinalizedFrame()) {
        discard = impl_->uiHost->DiscardFinalizedFrame();
    }
    const auto serial = impl_->activeSerial;
    auto abort = impl_->lifecycle->Abort(*impl_->activeToken, reason);
    auto pipelineEnd = impl_->scene->EndFrame(serial, false);
    impl_->ClearActiveFrame();
    if (abort.IsErr()) {
        auto error = std::move(abort).TakeError();
        if (bakeCleanup.IsErr())
            error = std::move(error).WithRelated(std::move(bakeCleanup).TakeError());
        if (discard.IsErr()) {
            error = std::move(error).WithRelated(std::move(discard).TakeError());
        }
        if (pipelineEnd.IsErr()) {
            error = std::move(error).WithRelated(
                std::move(pipelineEnd)
                    .TakeError()
                    .WithContext("Editor scene runtime EndFrame failed "
                                 "after lifecycle abort failure"));
        }
        auto terminal = impl_->lifecycle->NotifyDeviceLost(
            "Editor render frame abort failed; the aborted frame cannot be safely reused");
        if (terminal.IsErr()) {
            error = std::move(error).WithRelated(std::move(terminal).TakeError().WithContext(
                "Editor terminal lifecycle transition after frame abort failure"));
        }
        return Result<void>::Err(std::move(error));
    }
    std::vector<Error> cleanupFailures;
    for (auto* result : {&bakeCleanup, &discard, &pipelineEnd}) {
        if (result->IsErr())
            cleanupFailures.push_back(std::move(*result).TakeError());
    }
    return app::detail::CompletePreparedFrameAbort(*impl_->lifecycle, serial,
                                                   std::move(cleanupFailures), "EditorRenderPath");
}

auto EditorRenderPath::AbortPreparedFrame(render::FrameAbortReason reason) -> Result<void> {
    impl_->preparedPreviewEnvironment.reset();
    Result<void> bakeCleanup = Result<void>::Ok();
    if (impl_->workbench)
        if (auto* bake = impl_->workbench->Domain().Lighting()) {
            bakeCleanup = bake->FinishFrame({}, std::nullopt);
            impl_->lightingPreview.reset();
            impl_->irradiancePreview.reset();
        }
    (void)reason;
    impl_->uiFrameErrorBannerDrawnThisFrame = false;
    if (!impl_->activeToken.has_value()) {
        impl_->renderFramePreparationActive = false;
        impl_->fallbackViewportSize.reset();
        return bakeCleanup;
    }
    std::vector<Error> cleanupFailures;
    if (bakeCleanup.IsErr())
        cleanupFailures.push_back(std::move(bakeCleanup).TakeError());
    if (impl_->uiHost != nullptr && impl_->uiHost->HasFinalizedFrame()) {
        auto discard = impl_->uiHost->DiscardFinalizedFrame();
        if (discard.IsErr()) {
            cleanupFailures.push_back(std::move(discard).TakeError().WithContext(
                "Editor UI finalized frame discard failed"));
        }
    }
    auto pipelineEnd = impl_->scene->EndFrame(impl_->activeSerial, false);
    if (pipelineEnd.IsErr()) {
        cleanupFailures.push_back(std::move(pipelineEnd)
                                      .TakeError()
                                      .WithContext("Editor scene runtime EndFrame(false) failed"));
    }
    auto cleanup = app::detail::CompletePreparedFrameAbort(
        *impl_->lifecycle, impl_->activeSerial, std::move(cleanupFailures), "EditorRenderPath");
    impl_->ClearActiveFrame();
    return cleanup;
}

auto EditorRenderPath::NotifySubmittedFrameDeviceLost(std::string_view message) -> Result<void> {
    if (impl_->workbench)
        if (auto* bake = impl_->workbench->Domain().Lighting())
            bake->NotifyUntrackableSubmission();
    impl_->uiFrameErrorBannerDrawnThisFrame = false;
    if (impl_->workbench) {
        impl_->workbench->RecordPreviewDeviceLost(message);
    }
    impl_->preparedPreviewEnvironment.reset();
    if (impl_->scene) {
        impl_->scene->InvalidateFrameInputs();
    }
    if (!impl_->activeToken.has_value()) {
        impl_->renderFramePreparationActive = false;
        impl_->fallbackViewportSize.reset();
        return Result<void>::Ok();
    }
    Result<void> discard = Result<void>::Ok();
    if (impl_->uiHost != nullptr && impl_->uiHost->HasFinalizedFrame()) {
        discard = impl_->uiHost->DiscardFinalizedFrame();
    }
    auto notify = impl_->lifecycle->NotifyDeviceLost(std::string(message));
    impl_->ClearActiveFrame();
    if (discard.IsErr() && notify.IsErr())
        return Result<void>::Err(
            std::move(discard).TakeError().WithRelated(std::move(notify).TakeError()));
    if (discard.IsErr())
        return discard;
    return notify;
}

auto EditorRenderPath::PrepareFrameSubmission() -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorRenderPath PrepareSubmission without active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (auto* bake = impl_->workbench->Domain().Lighting();
        bake && !bake->CanSubmitPreview(impl_->lightingPreview))
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Lighting preview changed before submission",
                                 ErrorSubsystem::Editor);
    return impl_->lifecycle->PrepareSubmission(*impl_->activeToken);
}

auto EditorRenderPath::ConfirmFrameGpuSubmission() -> Result<void> {
    DUCT_TRY(impl_->lifecycle->ConfirmGpuSubmission(impl_->activeSerial));
    impl_->thumbnails.ConfirmSubmission();
    return Result<void>::Ok();
}

auto EditorRenderPath::PresentFrame() -> Result<void> {
    auto present = impl_->lifecycle->Present();
    if (present.IsOk() && impl_->uiHost != nullptr) {
        const auto& extent = impl_->setupDesc.outputSet.outputs.back().extent;
        impl_->uiHost->NotifyPresentSucceeded(extent.width, extent.height);
        if (impl_->uiFrameErrorBannerDrawnThisFrame) {
            impl_->pendingUiFrameErrorBanner.reset();
        }
        impl_->uiFrameErrorBannerDrawnThisFrame = false;
    }
    return present;
}

auto EditorRenderPath::RetireFrame() -> Result<void> {
    if (!impl_->activeFrameResource.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorRenderPath RetireRenderFrame requires a bound RHI frame resource context",
            duct::ErrorSubsystem::Editor);
    }
    const auto frameResource = *impl_->activeFrameResource;
    // Submission tracking has delivered the GPU token before EndFrame retires view resources.
    auto pipelineEnd = impl_->scene->EndFrame(impl_->activeSerial, true);
    if (pipelineEnd.IsOk())
        impl_->sceneLoading = impl_->preparedSceneLoading;
    auto retire = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    auto submittedEnvironment = std::move(impl_->preparedPreviewEnvironment);
    impl_->ClearActiveFrame();
    impl_->uiFrameErrorBannerDrawnThisFrame = false;
    auto track = impl_->retirementWaiter.TrackSubmittedFrame(impl_->activeSerial, frameResource);
    if (pipelineEnd.IsErr()) {
        auto error = std::move(pipelineEnd).TakeError();
        if (retire.IsErr())
            error = std::move(error).WithRelated(std::move(retire).TakeError());
        if (track.IsErr())
            error = std::move(error).WithRelated(std::move(track).TakeError());
        return Result<void>::Err(std::move(error));
    }
    if (retire.IsErr()) {
        if (track.IsErr()) {
            return Result<void>::Err(
                std::move(retire).TakeError().WithRelated(std::move(track).TakeError()));
        }
        return retire;
    }
    if (track.IsOk() && submittedEnvironment &&
        submittedEnvironment->deviceGeneration == impl_->deviceGeneration)
        impl_->workbench->Domain().Viewport().RecordSubmittedPreviewEnvironment(
            *submittedEnvironment);
    return track;
}

auto EditorRenderPath::CurrentFrameSlot() const -> Result<std::uint32_t> {
    if (!impl_->activeToken.has_value()) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidState,
                                          "EditorRenderPath frame slot without active frame",
                                          duct::ErrorSubsystem::Editor);
    }
    if (!impl_->activeFrameResource.has_value()) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData,
            "EditorRenderPath frame slot requested before RHI frame resource binding",
            duct::ErrorSubsystem::Editor);
    }
    return Result<std::uint32_t>::Ok(impl_->activeFrameResource->frameSlot);
}

auto EditorRenderPath::PhysicalizeFrameGraph(frame_graph::Graph& graph,
                                             app::FrameResourceContext frameResource,
                                             rhi::GpuRetirementToken rollbackToken)
    -> Result<frame_graph::Physicalization> {
    return impl_->scene->PhysicalizeFrameGraph(graph, ToRhiFrameResource(frameResource),
                                               rollbackToken);
}

auto EditorRenderPath::SubmitPhysicalizedFrame(app::FrameResourceContext frameResource,
                                               rhi::GpuRetirementToken token) -> Result<void> {
    auto submitted =
        impl_->scene->SubmitPhysicalizedFrame(ToRhiFrameResource(frameResource), token);
    if (submitted.IsErr()) {
        if (auto* bake = impl_->workbench->Domain().Lighting())
            bake->NotifyUntrackableSubmission();
        return submitted;
    }
    impl_->lightingTrace.SubmitFrame(frameResource.frameSerial);
    if (auto* bake = impl_->workbench->Domain().Lighting())
        DUCT_TRY(bake->FinishFrame(ToRhiFrameResource(frameResource), token,
                                   std::exchange(impl_->lightingPreview, {})));
    impl_->irradiancePreview.reset();
    if (impl_->preparedPreviewEnvironment && token.IsValid() &&
        token.frontier.deviceGeneration == impl_->deviceGeneration) {
        impl_->preparedPreviewEnvironment->deviceGeneration = token.frontier.deviceGeneration;
    }
    return Result<void>::Ok();
}

auto EditorRenderPath::AbortPhysicalizedFrame(app::FrameResourceContext frameResource,
                                              rhi::GpuRetirementToken token) -> Result<void> {
    return impl_->scene->AbortPhysicalizedFrame(ToRhiFrameResource(frameResource), token);
}

} // namespace duct::editor
