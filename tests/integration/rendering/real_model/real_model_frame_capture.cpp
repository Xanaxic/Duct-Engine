#include "real_model_fixture.h"

namespace duct::tests::rendering::real_model_fixture {

constexpr double kMinimumMaterialEnvironmentAverageDelta = 0.5;
constexpr int kMinimumMaterialEnvironmentMaxDelta = 3;
constexpr double kMinimumRoughnessAverageDelta = 0.35;
constexpr int kMinimumRoughnessMaxDelta = 2;

auto ReadEnvString(const char* name) -> std::string {
#if defined(_MSC_VER)
    char* raw = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&raw, &length, name) != 0 || raw == nullptr) {
        return {};
    }
    std::string value{raw};
    std::free(raw);
    return value;
#else
    const char* raw = std::getenv(name);
    return raw == nullptr ? std::string{} : std::string{raw};
#endif
}

auto ReadEnvInt(const char* name, int defaultValue, int minValue, int maxValue) -> int {
    const auto raw = ReadEnvString(name);
    if (raw.empty()) {
        return defaultValue;
    }

    char* end = nullptr;
    const long parsed = std::strtol(raw.c_str(), &end, 10);
    if (end == raw.c_str() || *end != '\0' || parsed < minValue || parsed > maxValue) {
        std::printf("[WARN] Ignoring invalid %s=%s; using %d.\n", name, raw.c_str(), defaultValue);
        return defaultValue;
    }
    return static_cast<int>(parsed);
}

auto PrefixError(std::string_view step, duct::Result<void>&& result) -> duct::Result<void> {
    return duct::PropagateError(std::move(result).TakeError(), std::string(step));
}

[[maybe_unused]] auto
BuildRealModelDrawPayloads(const duct::scene_renderer::SceneRenderer& sceneRenderer,
                           duct::resource::Registry& registry,
                           duct::render_residency::Manager& residency,
                           duct::resource::Handle<duct::resource::MaterialResource> materialHandle,
                           const duct::resource::MaterialResource& material,
                           const duct::render_residency::TextureRecord& albedoTexture,
                           const duct::render_residency::TextureRecord& normalTexture,
                           const duct::render_residency::TextureRecord& metallicRoughnessTexture,
                           const duct::render_residency::TextureRecord& emissiveTexture,
                           const duct::render_residency::TextureRecord& occlusionTexture)
    -> duct::Result<std::vector<RealModelDrawPayload>> {
    const auto& renderItems = sceneRenderer.GetRenderItemBatch().GetItems();
    std::vector<RealModelDrawPayload> drawPayloads;
    drawPayloads.reserve(renderItems.size());

    for (const auto& item : renderItems) {
        if (item.kind != duct::scene_renderer::RenderItemKind::StaticMesh) {
            return duct::Result<std::vector<RealModelDrawPayload>>::Err(
                ErrorCode::InvalidData, "Real-model render item is not a static mesh",
                duct::ErrorSubsystem::Rendering);
        }
        if (item.resolvedMesh.IsNull() || item.resolvedMaterial.IsNull()) {
            return duct::Result<std::vector<RealModelDrawPayload>>::Err(
                ErrorCode::InvalidData, "Real-model render item has unresolved resources",
                duct::ErrorSubsystem::Rendering);
        }
        if (item.resolvedMaterial != materialHandle) {
            return duct::Result<std::vector<RealModelDrawPayload>>::Err(
                ErrorCode::InvalidData, "Real-model render item resolved an unexpected material",
                duct::ErrorSubsystem::Rendering);
        }

        auto meshResult = registry.Get<duct::resource::MeshResource>(item.resolvedMesh);
        if (meshResult.IsErr()) {
            return duct::Result<std::vector<RealModelDrawPayload>>::Err(
                std::move(meshResult).TakeError());
        }
        auto meshUploadResult = residency.GetOrUploadMesh(item.resolvedMesh, meshResult.Unwrap());
        if (meshUploadResult.IsErr()) {
            return duct::Result<std::vector<RealModelDrawPayload>>::Err(
                std::move(meshUploadResult).TakeError());
        }

        auto materialUploadResult = residency.GetOrUploadMaterial(
            materialHandle, material, albedoTexture, normalTexture, metallicRoughnessTexture,
            emissiveTexture, occlusionTexture);
        if (materialUploadResult.IsErr()) {
            return duct::Result<std::vector<RealModelDrawPayload>>::Err(
                std::move(materialUploadResult).TakeError());
        }

        const auto& meshBuffers = meshUploadResult.Unwrap().get();
        const auto& materialEntry = materialUploadResult.Unwrap().get();
        drawPayloads.push_back(RealModelDrawPayload{
            .vertexBuffer = meshBuffers.vertexBuffer,
            .indexBuffer = meshBuffers.indexBuffer,
            .materialRow = materialEntry.indexedRow,
            .model = item.worldFromLocal,
            .firstIndex = item.firstIndex,
            .indexCount = item.indexCount,
            .vertexOffset = 0,
            .materialSlot = item.materialSlot,
            .metallicFactor = materialEntry.metallicFactor,
            .roughnessFactor = materialEntry.roughnessFactor,
            .normalScale = materialEntry.normalScale,
        });
    }

    return duct::Result<std::vector<RealModelDrawPayload>>::Ok(std::move(drawPayloads));
}

[[nodiscard]] auto AbsDiffInt(int lhs, int rhs) noexcept -> int {
    return lhs > rhs ? lhs - rhs : rhs - lhs;
}

[[nodiscard]] auto AbsDiffDouble(double lhs, double rhs) noexcept -> double {
    return lhs > rhs ? lhs - rhs : rhs - lhs;
}

[[nodiscard]] auto ReadRgba8Pixel(const RealModelCaptureImage& image, std::uint32_t x,
                                  std::uint32_t y) noexcept -> Rgba8Pixel {
    const std::size_t offset =
        (static_cast<std::size_t>(y) * image.width + static_cast<std::size_t>(x)) *
        kRealModelCaptureBytesPerPixel;
    return Rgba8Pixel{
        std::to_integer<std::uint8_t>(image.pixels[offset + 0]),
        std::to_integer<std::uint8_t>(image.pixels[offset + 1]),
        std::to_integer<std::uint8_t>(image.pixels[offset + 2]),
        std::to_integer<std::uint8_t>(image.pixels[offset + 3]),
    };
}

[[nodiscard]] auto PixelDistance(Rgba8Pixel lhs, Rgba8Pixel rhs) noexcept -> int {
    return AbsDiffInt(static_cast<int>(lhs.r), static_cast<int>(rhs.r)) +
           AbsDiffInt(static_cast<int>(lhs.g), static_cast<int>(rhs.g)) +
           AbsDiffInt(static_cast<int>(lhs.b), static_cast<int>(rhs.b));
}

[[nodiscard]] auto PixelLuma(Rgba8Pixel pixel) noexcept -> double {
    return static_cast<double>(pixel.r) * 0.2126 + static_cast<double>(pixel.g) * 0.7152 +
           static_cast<double>(pixel.b) * 0.0722;
}

[[nodiscard]] auto AverageRegion(const RealModelCaptureImage& image, std::uint32_t x,
                                 std::uint32_t y, std::uint32_t width,
                                 std::uint32_t height) noexcept -> AverageRgb {
    const std::uint32_t right = (std::min)(image.width, x + width);
    const std::uint32_t bottom = (std::min)(image.height, y + height);

    AverageRgb average{};
    std::uint64_t count = 0;
    for (std::uint32_t py = y; py < bottom; ++py) {
        for (std::uint32_t px = x; px < right; ++px) {
            const auto pixel = ReadRgba8Pixel(image, px, py);
            average.r += static_cast<double>(pixel.r);
            average.g += static_cast<double>(pixel.g);
            average.b += static_cast<double>(pixel.b);
            ++count;
        }
    }

    if (count == 0U) {
        return average;
    }
    const double invCount = 1.0 / static_cast<double>(count);
    average.r *= invCount;
    average.g *= invCount;
    average.b *= invCount;
    return average;
}

[[nodiscard]] auto AverageDistance(AverageRgb lhs, AverageRgb rhs) noexcept -> double {
    return AbsDiffDouble(lhs.r, rhs.r) + AbsDiffDouble(lhs.g, rhs.g) + AbsDiffDouble(lhs.b, rhs.b);
}

[[nodiscard]] auto AverageImageDifference(const RealModelCaptureImage& lhs,
                                          const RealModelCaptureImage& rhs, std::uint32_t x,
                                          std::uint32_t y, std::uint32_t width,
                                          std::uint32_t height) noexcept -> double {
    const std::uint32_t right = (std::min)(lhs.width, x + width);
    const std::uint32_t bottom = (std::min)(lhs.height, y + height);

    double total = 0.0;
    std::uint64_t count = 0;
    for (std::uint32_t py = y; py < bottom; ++py) {
        for (std::uint32_t px = x; px < right; ++px) {
            total += static_cast<double>(
                PixelDistance(ReadRgba8Pixel(lhs, px, py), ReadRgba8Pixel(rhs, px, py)));
            ++count;
        }
    }
    return count == 0U ? 0.0 : total / static_cast<double>(count);
}

[[nodiscard]] auto MaxImageDifference(const RealModelCaptureImage& lhs,
                                      const RealModelCaptureImage& rhs, std::uint32_t x,
                                      std::uint32_t y, std::uint32_t width,
                                      std::uint32_t height) noexcept -> int {
    const std::uint32_t right = (std::min)(lhs.width, x + width);
    const std::uint32_t bottom = (std::min)(lhs.height, y + height);

    int maxDistance = 0;
    for (std::uint32_t py = y; py < bottom; ++py) {
        for (std::uint32_t px = x; px < right; ++px) {
            maxDistance = (std::max)(maxDistance, PixelDistance(ReadRgba8Pixel(lhs, px, py),
                                                                ReadRgba8Pixel(rhs, px, py)));
        }
    }
    return maxDistance;
}

[[nodiscard, maybe_unused]] auto ValidateRealModelEnvironmentGolden(
    const RealModelCaptureImage& environmentImage, const RealModelCaptureImage& directOnlyImage,
    const RealModelCaptureImage& lowRoughnessImage, const RealModelCaptureImage& highRoughnessImage)
    -> duct::Result<void> {
    if (environmentImage.width != kRealModelCaptureWidth ||
        environmentImage.height != kRealModelCaptureHeight ||
        environmentImage.pixels.size() != kRealModelCaptureByteCount) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Real-model golden capture has an unexpected extent",
                                       duct::ErrorSubsystem::Rendering);
    }
    if (directOnlyImage.pixels.size() != environmentImage.pixels.size() ||
        lowRoughnessImage.pixels.size() != environmentImage.pixels.size() ||
        highRoughnessImage.pixels.size() != environmentImage.pixels.size()) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Real-model golden capture sizes do not match",
                                       duct::ErrorSubsystem::Rendering);
    }

    const std::array<Rgba8Pixel, 8> borderSamples{{
        ReadRgba8Pixel(environmentImage, 8, 8),
        ReadRgba8Pixel(environmentImage, environmentImage.width / 2U, 8),
        ReadRgba8Pixel(environmentImage, environmentImage.width - 9U, 8),
        ReadRgba8Pixel(environmentImage, 8, environmentImage.height / 2U),
        ReadRgba8Pixel(environmentImage, environmentImage.width - 9U, environmentImage.height / 2U),
        ReadRgba8Pixel(environmentImage, 8, environmentImage.height - 9U),
        ReadRgba8Pixel(environmentImage, environmentImage.width / 2U, environmentImage.height - 9U),
        ReadRgba8Pixel(environmentImage, environmentImage.width - 9U, environmentImage.height - 9U),
    }};

    int maxBorderRange = 0;
    for (std::size_t i = 0; i < borderSamples.size(); ++i) {
        if (borderSamples[i].a < 250U) {
            return duct::Result<void>::Err(ErrorCode::InvalidData,
                                           "Real-model skybox readback alpha is not opaque",
                                           duct::ErrorSubsystem::Rendering);
        }
        for (std::size_t j = i + 1; j < borderSamples.size(); ++j) {
            maxBorderRange =
                (std::max)(maxBorderRange, PixelDistance(borderSamples[i], borderSamples[j]));
        }
    }
    if (maxBorderRange < kMinimumSkyboxBorderRange) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model skybox readback is too flat; expected varied cubemap output",
            duct::ErrorSubsystem::Rendering);
    }

    const auto centerRegionX = environmentImage.width / 4U;
    const auto centerRegionY = environmentImage.height / 4U;
    const auto centerRegionWidth = environmentImage.width / 2U;
    const auto centerRegionHeight = environmentImage.height / 2U;

    const auto centerAverage = AverageRegion(environmentImage, centerRegionX, centerRegionY,
                                             centerRegionWidth, centerRegionHeight);
    const auto topBorderAverage = AverageRegion(environmentImage, 0, 0, environmentImage.width, 12);
    const double centerVsSkybox = AverageDistance(centerAverage, topBorderAverage);
    const double centerLuma = PixelLuma(ReadRgba8Pixel(
        environmentImage, environmentImage.width / 2U, environmentImage.height / 2U));
    if (centerVsSkybox < kMinimumHelmetCenterDelta || centerLuma <= 8.0) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model DamagedHelmet capture does not separate the model from the skybox",
            duct::ErrorSubsystem::Rendering);
    }

    const double materialEnvironmentAverageDelta =
        AverageImageDifference(environmentImage, directOnlyImage, centerRegionX, centerRegionY,
                               centerRegionWidth, centerRegionHeight);
    const int materialEnvironmentMaxDelta =
        MaxImageDifference(environmentImage, directOnlyImage, centerRegionX, centerRegionY,
                           centerRegionWidth, centerRegionHeight);
    if (materialEnvironmentAverageDelta < kMinimumMaterialEnvironmentAverageDelta ||
        materialEnvironmentMaxDelta < kMinimumMaterialEnvironmentMaxDelta) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model material output did not respond to the BRDF/environment lighting branch",
            duct::ErrorSubsystem::Rendering);
    }

    const double roughnessAverageDelta =
        AverageImageDifference(lowRoughnessImage, highRoughnessImage, centerRegionX, centerRegionY,
                               centerRegionWidth, centerRegionHeight);
    const int roughnessMaxDelta =
        MaxImageDifference(lowRoughnessImage, highRoughnessImage, centerRegionX, centerRegionY,
                           centerRegionWidth, centerRegionHeight);
    if (roughnessAverageDelta < kMinimumRoughnessAverageDelta ||
        roughnessMaxDelta < kMinimumRoughnessMaxDelta) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model prefilter roughness sweep did not change rendered material output",
            duct::ErrorSubsystem::Rendering);
    }

    std::printf("[INFO] Environment golden: skyboxRange=%d centerVsSkybox=%.2f "
                "iblDelta(avg=%.3f,max=%d) roughnessDelta(avg=%.3f,max=%d)\n",
                maxBorderRange, centerVsSkybox, materialEnvironmentAverageDelta,
                materialEnvironmentMaxDelta, roughnessAverageDelta, roughnessMaxDelta);
    return duct::Result<void>::Ok();
}

auto PumpRealModelEvents(duct::platform::Platform& platform, duct::rhi::Device& device,
                         duct::rhi::PresentationTargetHandle primaryTarget, bool& closeRequested)
    -> duct::Result<void> {
    auto pollResult = platform.PollEvents();
    if (pollResult.IsErr()) {
        return duct::PropagateError(std::move(pollResult).TakeError(), "PollEvents");
    }

    for (const auto& event : platform.GetEvents()) {
        if (event.type == duct::platform::EventType::WindowClose) {
            closeRequested = true;
            continue;
        }
        if (event.type == duct::platform::EventType::WindowFramebufferResize) {
            const auto width = event.data.windowFramebufferResize.width;
            const auto height = event.data.windowFramebufferResize.height;
            if (width > 0U && height > 0U) {
                auto notify =
                    device.NotifyPresentationTargetExtentChanged(primaryTarget, width, height);
                if (notify.IsErr()) {
                    return duct::PropagateError(std::move(notify).TakeError(),
                                                "NotifyPresentationTargetExtentChanged");
                }
            }
        }
    }
    return duct::Result<void>::Ok();
}

auto UpdateRealModelFrameState(
    duct::ecs::World& world, duct::camera::CameraSystem& cameraSystem,
    duct::scene_renderer::RenderCameraSystem& renderCameraSystem,
    duct::scene_renderer::RenderLightingSystem& renderLightingSystem,
    duct::scene_renderer::RenderEnvironmentSystem& renderEnvironmentSystem,
    duct::scene_renderer::SceneRenderer& sceneRenderer, std::uint32_t renderWidth,
    std::uint32_t renderHeight) -> duct::Result<void> {
    if (renderWidth == 0U || renderHeight == 0U) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Real-model render resources have zero extent",
                                       duct::ErrorSubsystem::Rendering);
    }

    const float aspect = static_cast<float>(renderWidth) / static_cast<float>(renderHeight);
    world.SetSingleton<duct::scene::Viewport>(duct::scene::Viewport{aspect});
    cameraSystem.OnUpdate();
    renderCameraSystem.OnUpdate();
    renderLightingSystem.OnUpdate();
    renderEnvironmentSystem.OnUpdate();

    auto environmentDataResult = world.GetSingleton<duct::scene_renderer::RenderEnvironmentData>();
    if (environmentDataResult.IsErr()) {
        return duct::PropagateError(std::move(environmentDataResult).TakeError(),
                                    "GetSingleton(RenderEnvironmentData)");
    }
    auto environmentStatusResult =
        ValidateRealModelEnvironmentData(environmentDataResult.Unwrap().get());
    if (environmentStatusResult.IsErr()) {
        return environmentStatusResult;
    }

    auto updateResult = sceneRenderer.OnUpdate(duct::tests::rendering::ViewFromWorld(world),
                                               duct::tests::rendering::EmptyCulling());
    if (updateResult.IsErr()) {
        return duct::PropagateError(std::move(updateResult).TakeError(), "SceneRenderer::OnUpdate");
    }
    return duct::Result<void>::Ok();
}

auto RenderRealModelFrame(duct::rhi::Device& device,
                          duct::rhi::PresentationTargetHandle primaryTarget,
                          duct::ecs::World& world, duct::camera::CameraSystem& cameraSystem,
                          duct::scene_renderer::RenderCameraSystem& renderCameraSystem,
                          duct::scene_renderer::RenderLightingSystem& renderLightingSystem,
                          duct::scene_renderer::RenderEnvironmentSystem& renderEnvironmentSystem,
                          duct::scene_renderer::SceneRenderer& sceneRenderer,
                          std::span<const RealModelDrawPayload> drawPayloads,
                          ScenePresentationRenderResources& resources,
                          const RealModelRenderTarget* requestedTarget = nullptr,
                          bool enableMaterialEnvironmentLighting = true,
                          duct::gpu_runtime::MaterialRowHandle materialOverride = {})
    -> duct::Result<void> {
    auto beginResult = duct::tests::rendering::BeginPresentationFrame(device, primaryTarget);
    if (beginResult.IsErr()) {
        return PrefixError("BeginPresentationFrame", std::move(beginResult));
    }
    auto active = std::move(beginResult).Unwrap();

    gpu_runtime::IndexedVersionLease indexed;
    auto& gpu = *resources.gpu;
    auto abortWith = [&](std::string_view step, auto& result) -> duct::Result<void> {
        if (indexed.Group().IsValid())
            gpu.CancelIndexedVersion(std::move(indexed));
        auto failure = std::move(result).TakeError().WithContext(std::string(step));
        auto abort = device.AbortPresentationBatch(std::move(active.batch));
        if (abort.IsErr()) {
            failure = std::move(failure).WithRelated(
                std::move(abort).TakeError().WithContext("AbortPresentationBatch"));
        }
        return duct::Result<void>::Err(std::move(failure));
    };

    if (active.acquired.size() != 1U || active.acquired.front().target != primaryTarget) {
        auto invalidAcquire = duct::Result<void>::Err(
            ErrorCode::InvalidState,
            "Real-model frame requires exactly one acquired primary presentation target",
            duct::ErrorSubsystem::Rendering);
        return abortWith("BeginPresentationFrame", invalidAcquire);
    }
    const auto acquired = active.acquired.front();

    auto syncResult = SyncRealModelPresentationResources(device, acquired.info, resources);
    if (syncResult.IsErr()) {
        return abortWith("SyncRealModelPresentationResources", syncResult);
    }

    RealModelRenderTarget target;
    if (requestedTarget == nullptr) {
        target = MakeRealModelPresentationTarget(resources, acquired);
    } else {
        target = *requestedTarget;
    }

    auto stateResult = UpdateRealModelFrameState(world, cameraSystem, renderCameraSystem,
                                                 renderLightingSystem, renderEnvironmentSystem,
                                                 sceneRenderer, target.width, target.height);
    if (stateResult.IsErr()) {
        return abortWith("UpdateRealModelFrameState", stateResult);
    }

    auto viewDataResult = world.GetSingleton<duct::scene_renderer::RenderViewData>();
    if (viewDataResult.IsErr()) {
        return abortWith("GetSingleton(RenderViewData)", viewDataResult);
    }
    auto lightingDataResult = world.GetSingleton<duct::scene_renderer::RenderLightingData>();
    if (lightingDataResult.IsErr()) {
        return abortWith("GetSingleton(RenderLightingData)", lightingDataResult);
    }

    if (!resources.hasEnvironmentLighting) {
        auto missingEnvironment = duct::Result<void>::Err(
            ErrorCode::InvalidData, "Real-model frame has no resolved IBL environment binding",
            duct::ErrorSubsystem::Rendering);
        return abortWith("ResolveRealModelEnvironmentBinding", missingEnvironment);
    }

    const bool frameEnvironmentLighting =
        resources.hasEnvironmentLighting && enableMaterialEnvironmentLighting;
    auto frameUniformsResult = duct::render_pipeline_forward::BuildFrameUniforms(
        viewDataResult.Unwrap().get(), lightingDataResult.Unwrap().get(), frameEnvironmentLighting);
    if (frameUniformsResult.IsErr()) {
        return abortWith("BuildForwardFrameUniforms", frameUniformsResult);
    }
    const auto frameUniforms = frameUniformsResult.Unwrap();
    const std::uint32_t expectedEnvironmentFlag = frameEnvironmentLighting ? 1U : 0U;
    if (frameUniforms.environmentFlags[0] != expectedEnvironmentFlag) {
        auto invalidUniforms = duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model frame uniforms did not encode the requested environment lighting state",
            duct::ErrorSubsystem::Rendering);
        return abortWith("BuildForwardFrameUniforms", invalidUniforms);
    }
    auto frameBytes = std::as_bytes(std::span{&frameUniforms, 1});
    auto writeResult = device.WriteBuffer(resources.frameUBO, 0, frameBytes);
    if (writeResult.IsErr()) {
        return abortWith("WriteBuffer(frame UBO)", writeResult);
    }

    auto commandListResult = device.BeginCommandList();
    if (commandListResult.IsErr()) {
        return abortWith("BeginCommandList", commandListResult);
    }
    auto* commandList = commandListResult.Unwrap();

    auto recordBegin = commandList->Begin();
    if (recordBegin.IsErr()) {
        return abortWith("CommandList::Begin", recordBegin);
    }

    auto frame = device.GetFrameResourceContext();
    if (frame.IsErr())
        return abortWith("GetFrameResourceContext", frame);
    const auto& frameContext = frame.Unwrap();
    auto buffers = gpu.GetIndexedVersionBuffers(frameContext);
    if (buffers.IsErr())
        return abortWith("GetIndexedVersionBuffers", buffers);
    auto version = gpu.PrepareIndexedVersion(frameContext);
    if (version.IsErr())
        return abortWith("PrepareIndexedVersion", version);
    indexed = std::move(version).Unwrap();
    if (const auto& buffer = buffers.Unwrap(); buffer.hasDirtyRows) {
        auto copyRows = [&]() -> Result<void> {
            rhi::ResourceBarrierDesc barrier{.kind = rhi::ResourceBarrierKind::Buffer,
                                             .buffer = buffer.records,
                                             .before = buffer.recordsInitialized
                                                           ? rhi::ResourceState::ShaderRead
                                                           : rhi::ResourceState::Common,
                                             .after = rhi::ResourceState::CopyDst};
            DUCT_TRY(commandList->TransitionResources({&barrier, 1}));
            DUCT_TRY(gpu.EncodeIndexedCopies(indexed, *commandList));
            barrier.before = rhi::ResourceState::CopyDst;
            barrier.after = rhi::ResourceState::ShaderRead;
            return commandList->TransitionResources({&barrier, 1});
        }();
        if (copyRows.IsErr())
            return abortWith("Upload indexed material rows", copyRows);
    }

    duct::rhi::RenderingInfo renderingInfo;
    renderingInfo.colorAttachment.target = target.colorTarget;
    renderingInfo.colorAttachment.format = target.colorFormat;
    renderingInfo.colorAttachment.clearColor = {0.03F, 0.05F, 0.08F, 1.0F};
    renderingInfo.colorAttachment.finalState = target.colorFinalState;
    renderingInfo.renderWidth = target.width;
    renderingInfo.renderHeight = target.height;
    renderingInfo.hasDepth = true;
    renderingInfo.depthAttachment.target.kind = duct::rhi::RenderingAttachmentTargetKind::Texture;
    renderingInfo.depthAttachment.target.texture = target.depthTexture;
    renderingInfo.depthAttachment.format = resources.depthFormat;
    renderingInfo.depthAttachment.clearDepth = 1.0F;
    renderingInfo.depthAttachment.loadOp = duct::rhi::LoadOp::Clear;
    renderingInfo.depthAttachment.storeOp = duct::rhi::StoreOp::DontCare;
    renderingInfo.depthAttachment.finalState = duct::rhi::ResourceState::DepthWrite;

    auto renderBegin = commandList->BeginRendering(renderingInfo);
    if (renderBegin.IsErr()) {
        return abortWith("BeginRendering", renderBegin);
    }

    auto failInPass = [&abortWith, commandList](std::string_view step,
                                                auto& result) -> duct::Result<void> {
        (void)commandList->EndRendering();
        (void)commandList->End();
        return abortWith(step, result);
    };

    duct::rhi::Viewport viewport{
        0.0F, 0.0F, static_cast<float>(target.width), static_cast<float>(target.height),
        0.0F, 1.0F};
    auto viewportSet = commandList->SetViewport(viewport);
    if (viewportSet.IsErr()) {
        return failInPass("SetViewport", viewportSet);
    }

    duct::rhi::ScissorRect scissor{0, 0, target.width, target.height};
    auto scissorSet = commandList->SetScissor(scissor);
    if (scissorSet.IsErr()) {
        return failInPass("SetScissor", scissorSet);
    }

    auto frameBind =
        commandList->SetBindGroup(0, resources.pipelineLayout, resources.frameBindGroup);
    if (frameBind.IsErr()) {
        return failInPass("SetBindGroup(frame)", frameBind);
    }

    if (!resources.environmentBindGroup.IsValid()) {
        auto invalidEnvironment = duct::Result<void>::Err(
            ErrorCode::InvalidData, "Real-model scene environment bind group was not created",
            duct::ErrorSubsystem::Rendering);
        return failInPass("SetBindGroup(environment)", invalidEnvironment);
    }
    auto environmentBind =
        commandList->SetBindGroup(2, resources.pipelineLayout, resources.environmentBindGroup);
    if (environmentBind.IsErr()) {
        return failInPass("SetBindGroup(environment)", environmentBind);
    }

    if (!target.skyboxPipeline.IsValid()) {
        auto invalidSkybox = duct::Result<void>::Err(ErrorCode::InvalidData,
                                                     "Real-model skybox pipeline was not created",
                                                     duct::ErrorSubsystem::Rendering);
        return failInPass("SetPipeline(skybox)", invalidSkybox);
    }
    auto skyboxPipelineSet = commandList->SetPipeline(target.skyboxPipeline);
    if (skyboxPipelineSet.IsErr()) {
        return failInPass("SetPipeline(skybox)", skyboxPipelineSet);
    }

    auto skyboxDraw = commandList->Draw(3);
    if (skyboxDraw.IsErr()) {
        return failInPass("Draw(skybox)", skyboxDraw);
    }

    if (!target.scenePipeline.IsValid()) {
        auto invalidPipeline = duct::Result<void>::Err(ErrorCode::InvalidData,
                                                       "Real-model scene pipeline was not created",
                                                       duct::ErrorSubsystem::Rendering);
        return failInPass("SetPipeline(scene)", invalidPipeline);
    }
    auto pipelineSet = commandList->SetPipeline(target.scenePipeline);
    if (pipelineSet.IsErr()) {
        return failInPass("SetPipeline(scene)", pipelineSet);
    }

    auto bound = commandList->SetBindGroup(1, resources.pipelineLayout, indexed.Group());
    if (bound.IsErr())
        return failInPass("SetBindGroup(SceneResources)", bound);
    for (const auto& draw : drawPayloads) {
        auto vertexBufferSet = commandList->SetVertexBuffer(draw.vertexBuffer);
        if (vertexBufferSet.IsErr()) {
            return failInPass("SetVertexBuffer", vertexBufferSet);
        }

        auto indexBufferSet = commandList->SetIndexBuffer(draw.indexBuffer);
        if (indexBufferSet.IsErr()) {
            return failInPass("SetIndexBuffer", indexBufferSet);
        }

        const auto row = materialOverride.IsValid() ? materialOverride : draw.materialRow;
        DUCT_ASSERT(row.IsValid(), "Real-model draw requires an indexed material row");
        auto materialBind = commandList->SetVertexBufferAt(
            2, gpu.IndexedSelectorBuffer(), std::uint64_t{row.index} * sizeof(std::uint32_t));
        if (materialBind.IsErr())
            return failInPass("SetVertexBufferAt(material selector)", materialBind);

        auto modelBytes = std::as_bytes(std::span{&draw.model, 1});
        auto pushResult = commandList->PushConstants(
            resources.pipelineLayout, duct::rhi::ShaderStageMask::Vertex, 0, modelBytes);
        if (pushResult.IsErr()) {
            return failInPass("PushConstants(model)", pushResult);
        }

        auto drawResult =
            commandList->DrawIndexed(draw.indexCount, 1, draw.firstIndex, draw.vertexOffset);
        if (drawResult.IsErr()) {
            return failInPass("DrawIndexed", drawResult);
        }
    }

    auto renderEnd = commandList->EndRendering();
    if (renderEnd.IsErr()) {
        return abortWith("EndRendering", renderEnd);
    }

    if (target.colorTarget.kind == duct::rhi::RenderingAttachmentTargetKind::Texture) {
        auto failAfterPass = [&abortWith, commandList](std::string_view step,
                                                       auto& result) -> duct::Result<void> {
            (void)commandList->End();
            return abortWith(step, result);
        };

        duct::rhi::RenderingInfo presentInfo;
        presentInfo.colorAttachment.target.kind =
            duct::rhi::RenderingAttachmentTargetKind::PresentationTarget;
        presentInfo.colorAttachment.target.presentationTarget = acquired.target;
        presentInfo.colorAttachment.format = acquired.info.colorFormat;
        presentInfo.colorAttachment.clearColor = {0.0F, 0.0F, 0.0F, 1.0F};
        presentInfo.colorAttachment.loadOp = duct::rhi::LoadOp::Clear;
        presentInfo.colorAttachment.storeOp = duct::rhi::StoreOp::Store;
        presentInfo.colorAttachment.finalState = duct::rhi::ResourceState::Present;
        presentInfo.renderWidth = acquired.info.width;
        presentInfo.renderHeight = acquired.info.height;

        auto presentBegin = commandList->BeginRendering(presentInfo);
        if (presentBegin.IsErr()) {
            return failAfterPass("BeginRendering(presentation target clear)", presentBegin);
        }
        auto presentEnd = commandList->EndRendering();
        if (presentEnd.IsErr()) {
            return failAfterPass("EndRendering(presentation target clear)", presentEnd);
        }
    }

    auto recordEnd = commandList->End();
    if (recordEnd.IsErr()) {
        return abortWith("CommandList::End", recordEnd);
    }

    const auto beforeSubmit = device.GetLastSubmittedGpuProgress();
    auto submitResult = duct::tests::rendering::ConsumeSubmitAndPresentOutcome(
        device.SubmitAndPresent(std::move(active.batch), *commandList));
    const auto submitted = device.GetLastSubmittedGpuProgress();
    if (submitted > beforeSubmit) {
        DUCT_TRY(gpu.SubmitIndexedVersion(
            std::move(indexed),
            device.GraphicsRetirementToken(submitted, frameContext.frameSerial)));
    } else {
        gpu.CancelIndexedVersion(std::move(indexed));
    }
    if (submitResult.IsErr()) {
        return PrefixError("SubmitAndPresent", std::move(submitResult));
    }
    return duct::Result<void>::Ok();
}

auto ReadRealModelCaptureImage(duct::rhi::Device& device,
                               ScenePresentationRenderResources& resources)
    -> duct::Result<RealModelCaptureImage> {
    duct::rhi::BufferTextureCopyRegion readbackRegion;
    readbackRegion.bufferOffset = 0;
    readbackRegion.bufferRowLength = 0;
    readbackRegion.bufferImageHeight = 0;
    readbackRegion.subresource.mipLevel = 0;
    readbackRegion.subresource.arrayLayer = 0;
    readbackRegion.width = kRealModelCaptureWidth;
    readbackRegion.height = kRealModelCaptureHeight;
    readbackRegion.depth = 1;

    auto copyResult = device.CopyTextureToBuffer(resources.captureColorTexture,
                                                 resources.captureReadbackBuffer, readbackRegion);
    if (copyResult.IsErr()) {
        return duct::Result<RealModelCaptureImage>::Err(std::move(copyResult).TakeError());
    }

    RealModelCaptureImage image;
    image.width = kRealModelCaptureWidth;
    image.height = kRealModelCaptureHeight;
    image.pixels.assign(kRealModelCaptureByteCount, std::byte{0});
    auto readResult =
        device.ReadBuffer(resources.captureReadbackBuffer, 0, std::span<std::byte>(image.pixels));
    if (readResult.IsErr()) {
        return duct::Result<RealModelCaptureImage>::Err(std::move(readResult).TakeError());
    }
    return duct::Result<RealModelCaptureImage>::Ok(std::move(image));
}

[[maybe_unused]] auto ReadForwardViewportCapture(duct::rhi::Device& device,
                                                 const duct::render_runtime::Instance& runtime,
                                                 const duct::render::OutputId& outputId,
                                                 duct::render::Extent2D expectedExtent)
    -> duct::Result<RealModelCaptureImage> {
    const auto output = runtime.GetPersistentOutput(outputId);
    if (!output.has_value() || !output->texture.IsValid() ||
        output->extent.width != expectedExtent.width ||
        output->extent.height != expectedExtent.height ||
        output->format != duct::rhi::Format::R8G8B8A8_UNorm) {
        return duct::Result<RealModelCaptureImage>::Err(
            ErrorCode::InvalidData,
            "Forward real-model viewport output does not expose the required RGBA8 capture",
            duct::ErrorSubsystem::Rendering);
    }
    const auto viewport = output->texture;
    const auto width = output->extent.width;
    const auto height = output->extent.height;

    const std::size_t tightRowPitch =
        static_cast<std::size_t>(width) * kRealModelCaptureBytesPerPixel;
    const std::uint64_t rowAlignmentValue =
        device.GetFeatureProfile().limits.bufferCopyRowPitchAlignment;
    if (rowAlignmentValue == 0 ||
        rowAlignmentValue > static_cast<std::uint64_t>((std::numeric_limits<std::size_t>::max)())) {
        return duct::Result<RealModelCaptureImage>::Err(
            ErrorCode::InvalidData, "Forward real-model readback reported an invalid row alignment",
            duct::ErrorSubsystem::Rendering);
    }
    const auto rowAlignment = static_cast<std::size_t>(rowAlignmentValue);
    std::size_t copyRowPitch = 0;
    if (!duct::memory::CheckedAlignUp(tightRowPitch, rowAlignment, copyRowPitch) ||
        copyRowPitch % kRealModelCaptureBytesPerPixel != 0) {
        return duct::Result<RealModelCaptureImage>::Err(
            ErrorCode::InvalidData,
            "Forward real-model readback cannot represent the required aligned row pitch",
            duct::ErrorSubsystem::Rendering);
    }
    const std::size_t bufferRowLength = copyRowPitch / kRealModelCaptureBytesPerPixel;
    if (bufferRowLength > (std::numeric_limits<std::uint32_t>::max)()) {
        return duct::Result<RealModelCaptureImage>::Err(
            ErrorCode::InvalidData, "Forward real-model readback row length exceeds RHI limits",
            duct::ErrorSubsystem::Rendering);
    }
    std::size_t readbackByteCount = 0;
    if (!duct::memory::CheckedMul(copyRowPitch, static_cast<std::size_t>(height),
                                  readbackByteCount)) {
        return duct::Result<RealModelCaptureImage>::Err(
            ErrorCode::InvalidData, "Forward real-model readback buffer size overflow",
            duct::ErrorSubsystem::Rendering);
    }

    duct::rhi::BufferDesc readbackDesc;
    readbackDesc.size = readbackByteCount;
    readbackDesc.usage = duct::rhi::BufferUsage::TransferDst;
    readbackDesc.memoryUsage = duct::rhi::MemoryUsage::GpuToCpu;
    readbackDesc.debugName = "forward_real_model_viewport_readback";
    auto bufferResult = device.CreateBuffer(readbackDesc);
    if (bufferResult.IsErr()) {
        return duct::Result<RealModelCaptureImage>::Err(std::move(bufferResult).TakeError());
    }
    const auto readback = bufferResult.Unwrap();

    duct::rhi::BufferTextureCopyRegion region;
    region.bufferOffset = 0;
    region.bufferRowLength =
        copyRowPitch == tightRowPitch ? 0U : static_cast<std::uint32_t>(bufferRowLength);
    region.bufferImageHeight = 0;
    region.subresource.mipLevel = 0;
    region.subresource.arrayLayer = 0;
    region.width = width;
    region.height = height;
    region.depth = 1;
    auto copy = device.CopyTextureToBuffer(viewport, readback, region);
    if (copy.IsErr()) {
        device.DestroyBuffer(readback);
        return duct::Result<RealModelCaptureImage>::Err(std::move(copy).TakeError());
    }

    RealModelCaptureImage image;
    image.width = width;
    image.height = height;
    image.pixels.assign(tightRowPitch * height, std::byte{0});
    std::vector<std::byte> paddedPixels(readbackByteCount);
    auto read = device.ReadBuffer(readback, 0, std::span<std::byte>(paddedPixels));
    device.DestroyBuffer(readback);
    if (read.IsErr()) {
        return duct::Result<RealModelCaptureImage>::Err(std::move(read).TakeError());
    }
    for (std::size_t row = 0; row < height; ++row) {
        std::copy_n(paddedPixels.begin() + static_cast<std::ptrdiff_t>(row * copyRowPitch),
                    tightRowPitch,
                    image.pixels.begin() + static_cast<std::ptrdiff_t>(row * tightRowPitch));
    }
    return duct::Result<RealModelCaptureImage>::Ok(std::move(image));
}

[[maybe_unused]] auto RenderRealModelCaptureFrame(
    duct::rhi::Device& device, duct::rhi::PresentationTargetHandle primaryTarget,
    duct::ecs::World& world, duct::camera::CameraSystem& cameraSystem,
    duct::scene_renderer::RenderCameraSystem& renderCameraSystem,
    duct::scene_renderer::RenderLightingSystem& renderLightingSystem,
    duct::scene_renderer::RenderEnvironmentSystem& renderEnvironmentSystem,
    duct::scene_renderer::SceneRenderer& sceneRenderer,
    std::span<const RealModelDrawPayload> drawPayloads, ScenePresentationRenderResources& resources,
    bool enableMaterialEnvironmentLighting, duct::gpu_runtime::MaterialRowHandle materialOverride)
    -> duct::Result<RealModelCaptureImage> {
    auto captureResourcesResult = CreateRealModelCaptureResources(device, resources);
    if (captureResourcesResult.IsErr()) {
        return duct::Result<RealModelCaptureImage>::Err(
            std::move(captureResourcesResult).TakeError());
    }

    const auto captureTarget = MakeRealModelCaptureTarget(resources);
    auto renderResult = RenderRealModelFrame(
        device, primaryTarget, world, cameraSystem, renderCameraSystem, renderLightingSystem,
        renderEnvironmentSystem, sceneRenderer, drawPayloads, resources, &captureTarget,
        enableMaterialEnvironmentLighting, materialOverride);
    if (renderResult.IsErr()) {
        return duct::Result<RealModelCaptureImage>::Err(std::move(renderResult).TakeError());
    }

    device.WaitIdle();
    return ReadRealModelCaptureImage(device, resources);
}

[[maybe_unused]] auto
RenderRealModelFrames(duct::platform::Platform& platform, duct::rhi::Device& device,
                      duct::rhi::PresentationTargetHandle primaryTarget, duct::ecs::World& world,
                      duct::camera::CameraSystem& cameraSystem,
                      duct::scene_renderer::RenderCameraSystem& renderCameraSystem,
                      duct::scene_renderer::RenderLightingSystem& renderLightingSystem,
                      duct::scene_renderer::RenderEnvironmentSystem& renderEnvironmentSystem,
                      duct::scene_renderer::SceneRenderer& sceneRenderer,
                      std::span<const RealModelDrawPayload> drawPayloads,
                      ScenePresentationRenderResources& resources) -> duct::Result<void> {
    const int targetFrames = ReadEnvInt("DUCT_REAL_MODEL_RENDER_FRAMES", 3, 1, 60000);
    const int holdMs = ReadEnvInt("DUCT_REAL_MODEL_HOLD_MS", 0, 0, 600000);

    std::printf("[INFO] Presenting DamagedHelmet for %d frame(s) at %ux%u. "
                "Set DUCT_REAL_MODEL_HOLD_MS to keep the window open.\n",
                targetFrames, resources.renderWidth, resources.renderHeight);

    for (int frameIndex = 0; frameIndex < targetFrames; ++frameIndex) {
        bool closeRequested = false;
        auto eventsResult = PumpRealModelEvents(platform, device, primaryTarget, closeRequested);
        if (eventsResult.IsErr()) {
            return eventsResult;
        }
        if (closeRequested) {
            return duct::Result<void>::Err(
                ErrorCode::Unknown, "Window closed before real-model visual frames completed",
                duct::ErrorSubsystem::Rendering);
        }

        auto frameResult = RenderRealModelFrame(
            device, primaryTarget, world, cameraSystem, renderCameraSystem, renderLightingSystem,
            renderEnvironmentSystem, sceneRenderer, drawPayloads, resources);
        if (frameResult.IsErr()) {
            return frameResult;
        }
    }

    if (holdMs <= 0) {
        return duct::Result<void>::Ok();
    }

    std::printf("[INFO] Holding real-model window for %d ms; close the window to end early.\n",
                holdMs);
    const auto start = std::chrono::steady_clock::now();
    while (true) {
        bool closeRequested = false;
        auto eventsResult = PumpRealModelEvents(platform, device, primaryTarget, closeRequested);
        if (eventsResult.IsErr()) {
            return eventsResult;
        }
        if (closeRequested) {
            return duct::Result<void>::Ok();
        }

        auto frameResult = RenderRealModelFrame(
            device, primaryTarget, world, cameraSystem, renderCameraSystem, renderLightingSystem,
            renderEnvironmentSystem, sceneRenderer, drawPayloads, resources);
        if (frameResult.IsErr()) {
            return frameResult;
        }

        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now() - start)
                                   .count();
        if (elapsedMs >= holdMs) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    return duct::Result<void>::Ok();
}

} // namespace duct::tests::rendering::real_model_fixture
