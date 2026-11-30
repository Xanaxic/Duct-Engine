#include "real_model_fixture.h"

namespace duct::tests::rendering::real_model_fixture {

constexpr duct::render::OwnerThreadToken kForwardGoldenRenderOwner{1};

struct ForwardGoldenRuntimeFrame {
    duct::render::FrameLifecycle* lifecycle = nullptr;
    duct::render::FrameToken token;
    duct::render::FrameSerial serial;
    duct::render::FrameSnapshot snapshot;
    duct::render::FrameContext frameContext;
};

[[nodiscard]] auto MakeForwardGoldenOutputSet(
    duct::render::Extent2D extent = {kRealModelCaptureWidth, kRealModelCaptureHeight})
    -> duct::render::OutputSetDesc {
    duct::render::OutputSetDesc outputSet;
    outputSet.outputs.push_back(duct::render::OutputDesc{
        .outputId = duct::render::OutputId{"forward_golden.viewport"},
        .surfaceId = duct::render::SurfaceId{"forward_golden.surface"},
        .kind = duct::render::OutputKind::ViewportTexture,
        .format = duct::rhi::Format::B8G8R8A8_UNorm,
        .extent = duct::render::Extent2D{.width = extent.width, .height = extent.height},
        .extentPolicy = duct::render::ViewportExtentPolicy::SameFrameLayoutResolved,
    });
    auto second = outputSet.outputs.front();
    second.outputId = {"forward_golden.side"};
    second.extent.width = extent.width / 2;
    outputSet.outputs.push_back(std::move(second));
    return outputSet;
}

[[nodiscard]] auto BeginForwardGoldenRuntimeFrame(
    duct::render::FrameLifecycle& lifecycle,
    duct::render::Extent2D extent = {kRealModelCaptureWidth, kRealModelCaptureHeight},
    std::span<const duct::render_runtime::CubeCaptureView> captureViews = {})
    -> duct::Result<ForwardGoldenRuntimeFrame> {
    auto outputSet = MakeForwardGoldenOutputSet(extent);
    for (const auto& view : captureViews)
        outputSet.outputs.push_back(view.output);
    auto tokenResult = lifecycle.BeginFrame(duct::render::FrameBeginDesc{
        .kind = duct::render::FrameKind::Scene,
        .ownerToken = kForwardGoldenRenderOwner,
        .outputSet = outputSet,
    });
    if (tokenResult.IsErr()) {
        return duct::Result<ForwardGoldenRuntimeFrame>::Err(std::move(tokenResult).TakeError());
    }
    auto token = std::move(tokenResult).Unwrap();
    auto serialResult = token.GetFrameSerial();
    if (serialResult.IsErr()) {
        return duct::Result<ForwardGoldenRuntimeFrame>::Err(std::move(serialResult).TakeError());
    }
    return duct::render::CreateFrameSnapshot(duct::render::FrameKind::Scene, serialResult.Unwrap(),
                                             outputSet, 0.0, 0.0)
        .Map([&](auto snapshot) {
            return ForwardGoldenRuntimeFrame{
                .lifecycle = &lifecycle,
                .token = std::move(token),
                .serial = serialResult.Unwrap(),
                .snapshot = std::move(snapshot),
                .frameContext = duct::render::FrameContext{},
            };
        });
}

[[nodiscard]] auto BeginForwardGoldenFrameGraph(ForwardGoldenRuntimeFrame& frame)
    -> duct::Result<void> {
    auto acquire = frame.lifecycle->AcquireOutputs(frame.token);
    if (acquire.IsErr()) {
        return duct::Result<void>::Err(std::move(acquire).TakeError());
    }
    auto graphBegin = frame.lifecycle->BeginGraphBuild(frame.token);
    if (graphBegin.IsErr()) {
        return duct::Result<void>::Err(std::move(graphBegin).TakeError());
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto PrepareForwardGoldenRuntimeFrame(ForwardGoldenRuntimeFrame& frame)
    -> duct::Result<void> {
    auto prepare = frame.lifecycle->PrepareSubmission(frame.token);
    if (prepare.IsErr()) {
        return duct::Result<void>::Err(std::move(prepare).TakeError());
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto ConfirmForwardGoldenRuntimeFrame(ForwardGoldenRuntimeFrame& frame)
    -> duct::Result<void> {
    auto confirm = frame.lifecycle->ConfirmGpuSubmission(frame.serial);
    if (confirm.IsErr()) {
        return duct::Result<void>::Err(std::move(confirm).TakeError());
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto PresentAndRetireForwardGoldenFrame(ForwardGoldenRuntimeFrame& frame)
    -> duct::Result<void> {
    auto present = frame.lifecycle->Present();
    if (present.IsErr()) {
        return duct::Result<void>::Err(std::move(present).TakeError());
    }
    auto retire = frame.lifecycle->RetireFrame(frame.serial);
    if (retire.IsErr()) {
        return duct::Result<void>::Err(std::move(retire).TakeError());
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto MarkForwardGoldenFrameGpuRetired(ForwardGoldenRuntimeFrame& frame)
    -> duct::Result<void> {
    auto retired = frame.lifecycle->MarkGpuFenceRetired(frame.serial);
    if (retired.IsErr()) {
        return duct::Result<void>::Err(std::move(retired).TakeError());
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto CountForwardVisibleRenderableEntities(duct::ecs::World& world) -> std::uint32_t {
    std::uint32_t visibleCount = 0;
    world.ForEachEntityWith<duct::scene::MeshRenderer>(
        [&](duct::ecs::EntityHandle, const duct::scene::MeshRenderer& meshRenderer) {
            if (meshRenderer.visible) {
                ++visibleCount;
            }
        });
    return visibleCount;
}

auto FindForwardPass(const duct::frame_graph::CompilePlan& plan, std::string_view name)
    -> const duct::frame_graph::PassRecord* {
    for (const auto& pass : plan.passes) {
        if (pass.name == name) {
            return &pass;
        }
    }
    return nullptr;
}

[[nodiscard]] auto
AppendForwardGoldenPresentationPass(duct::frame_graph::Graph& graph,
                                    const duct::rhi::PresentationBatchActive& active)
    -> duct::Result<void> {
    if (active.acquired.size() != 1U) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidState,
            "forward golden presentation pass requires exactly one acquired target",
            duct::ErrorSubsystem::Rendering);
    }
    const auto acquired = active.acquired.front();
    auto presentationResource = graph.GetBuilder().ImportPresentationTarget(
        "forward_golden.primary_presentation_target", acquired.target, acquired.info, active.frame);
    if (presentationResource.IsErr()) {
        return duct::Result<void>::Err(std::move(presentationResource).TakeError());
    }
    const auto backbuffer = presentationResource.Unwrap();

    auto presentationPass = graph.GetBuilder().BeginPass(
        "forward_golden.presentation", duct::frame_graph::PassType::Graphics,
        [backbuffer, acquiredInfo = acquired.info](
            duct::frame_graph::ExecuteContext& context) -> duct::Result<void> {
            auto target = context.ResolvePresentationTarget(
                backbuffer, duct::frame_graph::FrameAccessIntent::Write);
            if (target.IsErr()) {
                return duct::PropagateError(std::move(target).TakeError(),
                                            "ResolvePresentationTarget");
            }

            duct::rhi::RenderingInfo renderingInfo{};
            renderingInfo.colorAttachment.target.kind =
                duct::rhi::RenderingAttachmentTargetKind::PresentationTarget;
            renderingInfo.colorAttachment.target.presentationTarget = target.Unwrap();
            renderingInfo.colorAttachment.format = acquiredInfo.colorFormat;
            renderingInfo.colorAttachment.clearColor = {0.0F, 0.0F, 0.0F, 1.0F};
            renderingInfo.colorAttachment.loadOp = duct::rhi::LoadOp::Clear;
            renderingInfo.colorAttachment.storeOp = duct::rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState = duct::rhi::ResourceState::Present;
            renderingInfo.renderWidth = acquiredInfo.width;
            renderingInfo.renderHeight = acquiredInfo.height;
            renderingInfo.transitionPolicy = duct::rhi::RenderingTransitionPolicy::External;

            auto begin = context.commandList.BeginRendering(renderingInfo);
            if (begin.IsErr()) {
                return begin;
            }
            return context.commandList.EndRendering();
        });
    if (presentationPass.IsErr()) {
        return duct::Result<void>::Err(std::move(presentationPass).TakeError());
    }
    return graph.GetBuilder().SetColorAttachment(backbuffer, duct::rhi::LoadOp::Clear,
                                                 duct::rhi::StoreOp::Store);
}

[[nodiscard]] auto ValidateForwardGoldenCompilePlan(const duct::frame_graph::CompilePlan& plan)
    -> duct::Result<void> {
    for (const std::string_view outputId : {"forward_golden.viewport", "forward_golden.side"}) {
        const auto* sceneColor = FindForwardPass(plan, "scene_color/" + std::string(outputId));
        if (sceneColor == nullptr) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "forward golden compile plan missing scene_color pass",
                                           duct::ErrorSubsystem::Rendering);
        }
        const auto* tonemap = FindForwardPass(plan, "tonemap/" + std::string(outputId));
        if (tonemap == nullptr) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "forward golden compile plan missing tonemap pass",
                                           duct::ErrorSubsystem::Rendering);
        }
        if (FindForwardPass(plan, "forward_golden.presentation") == nullptr) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "forward golden compile plan missing primary-target presentation pass",
                duct::ErrorSubsystem::Rendering);
        }
        const auto sceneColorAttachments = duct::frame_graph::GetColorAttachments(*sceneColor);
        const auto sceneDepthAttachments = duct::frame_graph::GetDepthAttachments(*sceneColor);
        if (sceneColorAttachments.empty() || sceneDepthAttachments.empty()) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "forward golden scene_color pass must declare color and depth attachments",
                duct::ErrorSubsystem::Rendering);
        }
        const auto sceneColorResource = sceneColorAttachments[0].resource;
        bool tonemapReadsSceneColor = false;
        for (const auto& read : duct::frame_graph::GetReads(*tonemap)) {
            tonemapReadsSceneColor =
                tonemapReadsSceneColor || (read.resource == sceneColorResource &&
                                           read.state == duct::rhi::ResourceState::ShaderRead);
        }
        if (!tonemapReadsSceneColor) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "forward golden tonemap pass must read SceneColor as ShaderRead",
                duct::ErrorSubsystem::Rendering);
        }
    }
    return duct::Result<void>::Ok();
}

[[maybe_unused]] auto RenderForwardRealModelGoldenFrames(
    duct::platform::Platform& platform, duct::platform::Window& window, duct::rhi::Device& device,
    duct::rhi::PresentationTargetHandle primaryTarget, duct::gpu_runtime::Runtime& gpuRuntime,
    duct::io::VFS& vfs, duct::resource::AssetRegistry& assetRegistry,
    duct::resource::Registry& registry, duct::ecs::World& world,
    duct::scene::ComputeWorldTransforms& computeWorldTransforms,
    duct::camera::CameraSystem& cameraSystem, std::uint32_t expectedVisibleEntities,
    float auxiliaryViewDistance, RealModelCaptureImage& capturedImage,
    duct::render::Extent2D extent, duct::render::IndirectLightingView indirectLightingView,
    bool bakeLighting, bool allowNoEnvironment) -> duct::Result<void> {
    (void)window;
    duct::scene::World sceneWorld(world);
    duct::core::TypeRegistry bakeTypes;
    duct::scene::Serializer bakeSerializer(bakeTypes);
    duct::editor_framework::CommandStack bakeCommands;
    std::unique_ptr<duct::editor::SceneDocument> bakeDocument;
    std::unique_ptr<duct::editor::LightingBake> bake;
    if (bakeLighting) {
        DUCT_TRY(sceneWorld.RebuildIndices());
        DUCT_TRY(sceneWorld.InitializeSnapshotCodecs());
        DUCT_TRY_ASSIGN(bakeDocument,
                        duct::editor::SceneDocument::Create(
                            duct::editor::SceneDocumentSource::Unsaved("Sponza preview.ductscene"),
                            sceneWorld, bakeSerializer, bakeCommands, {}, 1, true));
    }
    duct::jobs::JobSystem jobSystem;
    auto jobInit = jobSystem.Initialize(duct::jobs::JobSystemDesc{});
    if (jobInit.IsErr()) {
        return duct::PropagateError(std::move(jobInit).TakeError(),
                                    "Forward golden JobSystem::Initialize failed");
    }

    duct::render_runtime::Context runtimeContext{
        .rhiDevice = &device,
        .primaryPresentationTarget = primaryTarget,
        .gpuRuntime = &gpuRuntime,
        .vfs = &vfs,
        .assetRegistry = &assetRegistry,
        .resourceRegistry = &registry,
        .world = &world,
        .sceneWorld = &sceneWorld,
        .computeWorldTransforms = &computeWorldTransforms,
        .cameraSystem = &cameraSystem,
        .jobSystem = &jobSystem,
    };
    duct::render_runtime::CreateOptions options;
    options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
    options.preserveSceneDepth = true;
    if (allowNoEnvironment)
        options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;

    world.SetSingleton<duct::scene::Viewport>(duct::scene::Viewport{
        static_cast<float>(extent.width) / static_cast<float>(extent.height)});
    cameraSystem.OnUpdate();
    auto cameraSnapshot = world.GetSingleton<duct::scene::CameraView>();
    if (cameraSnapshot.IsErr()) {
        (void)jobSystem.Shutdown();
        return duct::Result<void>::Err(std::move(cameraSnapshot).TakeError());
    }
    const auto fixedView = cameraSnapshot.Unwrap().get();
    if (bakeLighting) {
        // This private comparison camera is viewport state, not an author Scene component.
        // All rendering below uses the captured external views; keep it out of SourceRevision.
        std::vector<duct::ecs::EntityHandle> viewportCameras;
        world.ForEachEntityWith<const duct::camera::CameraComponent>(
            [&](auto entity, const auto&) { viewportCameras.push_back(entity); });
        DUCT_TRY(world.DestroyEntities(viewportCameras));
    }

    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_DIR);
    if (shaderLibrary.IsErr()) {
        auto shutdown = jobSystem.Shutdown();
        (void)shutdown;
        return duct::PropagateError(std::move(shaderLibrary).TakeError(),
                                    "Forward golden shader library load failed");
    }
    auto shaderService = std::move(shaderLibrary).Unwrap();
    auto pipelineProvider = duct::render_pipeline_forward_runtime::CreateForwardRuntimeProvider();
    duct::render_runtime::PipelineRegistry pipelineRegistry;
    auto providerRegistration = pipelineRegistry.Register(std::move(pipelineProvider));
    if (providerRegistration.IsErr()) {
        auto shutdown = jobSystem.Shutdown();
        (void)shutdown;
        return duct::PropagateError(std::move(providerRegistration).TakeError(),
                                    "Forward golden provider registration failed");
    }

    auto runtimeResult = duct::render_runtime::Instance::Create(duct::render_runtime::CreateDesc{
        .context = runtimeContext,
        .shaderLibrary = shaderService,
        .options = options,
        .pipelineId = duct::render_pipeline_forward::kRenderPipelineId,
        .pipelineRegistry = &pipelineRegistry,
    });
    if (runtimeResult.IsErr()) {
        auto shutdown = jobSystem.Shutdown();
        (void)shutdown;
        return duct::PropagateError(std::move(runtimeResult).TakeError(),
                                    "Forward golden RenderRuntimeInstance::Create failed");
    }
    auto runtime = std::move(runtimeResult).Unwrap();
    const auto startupUploads = gpuRuntime.CaptureUploadSubmissionDiagnostics();
    if (!bakeLighting) {
        EXPECT_TRUE(gpuRuntime.IndexedSelectorBuffer().IsValid());
        EXPECT_EQ(startupUploads.blockingSubmissionCount, 1U)
            << "cold runtime initialization only uploads the shared selector";
        EXPECT_EQ(startupUploads.stagingCopyOperationCount, 1U);
    }
    const auto shutdownRuntime = [&] {
        if (bake) {
            auto closed = bake->Shutdown();
            if (closed.IsErr())
                duct::Fatal("RealModelLightingBake", closed.GetError());
            bake.reset();
        }
        runtime->Shutdown();
    };
    auto bakeStarted = std::chrono::steady_clock::time_point{};
    int warmupRemaining = bakeLighting ? ReadEnvInt("DUCT_REFLECTION_WARMUP_FRAMES", 0, 0, 600) : 0;
    std::uint64_t peakDeviceLocalBytes = 0;
    bool budgetSupported = false;
    std::array<std::vector<double>, 3> bakeFrameWallMs;
    if (bakeLighting) {
        bake = std::make_unique<duct::editor::LightingBake>(registry, assetRegistry, gpuRuntime,
                                                            *runtime, jobSystem);
        auto initialized = bake->InitializeShaders(shaderService);
        if (initialized.IsErr()) {
            shutdownRuntime();
            (void)jobSystem.Shutdown();
            return initialized;
        }
    }
    bool recordedFirstPreview = false;
    std::optional<std::chrono::steady_clock::time_point> finalCompletedAt;
    auto gridResult = duct::render_overlays::AnalyticGridPass::Create(
        {.device = &device, .shaderLibrary = &shaderService});
    if (gridResult.IsErr()) {
        shutdownRuntime();
        (void)jobSystem.Shutdown();
        return duct::Result<void>::Err(std::move(gridResult).TakeError());
    }
    auto grid = std::move(gridResult).Unwrap();
    auto overlays =
        runtime->ConfigureOverlayPasses({.passes = {{.id = "analytic_grid", .pass = grid}}});
    if (overlays.IsErr()) {
        shutdownRuntime();
        (void)jobSystem.Shutdown();
        return overlays;
    }
    auto lifecycleResult = duct::render::FrameLifecycle::Create(duct::render::FrameLifecycleDesc{
        .framesInFlight =
            duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kForwardGoldenRenderOwner,
    });
    if (lifecycleResult.IsErr()) {
        shutdownRuntime();
        auto shutdown = jobSystem.Shutdown();
        (void)shutdown;
        return duct::PropagateError(std::move(lifecycleResult).TakeError(),
                                    "Forward golden RenderFrameLifecycle::Create failed");
    }
    auto frameLifecycle = std::move(lifecycleResult).Unwrap();
    auto bindLifecycle = runtime->BindFrameLifecycle(frameLifecycle);
    if (bindLifecycle.IsErr()) {
        shutdownRuntime();
        auto shutdown = jobSystem.Shutdown();
        (void)shutdown;
        return duct::PropagateError(std::move(bindLifecycle).TakeError(),
                                    "Forward golden BindFrameLifecycle failed");
    }

    std::vector<ForwardGoldenRuntimeFrame> submittedFrames;
    submittedFrames.reserve(2);
    RealModelCaptureImage fixedViewBaseline;
    RealModelCaptureImage perspectiveBaseline;
    RealModelCaptureImage gridVisibleCapture;
    // Perspective -> each axial view (grid on/off) -> Perspective, while the first view stays put.
    for (int frame = 0; frame < 8;) {
        const auto renderStarted = std::chrono::steady_clock::now();
        const bool warming = warmupRemaining > 0;
        if (bake && !warming && bakeStarted == std::chrono::steady_clock::time_point{}) {
            bakeStarted = std::chrono::steady_clock::now();
            std::uint64_t baselineDeviceLocalBytes = 0;
            for (const auto& heap : device.CaptureMemoryBudget().heaps)
                if (heap.domain == duct::rhi::GpuMemoryDomain::DeviceLocal && heap.budgetSupported)
                    baselineDeviceLocalBytes += heap.usageBytes;
            std::printf("[REFLECTION_BAKE] begin baselineDeviceLocalBytes=%llu\n",
                        static_cast<unsigned long long>(baselineDeviceLocalBytes));
            std::fflush(stdout);
            DUCT_TRY(bake->Request({.world = &sceneWorld,
                                    .document = bakeDocument.get(),
                                    .documentGeneration = [] { return std::uint64_t{1}; },
                                    .quality = {.cubeSize = static_cast<std::uint32_t>(ReadEnvInt(
                                                    "DUCT_REFLECTION_CUBE_SIZE", 128, 4, 256)),
                                                .sampleStages = {16, 64, 256}}}));
        }
        if (bake && !warming) {
            DUCT_TRY(bake->Poll());
            if (!finalCompletedAt &&
                bake->Status().phase == duct::editor::LightingBakePhase::Complete) {
                finalCompletedAt = std::chrono::steady_clock::now();
                std::printf("[REFLECTION_BAKE] finalReady\n");
                std::fflush(stdout);
            }
            if (!recordedFirstPreview &&
                bake->Status().preview == duct::editor::LightingPreviewValidity::Current) {
                std::printf("[REFLECTION_BAKE] firstCompletePreviewMs=%.3f\n",
                            std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - bakeStarted)
                                .count());
                recordedFirstPreview = true;
                if (ReadEnvString("DUCT_REFLECTION_CANCEL_AFTER_PREVIEW") == "on") {
                    const auto cancelledAt = std::chrono::steady_clock::now();
                    bake->Cancel();
                    DUCT_TRY(bake->Shutdown());
                    std::printf("[REFLECTION_CANCEL] ownerDrainMs=%.3f\n",
                                std::chrono::duration<double, std::milli>(
                                    std::chrono::steady_clock::now() - cancelledAt)
                                    .count());
                    bake.reset();
                }
            }
        }
        const bool baking =
            bake && !warming && bake->Status().phase != duct::editor::LightingBakePhase::Complete;
        auto preview = duct::editor::LightingPreview{};
        std::vector<duct::render_runtime::CubeCaptureView> captureViews;
        if (bake) {
            DUCT_TRY_ASSIGN(preview, bake->PreviewForFrame());
            if (bake->Capture()) {
                DUCT_TRY_ASSIGN(captureViews, bake->Capture()->NextViews());
            }
        }
        (void)platform.PollEvents();
        if (!submittedFrames.empty()) {
            device.WaitIdle();
            for (auto& submittedFrame : submittedFrames) {
                auto retired = MarkForwardGoldenFrameGpuRetired(submittedFrame);
                if (retired.IsErr()) {
                    shutdownRuntime();
                    auto shutdown = jobSystem.Shutdown();
                    (void)shutdown;
                    return retired;
                }
            }
            submittedFrames.clear();
        }

        auto runtimeFrameResult =
            BeginForwardGoldenRuntimeFrame(frameLifecycle, extent, captureViews);
        if (runtimeFrameResult.IsErr()) {
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(runtimeFrameResult).TakeError(),
                                        "Forward golden BeginForwardGoldenRuntimeFrame failed");
        }
        auto runtimeFrame = std::move(runtimeFrameResult).Unwrap();
        bool runtimeFrameBegun = false;
        auto abortRuntimeFrame = [&runtime, &runtimeFrame, &runtimeFrameBegun, &bake]() {
            if (bake && bake->Capture()) {
                auto aborted = bake->Capture()->FinishFrame(std::nullopt);
                if (aborted.IsErr())
                    duct::Fatal("RealModelLightingBake", aborted.GetError());
            }
            if (runtimeFrameBegun) {
                (void)runtime->EndFrame(runtimeFrame.serial, false);
                runtimeFrameBegun = false;
            }
            (void)runtimeFrame.lifecycle->Abort(runtimeFrame.token,
                                                duct::render::FrameAbortReason::ValidationFailed);
            (void)runtimeFrame.lifecycle->RetireFrame(runtimeFrame.serial);
            (void)runtimeFrame.lifecycle->MarkGpuFenceRetired(runtimeFrame.serial);
        };

        auto pipelineBegin = runtime->BeginFrame(runtimeFrame.snapshot, runtimeFrame.token);
        if (pipelineBegin.IsErr()) {
            abortRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(pipelineBegin).TakeError(),
                                        "Forward golden RenderRuntimeInstance::BeginFrame failed");
        }
        runtimeFrameBegun = true;

        const bool perspective = frame == 0 || frame == 7;
        const int axis = perspective ? 0 : (frame - 1) / 2;
        const bool gridVisible = perspective || frame % 2 != 0;
        const std::array planes{duct::render_overlays::GridPlane::XZ,
                                duct::render_overlays::GridPlane::XY,
                                duct::render_overlays::GridPlane::ZY};
        const std::array gridConfigs{
            duct::render_overlays::AnalyticGridViewConfig{{"forward_golden.viewport"},
                                                          {.visible = false}},
            duct::render_overlays::AnalyticGridViewConfig{
                {"forward_golden.side"}, {.visible = gridVisible, .plane = planes[axis]}}};
        auto configured = grid->SetConfigs(gridConfigs);
        if (configured.IsErr()) {
            abortRuntimeFrame();
            shutdownRuntime();
            (void)jobSystem.Shutdown();
            return configured;
        }
        const std::array positions{duct::math::float3{0, auxiliaryViewDistance, 0},
                                   duct::math::float3{0, 0, auxiliaryViewDistance},
                                   duct::math::float3{auxiliaryViewDistance, 0, 0}};
        const auto position = perspective ? positions[1] : positions[axis];
        const auto up =
            !perspective && axis == 0 ? duct::math::float3{0, 0, -1} : duct::math::float3{0, 1, 0};
        auto viewMatrix = duct::math::float4x4::TryLookAt(position, {}, up);
        if (viewMatrix.IsErr()) {
            abortRuntimeFrame();
            shutdownRuntime();
            (void)jobSystem.Shutdown();
            return duct::Result<void>::Err(std::move(viewMatrix).TakeError());
        }
        const float aspect =
            static_cast<float>(extent.width / 2) / static_cast<float>(extent.height);
        const float verticalFov =
            2.0F * duct::math::Atan(1.0F / std::abs(fixedView.projectionMatrix.m[1][1]));
        const float halfHeight = auxiliaryViewDistance * duct::math::Tan(verticalFov * 0.5F);
        auto projection =
            perspective ? duct::math::float4x4::TryPerspective(verticalFov, aspect, 0.1F, 100.0F)
                        : duct::Result<duct::math::float4x4>::Ok(duct::math::float4x4::Ortho(
                              -halfHeight * aspect, halfHeight * aspect, -halfHeight, halfHeight,
                              -100.0F, 100.0F));
        if (projection.IsErr()) {
            abortRuntimeFrame();
            shutdownRuntime();
            (void)jobSystem.Shutdown();
            return duct::Result<void>::Err(std::move(projection).TakeError());
        }
        const duct::scene::CameraView switchingView{
            .hasActiveCamera = true,
            .viewMatrix = viewMatrix.Unwrap(),
            .projectionMatrix = projection.Unwrap(),
            .viewProjectionMatrix = projection.Unwrap() * viewMatrix.Unwrap(),
            .cameraPosition = position,
        };

        std::vector<duct::render_runtime::ViewRequest> requests{
            duct::render_runtime::ViewRequest{
                .outputId = duct::render::OutputId{"forward_golden.viewport"},
                .frameKind = duct::render::FrameKind::Scene,
                .camera = duct::render_runtime::ViewExternalCamera{fixedView},
                .indirectLightingView = indirectLightingView,
                .extent = duct::render::Extent2D{.width = extent.width, .height = extent.height},
                .clearColor = duct::rhi::ClearColor{0.0F, 0.0F, 0.0F, 1.0F},
                .environmentFallback = std::nullopt,
                .objectMask = {},
            },
            duct::render_runtime::ViewRequest{
                .outputId = {"forward_golden.side"},
                .frameKind = duct::render::FrameKind::Scene,
                .camera = duct::render_runtime::ViewExternalCamera{switchingView},
                .extent = {extent.width / 2, extent.height},
                .clearColor = {0.0F, 0.0F, 0.0F, 1.0F},
            }};
        for (auto& request : requests) {
            request.reflectionPreview = preview;
            if (bake)
                request.irradianceVolume = bake->IrradianceForFrame();
        }
        for (const auto& view : captureViews)
            requests.push_back(view.request);
        auto extract =
            runtime->Extract(runtimeFrame.snapshot, runtimeFrame.frameContext, std::move(requests));
        if (extract.IsErr()) {
            abortRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(extract).TakeError(),
                                        "Forward golden RenderRuntimeInstance::Extract failed");
        }

        const auto visibleRenderableCount = CountForwardVisibleRenderableEntities(world);
        if (visibleRenderableCount != expectedVisibleEntities) {
            abortRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::Result<void>::Err(
                ErrorCode::InvalidData,
                "Forward golden expected " + std::to_string(expectedVisibleEntities) +
                    " visible renderable(s), got " + std::to_string(visibleRenderableCount),
                duct::ErrorSubsystem::Rendering);
        }

        auto rollbackToken = device.IssueCompletedRetirementToken(
            duct::rhi::GpuQueueClass::Graphics, "forward_golden_physicalization_rollback");
        if (rollbackToken.IsErr()) {
            abortRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(
                std::move(rollbackToken).TakeError(),
                "Forward golden physicalization rollback token creation failed");
        }

        auto beginRhiFrame = duct::tests::rendering::BeginPresentationFrame(device, primaryTarget);
        if (beginRhiFrame.IsErr()) {
            abortRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(beginRhiFrame).TakeError(),
                                        "Forward golden BeginPresentationFrame failed");
        }
        auto active = std::move(beginRhiFrame).Unwrap();

        std::optional<duct::frame_graph::Physicalization> physicalization;
        auto abortRhiAndRuntimeFrame = [&device, &active, &abortRuntimeFrame, &runtime,
                                        &rollbackToken, &physicalization]() {
            if (physicalization.has_value()) {
                (void)runtime->AbortPhysicalizedFrame(active.frame, rollbackToken.Unwrap());
                physicalization.reset();
            }
            (void)device.AbortPresentationBatch(std::move(active.batch));
            abortRuntimeFrame();
        };

        auto commandListResult = device.BeginCommandList();
        if (commandListResult.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(commandListResult).TakeError(),
                                        "Forward golden RHIDevice::BeginCommandList failed");
        }
        auto* commandList = commandListResult.Unwrap();

        auto recordBegin = commandList->Begin();
        if (recordBegin.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(recordBegin).TakeError(),
                                        "Forward golden RHICommandList::Begin failed");
        }

        duct::frame_graph::Graph graph;
        auto graphBegin = BeginForwardGoldenFrameGraph(runtimeFrame);
        if (graphBegin.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(graphBegin).TakeError(),
                                        "Forward golden frame graph lifecycle begin failed");
        }
        duct::render_runtime::FrameGraphContext graphContext{
            .frameGraph = graph,
            .frameResource = active.frame,
            .acquiredPresentationTargets = active.acquired,
            .unavailablePresentationTargets = active.unavailable,
            .failedPresentationTargets = active.failed,
        };
        auto buildGraph = runtime->BuildFrameGraph(runtimeFrame.snapshot, runtimeFrame.frameContext,
                                                   graphContext);
        if (buildGraph.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(
                std::move(buildGraph).TakeError(),
                "Forward golden RenderRuntimeInstance::BuildFrameGraph failed");
        }

        if (bake && bake->Capture()) {
            auto readback =
                bake->Capture()->AppendCommands(graph, active.frame, rollbackToken.Unwrap());
            if (readback.IsErr()) {
                abortRhiAndRuntimeFrame();
                shutdownRuntime();
                return readback;
            }
        }
        auto presentationPass = AppendForwardGoldenPresentationPass(graph, active);
        if (presentationPass.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(presentationPass).TakeError(),
                                        "Forward golden presentation pass failed");
        }

        auto compile = graph.Compile();
        if (compile.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(compile).TakeError(),
                                        "Forward golden FrameGraph::Compile failed");
        }
        auto plan = graph.GetCompilePlan();
        if (plan.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(plan).TakeError(),
                                        "Forward golden FrameGraph::GetCompilePlan failed");
        }
        auto planValidation = baking ? duct::Result<void>::Ok()
                                     : ValidateForwardGoldenCompilePlan(plan.Unwrap().get());
        if (planValidation.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return planValidation;
        }

        auto physicalize =
            runtime->PhysicalizeFrameGraph(graph, active.frame, rollbackToken.Unwrap());
        if (physicalize.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(
                std::move(physicalize).TakeError(),
                "Forward golden RenderRuntimeInstance::PhysicalizeFrameGraph failed");
        }
        physicalization = std::move(physicalize).Unwrap();
        if (physicalization->IsEmpty()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::Result<void>::Err(
                ErrorCode::InvalidState,
                "Forward golden product graph returned an empty transient physicalization",
                duct::ErrorSubsystem::Rendering);
        }

        auto execute = graph.Execute(device, *commandList, *physicalization);
        if (execute.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(execute).TakeError(),
                                        "Forward golden FrameGraph::Execute failed");
        }

        auto recordEnd = commandList->End();
        if (recordEnd.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(recordEnd).TakeError(),
                                        "Forward golden RHICommandList::End failed");
        }

        auto prepareLifecycle = PrepareForwardGoldenRuntimeFrame(runtimeFrame);
        if (prepareLifecycle.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return prepareLifecycle;
        }

        if (bake && !bake->CanSubmitPreview(preview)) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            return duct::Result<void>::Err(ErrorCode::InvalidState,
                                           "Bake inputs changed before submission",
                                           duct::ErrorSubsystem::Rendering);
        }
        auto submitRhi = device.SubmitAndPresent(std::move(active.batch), *commandList);
        if (submitRhi.IsErr()) {
            if (physicalization.has_value()) {
                (void)runtime->AbortPhysicalizedFrame(active.frame, rollbackToken.Unwrap());
                physicalization.reset();
            }
            abortRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(submitRhi).TakeError(),
                                        "Forward golden RHIDevice::SubmitAndPresent failed");
        }
        auto submitOutcome = std::move(submitRhi).Unwrap();
        if (bake) {
            if (auto* tracked =
                    std::get_if<duct::rhi::SubmittedPresentationBatch>(&submitOutcome)) {
                DUCT_TRY(bake->FinishFrame(
                    active.frame,
                    duct::rhi::GpuRetirementToken{.queue = duct::rhi::GpuQueueClass::Graphics,
                                                  .progress = tracked->Progress(),
                                                  .frameSerial = active.frame.frameSerial},
                    preview));
            } else
                bake->NotifyUntrackableSubmission();
        }

        auto confirmLifecycle = ConfirmForwardGoldenRuntimeFrame(runtimeFrame);
        if (confirmLifecycle.IsErr()) {
            (void)runtimeFrame.lifecycle->NotifyDeviceLost(
                "Forward golden lifecycle confirmation failed after GPU submission");
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return confirmLifecycle;
        }
        runtimeFrameBegun = false;

        if (auto* untrackable = std::get_if<duct::rhi::UntrackableSubmission>(&submitOutcome)) {
            auto error = std::move(*untrackable).TakeError();
            (void)runtimeFrame.lifecycle->NotifyDeviceLost(
                "Forward golden RHI submission became untrackable");
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::Result<void>::Err(std::move(error));
        }

        auto submitted = std::get<duct::rhi::SubmittedPresentationBatch>(std::move(submitOutcome));
        if (physicalization.has_value()) {
            auto physicalizedSubmit = runtime->SubmitPhysicalizedFrame(
                active.frame, duct::rhi::GpuRetirementToken{
                                  .queue = duct::rhi::GpuQueueClass::Graphics,
                                  .progress = submitted.Progress(),
                                  .frameSerial = active.frame.frameSerial,
                              });
            if (physicalizedSubmit.IsErr()) {
                auto error = std::move(physicalizedSubmit)
                                 .TakeError()
                                 .WithContext("Forward golden SubmitPhysicalizedFrame failed");
                (void)runtimeFrame.lifecycle->NotifyDeviceLost(
                    "Forward golden physicalized frame submit tracking failed");
                shutdownRuntime();
                auto shutdown = jobSystem.Shutdown();
                (void)shutdown;
                return duct::Result<void>::Err(std::move(error));
            }
            physicalization.reset();
        }
        auto runtimeEnd = runtime->EndFrame(runtimeFrame.serial, true);
        if (runtimeEnd.IsErr()) {
            (void)runtimeFrame.lifecycle->NotifyDeviceLost("Forward scene frame closure failed");
            shutdownRuntime();
            (void)jobSystem.Shutdown();
            return runtimeEnd;
        }
        auto targetOutcomes = std::move(submitted).TakeTargetOutcomes();
        if (targetOutcomes.size() != 1U || std::visit([](const auto& fact) { return fact.target; },
                                                      targetOutcomes.front()) != primaryTarget) {
            (void)runtimeFrame.lifecycle->NotifyDeviceLost(
                "Forward golden submission returned invalid primary-target facts");
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::Result<void>::Err(
                ErrorCode::InvalidState,
                "Forward golden submission returned an invalid primary-target outcome set",
                duct::ErrorSubsystem::Rendering);
        }

        auto& primaryOutcome = targetOutcomes.front();
        if (std::holds_alternative<duct::rhi::PresentedTarget>(primaryOutcome)) {
            auto presented = PresentAndRetireForwardGoldenFrame(runtimeFrame);
            if (presented.IsErr()) {
                shutdownRuntime();
                auto shutdown = jobSystem.Shutdown();
                (void)shutdown;
                return presented;
            }
        } else {
            auto retired = runtimeFrame.lifecycle->RetireFrame(runtimeFrame.serial);
            if (retired.IsErr()) {
                shutdownRuntime();
                auto shutdown = jobSystem.Shutdown();
                (void)shutdown;
                return duct::Result<void>::Err(std::move(retired).TakeError());
            }
        }

        if (auto* presentFailed =
                std::get_if<duct::rhi::FailedPresentationTarget>(&primaryOutcome)) {
            auto error = std::move(presentFailed->failure);
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::Result<void>::Err(std::move(error));
        }
        submittedFrames.push_back(std::move(runtimeFrame));
        device.WaitIdle();
        if (bake && !warming) {
            std::uint64_t local = 0;
            for (const auto& heap : device.CaptureMemoryBudget().heaps)
                if (heap.domain == duct::rhi::GpuMemoryDomain::DeviceLocal &&
                    heap.budgetSupported) {
                    budgetSupported = true;
                    local += heap.usageBytes;
                }
            peakDeviceLocalBytes = (std::max)(peakDeviceLocalBytes, local);
            bakeFrameWallMs[!captureViews.empty() ? 0
                            : baking              ? 1
                                                  : 2]
                .push_back(std::chrono::duration<double, std::milli>(
                               std::chrono::steady_clock::now() - renderStarted)
                               .count());
        }
        if (warming) {
            --warmupRemaining;
            continue;
        }
        if (!baking) {
            auto fixedCapture = ReadForwardViewportCapture(
                device, *runtime, {"forward_golden.viewport"}, {extent.width, extent.height});
            auto switchingCapture = ReadForwardViewportCapture(
                device, *runtime, {"forward_golden.side"}, {extent.width / 2, extent.height});
            if (fixedCapture.IsErr() || switchingCapture.IsErr()) {
                auto error = fixedCapture.IsErr() ? std::move(fixedCapture).TakeError()
                                                  : std::move(switchingCapture).TakeError();
                shutdownRuntime();
                (void)jobSystem.Shutdown();
                return duct::Result<void>::Err(std::move(error));
            }
            SCOPED_TRACE(frame);
            if (frame == 0) {
                fixedViewBaseline = std::move(fixedCapture).Unwrap();
                perspectiveBaseline = std::move(switchingCapture).Unwrap();
            } else {
                EXPECT_TRUE(fixedCapture.Unwrap().pixels == fixedViewBaseline.pixels)
                    << "Switching another view must not change the fixed view's shading or pixels";
                if (frame == 7) {
                    EXPECT_TRUE(switchingCapture.Unwrap().pixels == perspectiveBaseline.pixels)
                        << "Returning to Perspective must reproduce its pixels";
                } else if (gridVisible) {
                    gridVisibleCapture = std::move(switchingCapture).Unwrap();
                    EXPECT_FALSE(gridVisibleCapture.pixels == perspectiveBaseline.pixels);
                } else {
                    EXPECT_FALSE(switchingCapture.Unwrap().pixels == gridVisibleCapture.pixels)
                        << "Each axial grid must contribute visible pixels";
                }
            }
            ++frame;
        }
    }

    const auto& residency = runtime->GetFrameDiagnostics().residency.current;
    std::printf("[TEXTURE_RESIDENCY] count=%u bytes=%llu environmentBytes=%llu\n",
                residency.textureCount, static_cast<unsigned long long>(residency.textureBytes),
                static_cast<unsigned long long>(residency.environmentBytes));
    if (bake) {
        std::printf("[REFLECTION_BAKE] sampledPeakDeviceLocalBytes=%llu budgetSupported=%d\n",
                    static_cast<unsigned long long>(peakDeviceLocalBytes), budgetSupported);
        for (std::size_t phase = 0; phase < bakeFrameWallMs.size(); ++phase) {
            auto& samples = bakeFrameWallMs[phase];
            if (samples.empty())
                continue;
            std::ranges::sort(samples);
            double sum = 0;
            for (const auto value : samples)
                sum += value;
            std::printf("[REFLECTION_VIEWPORT] phase=%s count=%zu renderSubmitWallMeanMs=%.3f "
                        "p50Ms=%.3f p95Ms=%.3f p99Ms=%.3f "
                        "maxMs=%.3f includesPresentAndFenceWaits=1 excludesLdrReadbacks=1\n",
                        phase == 0   ? "capture"
                        : phase == 1 ? "filter"
                                     : "settled",
                        samples.size(), sum / samples.size(), samples[(samples.size() - 1) / 2],
                        samples[(samples.size() - 1) * 95 / 100],
                        samples[(samples.size() - 1) * 99 / 100], samples.back());
        }
        const auto directory = ReadEnvString("DUCT_REFLECTION_ASSET_DIR");
        if (!directory.empty()) {
            const auto probes = bake->CompleteResources();
            for (std::size_t i = 0; i < probes.size(); ++i) {
                DUCT_TRY_ASSIGN(auto bytes,
                                duct::resource::WriteReflectionProbeToBytes(
                                    duct::resource::ReflectionProbeResource{probes[i]}));
                DUCT_TRY(duct::tests::rendering::detail::WriteEvidenceBytes(
                    directory, "reflection_" + std::to_string(i) + ".ductreflection", bytes));
            }
        }
    }
    if (bake)
        std::printf(
            "[REFLECTION_BAKE] finalCompleteMs=%.3f samples=%u\n",
            std::chrono::duration<double, std::milli>(*finalCompletedAt - bakeStarted).count(),
            bake->Status().samples);
    device.WaitIdle();
    auto capture = ReadForwardViewportCapture(device, *runtime, {"forward_golden.viewport"},
                                              {extent.width, extent.height});
    if (capture.IsErr()) {
        shutdownRuntime();
        auto shutdown = jobSystem.Shutdown();
        (void)shutdown;
        return duct::PropagateError(std::move(capture).TakeError(),
                                    "Forward golden viewport capture failed");
    }
    auto sideCapture = ReadForwardViewportCapture(device, *runtime, {"forward_golden.side"},
                                                  {extent.width / 2, extent.height});
    if (sideCapture.IsErr()) {
        shutdownRuntime();
        (void)jobSystem.Shutdown();
        return duct::PropagateError(std::move(sideCapture).TakeError(),
                                    "Forward second view capture failed");
    }
    const auto& first = capture.Unwrap();
    const auto& second = sideCapture.Unwrap();
    bool differentPixels = false;
    for (std::size_t y = 0; y < second.height && !differentPixels; ++y) {
        for (std::size_t x = 0; x < second.width && !differentPixels; ++x) {
            const auto firstOffset = (y * first.width + x) * kRealModelCaptureBytesPerPixel;
            const auto secondOffset = (y * second.width + x) * kRealModelCaptureBytesPerPixel;
            for (std::size_t channel = 0; channel < 3; ++channel) {
                differentPixels |=
                    first.pixels[firstOffset + channel] != second.pixels[secondOffset + channel];
            }
        }
    }
    if (!differentPixels) {
        shutdownRuntime();
        (void)jobSystem.Shutdown();
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Forward dual-view readback has identical RGB pixels",
                                       duct::ErrorSubsystem::Rendering);
    }
    capturedImage = std::move(capture).Unwrap();
    for (auto& submittedFrame : submittedFrames) {
        auto retired = MarkForwardGoldenFrameGpuRetired(submittedFrame);
        if (retired.IsErr()) {
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return retired;
        }
    }

    shutdownRuntime();
    auto jobShutdown = jobSystem.Shutdown();
    if (jobShutdown.IsErr()) {
        return duct::PropagateError(std::move(jobShutdown).TakeError(),
                                    "Forward golden JobSystem::Shutdown failed");
    }
    if (!bakeLighting) {
        const auto totals = gpuRuntime.CaptureUploadSubmissionDiagnostics();
        const auto capacity = gpuRuntime.CaptureLedgerSnapshot().stagingRingCapacityBytes;
        const auto bytes = totals.stagingCopyBytes - startupUploads.stagingCopyBytes;
        const auto blockingBatches =
            totals.blockingSubmissionCount - startupUploads.blockingSubmissionCount;
        const auto frameBatches =
            totals.frameUploadSubmissionCount - startupUploads.frameUploadSubmissionCount;
        const auto copies =
            totals.stagingCopyOperationCount - startupUploads.stagingCopyOperationCount;
        if (capacity == 0 || bytes == 0)
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Real-model upload must use the staging budget",
                                           duct::ErrorSubsystem::Rendering);
        const auto expectedBatches = 1U + (bytes - 1U) / capacity;
        EXPECT_GT(copies, 1U);
        EXPECT_EQ(gpuRuntime.CaptureLedgerSnapshot().stagingRing.creationCount, 1U);
        if (expectedBatches == 1) {
            EXPECT_EQ(blockingBatches, 0U);
            EXPECT_EQ(totals.blockingWaitNanoseconds, startupUploads.blockingWaitNanoseconds);
            EXPECT_EQ(frameBatches, 1U);
            EXPECT_EQ(totals.frameCopyOperationCount - startupUploads.frameCopyOperationCount,
                      copies);
        } else {
            EXPECT_EQ(frameBatches, 0U);
            EXPECT_EQ(blockingBatches, expectedBatches)
                << "cold preload: " << bytes << " bytes at " << capacity << " bytes/chunk";
            EXPECT_GE(totals.maxCopyOperationsPerSubmission, 1U + (copies - 1U) / expectedBatches);
            EXPECT_LT(totals.maxCopyOperationsPerSubmission, copies);
        }
    }
    return duct::Result<void>::Ok();
}

} // namespace duct::tests::rendering::real_model_fixture
