#include "real_model_fixture.h"

#include "engine/rendering/pipelines/forward/forward_material_bindings.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"

namespace duct::tests::rendering::real_model_fixture {

void ScenePresentationRenderResources::Destroy() noexcept {
    if (device == nullptr) {
        return;
    }

    environmentBindGroup.Reset();
    if (frameBindGroup.IsValid()) {
        device->FreeBindGroup(frameBindGroup);
        frameBindGroup.Reset();
    }
    if (frameUBO.IsValid()) {
        device->DestroyBuffer(frameUBO);
        frameUBO.Reset();
    }
    if (irradianceUBO.IsValid()) {
        device->DestroyBuffer(irradianceUBO);
        irradianceUBO.Reset();
    }
    if (frameSampler.IsValid()) {
        device->DestroySampler(frameSampler);
        frameSampler.Reset();
    }
    if (captureReadbackBuffer.IsValid()) {
        device->DestroyBuffer(captureReadbackBuffer);
        captureReadbackBuffer.Reset();
    }
    if (captureDepthTexture.IsValid()) {
        device->DestroyTexture(captureDepthTexture);
        captureDepthTexture.Reset();
    }
    if (captureColorTexture.IsValid()) {
        device->DestroyTexture(captureColorTexture);
        captureColorTexture.Reset();
    }
    if (depthTexture.IsValid()) {
        device->DestroyTexture(depthTexture);
        depthTexture.Reset();
    }
    if (captureSkyboxPipeline.IsValid()) {
        device->DestroyGraphicsPipeline(captureSkyboxPipeline);
        captureSkyboxPipeline.Reset();
    }
    if (skyboxPipeline.IsValid()) {
        device->DestroyGraphicsPipeline(skyboxPipeline);
        skyboxPipeline.Reset();
    }
    if (capturePipeline.IsValid()) {
        device->DestroyGraphicsPipeline(capturePipeline);
        capturePipeline.Reset();
    }
    if (pipeline.IsValid()) {
        device->DestroyGraphicsPipeline(pipeline);
        pipeline.Reset();
    }
    if (pipelineLayout.IsValid()) {
        device->DestroyPipelineLayout(pipelineLayout);
        pipelineLayout.Reset();
    }
    if (materialBindGroupLayout.IsValid()) {
        device->DestroyBindGroupLayout(materialBindGroupLayout);
        materialBindGroupLayout.Reset();
    }
    if (environmentBindGroupLayout.IsValid()) {
        device->DestroyBindGroupLayout(environmentBindGroupLayout);
        environmentBindGroupLayout.Reset();
    }
    if (frameBindGroupLayout.IsValid()) {
        device->DestroyBindGroupLayout(frameBindGroupLayout);
        frameBindGroupLayout.Reset();
    }
    if (fragShader.IsValid()) {
        device->DestroyShaderModule(fragShader);
        fragShader.Reset();
    }
    if (skyboxFragShader.IsValid()) {
        device->DestroyShaderModule(skyboxFragShader);
        skyboxFragShader.Reset();
    }
    if (vertShader.IsValid()) {
        device->DestroyShaderModule(vertShader);
        vertShader.Reset();
    }
    if (skyboxVertShader.IsValid()) {
        device->DestroyShaderModule(skyboxVertShader);
        skyboxVertShader.Reset();
    }

    device = nullptr;
}

auto ReadBinaryFileBytes(const std::filesystem::path& path)
    -> duct::Result<std::vector<std::byte>> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return duct::Result<std::vector<std::byte>>::Err(ErrorCode::FileNotFound,
                                                         "Failed to open: " + path.string(),
                                                         duct::ErrorSubsystem::Rendering);
    }

    const auto size = file.tellg();
    if (size <= 0) {
        return duct::Result<std::vector<std::byte>>::Err(ErrorCode::FileCorrupted,
                                                         "Empty binary file: " + path.string(),
                                                         duct::ErrorSubsystem::Rendering);
    }

    file.seekg(0, std::ios::beg);
    std::vector<std::byte> buffer(static_cast<std::size_t>(size));
    if (!file.read(reinterpret_cast<char*>(buffer.data()), size)) {
        return duct::Result<std::vector<std::byte>>::Err(ErrorCode::FileCorrupted,
                                                         "Failed to read: " + path.string(),
                                                         duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<std::vector<std::byte>>::Ok(std::move(buffer));
}

auto LoadSceneShader(duct::rhi::Device& device, const char* relativePath,
                     duct::rhi::ShaderStage stage, const char* debugName)
    -> duct::Result<duct::rhi::ShaderHandle> {
    const std::filesystem::path shaderDir{DUCT_SHADER_DIR};
    if (shaderDir.empty()) {
        return duct::Result<duct::rhi::ShaderHandle>::Err(
            ErrorCode::InvalidPath, "DUCT_SHADER_DIR is not defined for real-model visual render",
            duct::ErrorSubsystem::Rendering);
    }

    auto spirvResult = ReadBinaryFileBytes(shaderDir / "compiled" / relativePath);
    if (spirvResult.IsErr()) {
        return duct::Result<duct::rhi::ShaderHandle>::Err(std::move(spirvResult).TakeError());
    }

    auto spirv = std::move(spirvResult).Unwrap();
    duct::rhi::ShaderModuleDesc desc;
    desc.format = duct::rhi::ShaderBytecodeFormat::Spirv;
    desc.stage = stage;
    desc.bytecode = std::span<const std::byte>(spirv);
    desc.debugName = debugName;
    return device.CreateShaderModule(desc);
}

[[nodiscard, maybe_unused]] auto CreateRealModelMaterialOverride(
    duct::rhi::Device& device, duct::gpu_runtime::Runtime& gpuRuntime,
    duct::rhi::BindGroupLayoutHandle materialBindGroupLayout,
    const duct::resource::MaterialResource& material,
    const duct::render_residency::TextureRecord& albedoTexture,
    const duct::render_residency::TextureRecord& normalTexture,
    const duct::render_residency::TextureRecord& metallicRoughnessTexture,
    const duct::render_residency::TextureRecord& emissiveTexture,
    const duct::render_residency::TextureRecord& occlusionTexture,
    const std::array<duct::rhi::SamplerHandle, 5>& samplers, float roughnessFactor,
    const char* debugName) -> duct::Result<RealModelMaterialOverride> {
    RealModelMaterialOverride materialOverride(device);

    RealModelMaterialUniforms uniforms{
        .baseColorFactor = material.GetBaseColorFactor(),
        .emissiveAndNormalScale = {material.GetEmissiveFactor().x, material.GetEmissiveFactor().y,
                                   material.GetEmissiveFactor().z, material.GetNormalScale()},
        .metallicRoughnessPadding = {material.GetMetallicFactor(), roughnessFactor,
                                     material.GetOcclusionStrength(),
                                     normalTexture.format == duct::rhi::Format::BC5_UNorm ? 1.F
                                                                                          : 0.F},
        .alphaParams = {material.GetAlphaCutoff(), static_cast<float>(material.GetAlphaMode()), 0,
                        0},
    };

    for (const auto& entry : material.TextureRefs()) {
        const auto& t = entry.binding->sampling.transform;
        const float c = std::cos(t.rotation);
        const float s = std::sin(t.rotation);
        const auto row = static_cast<std::size_t>(entry.slot) * 2;
        uniforms.uvRows[row] = {c * t.scale.x, -s * t.scale.y, t.offset.x,
                                entry.binding->sampling.texCoord == 1 ? 1.0F : 0.0F};
        uniforms.uvRows[row + 1] = {s * t.scale.x, c * t.scale.y, t.offset.y, 0};
    }

    duct::rhi::BufferDesc uboDesc;
    uboDesc.size = sizeof(RealModelMaterialUniforms);
    uboDesc.usage = duct::rhi::BufferUsage::Uniform;
    uboDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    uboDesc.debugName = debugName;

    auto uboResult = device.CreateBuffer(uboDesc);
    if (uboResult.IsErr()) {
        return duct::Result<RealModelMaterialOverride>::Err(std::move(uboResult).TakeError());
    }
    materialOverride.materialUBO = uboResult.Unwrap();

    duct::gpu_runtime::BufferUploadRequest upload;
    upload.dst = materialOverride.materialUBO;
    upload.data = std::as_bytes(std::span{&uniforms, 1});
    auto uploadResult = gpuRuntime.UploadBuffer(upload);
    if (uploadResult.IsErr()) {
        return duct::Result<RealModelMaterialOverride>::Err(std::move(uploadResult).TakeError());
    }
    auto consumeResult = gpuRuntime.ConsumeUpload(uploadResult.Unwrap());
    if (consumeResult.IsErr()) {
        return duct::Result<RealModelMaterialOverride>::Err(std::move(consumeResult).TakeError());
    }

    auto bindGroupResult = device.AllocateBindGroup(materialBindGroupLayout);
    if (bindGroupResult.IsErr()) {
        return duct::Result<RealModelMaterialOverride>::Err(std::move(bindGroupResult).TakeError());
    }
    materialOverride.bindGroup = bindGroupResult.Unwrap();

    std::array<duct::rhi::BindGroupWrite, 6> writes{{
        duct::rhi::BindGroupWrite{
            .bindGroup = materialOverride.bindGroup,
            .binding = 0,
            .type = duct::rhi::BindingType::UniformBuffer,
            .buffer =
                duct::rhi::BufferBinding{
                    .buffer = materialOverride.materialUBO,
                    .offset = 0,
                    .range = sizeof(RealModelMaterialUniforms),
                },
        },
        duct::rhi::BindGroupWrite{
            .bindGroup = materialOverride.bindGroup,
            .binding = 1,
            .type = duct::rhi::BindingType::CombinedImageSampler,
            .image = duct::rhi::CombinedImageSamplerBinding{.texture = albedoTexture.texture,
                                                            .sampler = samplers[0]},
        },
        duct::rhi::BindGroupWrite{
            .bindGroup = materialOverride.bindGroup,
            .binding = 2,
            .type = duct::rhi::BindingType::CombinedImageSampler,
            .image = duct::rhi::CombinedImageSamplerBinding{.texture = normalTexture.texture,
                                                            .sampler = samplers[1]},
        },
        duct::rhi::BindGroupWrite{
            .bindGroup = materialOverride.bindGroup,
            .binding = 3,
            .type = duct::rhi::BindingType::CombinedImageSampler,
            .image =
                duct::rhi::CombinedImageSamplerBinding{.texture = metallicRoughnessTexture.texture,
                                                       .sampler = samplers[2]},
        },
        duct::rhi::BindGroupWrite{
            .bindGroup = materialOverride.bindGroup,
            .binding = 4,
            .type = duct::rhi::BindingType::CombinedImageSampler,
            .image = duct::rhi::CombinedImageSamplerBinding{.texture = emissiveTexture.texture,
                                                            .sampler = samplers[3]},
        },
        duct::rhi::BindGroupWrite{
            .bindGroup = materialOverride.bindGroup,
            .binding = 5,
            .type = duct::rhi::BindingType::CombinedImageSampler,
            .image = duct::rhi::CombinedImageSamplerBinding{.texture = occlusionTexture.texture,
                                                            .sampler = samplers[4]},
        },
    }};

    auto updateResult = device.UpdateBindGroup(writes);
    if (updateResult.IsErr()) {
        return duct::Result<RealModelMaterialOverride>::Err(std::move(updateResult).TakeError());
    }

    return duct::Result<RealModelMaterialOverride>::Ok(std::move(materialOverride));
}

auto ValidateRealModelEnvironmentData(const duct::scene_renderer::RenderEnvironmentData& data)
    -> duct::Result<void> {
    using duct::scene_renderer::RenderEnvironmentStatus;

    if (data.status == RenderEnvironmentStatus::Valid && data.hasEnvironment) {
        return duct::Result<void>::Ok();
    }

    if (data.status == RenderEnvironmentStatus::NoEnvironment) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model IBL validation requires an active EnvironmentComponent",
            duct::ErrorSubsystem::Rendering);
    }
    if (data.status == RenderEnvironmentStatus::MultipleActiveEnvironments) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model IBL validation found multiple active EnvironmentComponent instances",
            duct::ErrorSubsystem::Rendering);
    }
    if (data.status == RenderEnvironmentStatus::NullEnvironmentRef) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model IBL validation found an active null environment reference",
            duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<void>::Err(ErrorCode::InvalidData,
                                   "Real-model IBL validation environment status is inconsistent",
                                   duct::ErrorSubsystem::Rendering);
}

[[maybe_unused]] auto ResolveRealModelEnvironmentBinding(
    const duct::scene_renderer::RenderEnvironmentData& environmentData,
    const duct::resource::AssetRegistry& assetRegistry, duct::resource::Registry& registry,
    duct::render_residency::Manager& residency, ScenePresentationRenderResources& resources)
    -> duct::Result<void> {
    auto statusResult = ValidateRealModelEnvironmentData(environmentData);
    if (statusResult.IsErr()) {
        return statusResult;
    }
    auto environmentHandleResult =
        duct::scene_renderer::FindLoadedResourceRef<duct::resource::EnvironmentResource>(
            environmentData.environment, assetRegistry, registry);
    if (environmentHandleResult.IsErr()) {
        return duct::PropagateError(std::move(environmentHandleResult).TakeError(),
                                    "Real-model environment resource resolve failed");
    }
    auto environmentHandle = environmentHandleResult.Unwrap();
    auto environmentResult = registry.Get(environmentHandle);
    if (environmentResult.IsErr()) {
        return duct::PropagateError(std::move(environmentResult).TakeError(),
                                    "Real-model environment resource lookup failed");
    }
    const auto& environment = environmentResult.Unwrap().get();
    if (environment.GetPrefilterMipLevels() <= 1U) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model environment resource must contain a prefilter mip chain",
            duct::ErrorSubsystem::Rendering);
    }
    if (environment.GetMaxPrefilterLod() <= 0.0F) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model environment resource must expose maxPrefilterLod > 0",
            duct::ErrorSubsystem::Rendering);
    }

    duct::resource::Ref<duct::resource::TextureResource> brdfLutRef;
    brdfLutRef.assetId = duct::scene_renderer::kBrdfLutAssetId;
    auto brdfHandleResult =
        duct::scene_renderer::FindLoadedResourceRef<duct::resource::TextureResource>(
            brdfLutRef, assetRegistry, registry);
    if (brdfHandleResult.IsErr()) {
        return duct::PropagateError(std::move(brdfHandleResult).TakeError(),
                                    "Real-model BRDF LUT resource resolve failed");
    }
    auto brdfHandle = brdfHandleResult.Unwrap();
    auto brdfResult = registry.Get(brdfHandle);
    if (brdfResult.IsErr()) {
        return duct::PropagateError(std::move(brdfResult).TakeError(),
                                    "Real-model BRDF LUT resource lookup failed");
    }

    auto brdfGpuResult =
        residency.GetOrUploadTexture(brdfHandle, brdfResult.Unwrap(),
                                     duct::render_residency::TexturePolicy{

                                         .colorSpace = duct::resource::MaterialColorSpace::Data,
                                     });
    if (brdfGpuResult.IsErr()) {
        return duct::PropagateError(std::move(brdfGpuResult).TakeError(),
                                    "Real-model BRDF LUT GPU upload failed");
    }

    auto environmentGpuResult =
        residency.GetOrUploadEnvironment(environmentHandle, environment, brdfGpuResult.Unwrap());
    if (environmentGpuResult.IsErr()) {
        return duct::PropagateError(std::move(environmentGpuResult).TakeError(),
                                    "Real-model environment GPU upload failed");
    }

    const auto& entry = environmentGpuResult.Unwrap().get();
    if (!entry.bindGroup.IsValid()) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Real-model environment bind group is invalid",
                                       duct::ErrorSubsystem::Rendering);
    }
    if (entry.maxPrefilterLod <= 0.0F) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Real-model environment bind group is inert",
                                       duct::ErrorSubsystem::Rendering);
    }
    if (entry.maxPrefilterLod < environment.GetMaxPrefilterLod()) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model environment prefilter sampler LOD does not cover the resource mip chain",
            duct::ErrorSubsystem::Rendering);
    }

    resources.environmentBindGroup = entry.bindGroup;
    resources.hasEnvironmentLighting = true;
    resources.environmentMaxPrefilterLod = entry.maxPrefilterLod;
    resources.environmentPrefilterMipLevels = environment.GetPrefilterMipLevels();
    return duct::Result<void>::Ok();
}

[[maybe_unused]] auto
CreateRealModelRenderResources(duct::rhi::Device& device,
                               duct::rhi::PresentationTargetHandle primaryTarget,
                               ScenePresentationRenderResources& resources) -> duct::Result<void> {
    auto targetInfoResult = device.GetPresentationTargetInfo(primaryTarget);
    if (targetInfoResult.IsErr()) {
        return duct::Result<void>::Err(std::move(targetInfoResult).TakeError());
    }
    const auto targetInfo = targetInfoResult.Unwrap();
    resources.renderWidth = targetInfo.width;
    resources.renderHeight = targetInfo.height;
    resources.presentationFormat = targetInfo.colorFormat;

    resources.depthFormat = device.GetPreferredDepthFormat();
    if (resources.depthFormat == duct::rhi::Format::Undefined ||
        !device.IsDepthFormatSupported(resources.depthFormat)) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "No supported depth format for real-model visual render",
                                       duct::ErrorSubsystem::Rendering);
    }

    DUCT_TRY_ASSIGN(auto library, shader::Library::LoadFromPackageRoot(DUCT_SHADER_DIR));
    const shader::VariantKey key{{"scene_renderer.forward"}, "standard_pbr", {"main"}};
    constexpr auto backend = rhi::Backend::Vulkan;
    DUCT_TRY_ASSIGN(auto vertex, library.FindVariantStage(key, shader::Stage::Vertex, backend));
    DUCT_TRY_ASSIGN(auto fragment, library.FindVariantStage(key, shader::Stage::Fragment, backend));
    DUCT_TRY_ASSIGN(resources.vertShader, render_pipeline_forward::LoadShaderModule(
                                              device, vertex, "real_model_scene_vert"));
    DUCT_TRY_ASSIGN(resources.fragShader, render_pipeline_forward::LoadShaderModule(
                                              device, fragment, "real_model_scene_frag"));

    auto skyboxVertResult =
        LoadSceneShader(device, "scene_renderer/sky/skybox.vert.spv",
                        duct::rhi::ShaderStage::Vertex, "real_model_skybox_vert");
    if (skyboxVertResult.IsErr()) {
        return duct::Result<void>::Err(std::move(skyboxVertResult).TakeError());
    }
    resources.skyboxVertShader = skyboxVertResult.Unwrap();

    auto skyboxFragResult =
        LoadSceneShader(device, "scene_renderer/sky/skybox.frag.spv",
                        duct::rhi::ShaderStage::Fragment, "real_model_skybox_frag");
    if (skyboxFragResult.IsErr()) {
        return duct::Result<void>::Err(std::move(skyboxFragResult).TakeError());
    }
    resources.skyboxFragShader = skyboxFragResult.Unwrap();

    auto reflection = vertex.reflection;
    render_pipeline_forward::MergeShaderReflection(reflection, fragment.reflection);
    const auto layout = shader::BuildPipelineLayoutDescriptor(reflection);
    DUCT_TRY_ASSIGN(const auto frame, render_pipeline_forward::FindLayoutGroup(layout, "Frame"));
    DUCT_TRY_ASSIGN(resources.frameBindGroupLayout,
                    render_pipeline_forward::CreateBindGroupLayout(
                        device, *frame, "real_model_scene_frame_layout"));

    {
        std::array<duct::rhi::BindGroupLayoutEntry, 6> bindings{{
            {0, duct::rhi::BindingType::UniformBuffer, duct::rhi::ShaderStageMask::Fragment},
            {1, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
            {2, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
            {3, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
            {4, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
            {5, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
        }};
        duct::rhi::BindGroupLayoutDesc desc;
        desc.bindings = bindings;
        desc.debugName = "real_model_scene_material_layout";
        auto layoutResult = device.CreateBindGroupLayout(desc);
        if (layoutResult.IsErr()) {
            return duct::Result<void>::Err(std::move(layoutResult).TakeError());
        }
        resources.materialBindGroupLayout = layoutResult.Unwrap();
    }

    {
        auto layoutResult =
            duct::render_residency::Manager::CreateEnvironmentBindGroupLayout(device);
        if (layoutResult.IsErr()) {
            return duct::Result<void>::Err(std::move(layoutResult).TakeError());
        }
        resources.environmentBindGroupLayout = layoutResult.Unwrap();
    }

    std::array<duct::rhi::BindGroupLayoutHandle, 3> bindGroupLayouts{
        resources.frameBindGroupLayout, resources.materialBindGroupLayout,
        resources.environmentBindGroupLayout};
    duct::rhi::PushConstantRange pushConstantRange;
    pushConstantRange.stages = duct::rhi::ShaderStageMask::Vertex;
    pushConstantRange.offset = 0;
    pushConstantRange.size = 64;
    std::array<duct::rhi::PushConstantRange, 1> pushConstantRanges{pushConstantRange};

    duct::rhi::PipelineLayoutDesc pipelineLayoutDesc;
    pipelineLayoutDesc.bindGroupLayouts = bindGroupLayouts;
    pipelineLayoutDesc.pushConstantRanges = pushConstantRanges;
    pipelineLayoutDesc.debugName = "real_model_scene_pipeline_layout";
    auto pipelineLayoutResult = device.CreatePipelineLayout(pipelineLayoutDesc);
    if (pipelineLayoutResult.IsErr()) {
        return duct::Result<void>::Err(std::move(pipelineLayoutResult).TakeError());
    }
    resources.pipelineLayout = pipelineLayoutResult.Unwrap();

    duct::rhi::TextureDesc depthDesc;
    depthDesc.width = resources.renderWidth;
    depthDesc.height = resources.renderHeight;
    depthDesc.format = resources.depthFormat;
    depthDesc.usage = duct::rhi::TextureUsage::DepthStencilAttachment;
    depthDesc.debugName = "real_model_scene_depth";
    auto depthResult = device.CreateTexture(depthDesc);
    if (depthResult.IsErr()) {
        return duct::Result<void>::Err(std::move(depthResult).TakeError());
    }
    resources.depthTexture = depthResult.Unwrap();

    std::array<duct::rhi::VertexAttributeDesc, 6> attrs{{
        {.location = 0, .format = duct::rhi::VertexFormat::Float32x3, .offset = 0},
        {.location = 1, .format = duct::rhi::VertexFormat::Float32x3, .offset = 12},
        {.location = 2, .format = duct::rhi::VertexFormat::Float32x2, .offset = 24},
        {.location = 3, .format = duct::rhi::VertexFormat::Float32x4, .offset = 32},
        {.location = 4, .format = duct::rhi::VertexFormat::Float32x2, .offset = 48},
        {.location = 5, .format = duct::rhi::VertexFormat::Float32x4, .offset = 56},
    }};
    duct::rhi::VertexBufferLayoutDesc vertexLayout{
        .binding = 0,
        .stride = static_cast<std::uint32_t>(sizeof(duct::resource::StaticMeshVertex)),
        .attributes = std::span<const duct::rhi::VertexAttributeDesc>(attrs),
    };

    duct::rhi::GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = resources.vertShader;
    pipelineDesc.fragmentShader = resources.fragShader;
    pipelineDesc.pipelineLayout = resources.pipelineLayout;
    pipelineDesc.colorAttachmentFormat = resources.presentationFormat;
    pipelineDesc.topology = duct::rhi::PrimitiveTopology::TriangleList;
    pipelineDesc.vertexBuffers =
        std::span<const duct::rhi::VertexBufferLayoutDesc>(&vertexLayout, 1);
    pipelineDesc.depthStencil.depthTestEnable = true;
    pipelineDesc.depthStencil.depthWriteEnable = true;
    pipelineDesc.depthStencil.depthCompareOp = duct::rhi::CompareOp::Less;
    pipelineDesc.depthStencil.depthAttachmentFormat = resources.depthFormat;
    pipelineDesc.debugName = "real_model_scene_pipeline";
    auto pipelineResult = device.CreateGraphicsPipeline(pipelineDesc);
    if (pipelineResult.IsErr()) {
        return duct::Result<void>::Err(std::move(pipelineResult).TakeError());
    }
    resources.pipeline = pipelineResult.Unwrap();

    auto capturePipelineDesc = pipelineDesc;
    capturePipelineDesc.colorAttachmentFormat = kRealModelCaptureFormat;
    capturePipelineDesc.debugName = "real_model_capture_scene_pipeline";
    auto capturePipelineResult = device.CreateGraphicsPipeline(capturePipelineDesc);
    if (capturePipelineResult.IsErr()) {
        return duct::Result<void>::Err(std::move(capturePipelineResult).TakeError());
    }
    resources.capturePipeline = capturePipelineResult.Unwrap();

    duct::rhi::GraphicsPipelineDesc skyboxDesc;
    skyboxDesc.vertexShader = resources.skyboxVertShader;
    skyboxDesc.fragmentShader = resources.skyboxFragShader;
    skyboxDesc.pipelineLayout = resources.pipelineLayout;
    skyboxDesc.colorAttachmentFormat = resources.presentationFormat;
    skyboxDesc.topology = duct::rhi::PrimitiveTopology::TriangleList;
    skyboxDesc.depthStencil.depthAttachmentFormat = resources.depthFormat;
    skyboxDesc.debugName = "real_model_skybox_pipeline";
    auto skyboxPipelineResult = device.CreateGraphicsPipeline(skyboxDesc);
    if (skyboxPipelineResult.IsErr()) {
        return duct::Result<void>::Err(std::move(skyboxPipelineResult).TakeError());
    }
    resources.skyboxPipeline = skyboxPipelineResult.Unwrap();

    auto captureSkyboxDesc = skyboxDesc;
    captureSkyboxDesc.colorAttachmentFormat = kRealModelCaptureFormat;
    captureSkyboxDesc.debugName = "real_model_capture_skybox_pipeline";
    auto captureSkyboxPipelineResult = device.CreateGraphicsPipeline(captureSkyboxDesc);
    if (captureSkyboxPipelineResult.IsErr()) {
        return duct::Result<void>::Err(std::move(captureSkyboxPipelineResult).TakeError());
    }
    resources.captureSkyboxPipeline = captureSkyboxPipelineResult.Unwrap();

    return duct::Result<void>::Ok();
}

auto PrepareRealModelFrameBindings(rhi::Device& device, render_residency::Manager& residency,
                                   ScenePresentationRenderResources& resources) -> Result<void> {
    using render_pipeline_forward::FrameUniforms;
    using render_pipeline_forward::IrradianceSetUniforms;
    DUCT_TRY_ASSIGN(resources.frameUBO,
                    device.CreateBuffer({.size = sizeof(FrameUniforms),
                                         .usage = rhi::BufferUsage::Uniform,
                                         .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                         .debugName = "real_model_scene_frame_ubo"}));
    DUCT_TRY_ASSIGN(resources.irradianceUBO,
                    device.CreateBuffer({.size = sizeof(IrradianceSetUniforms),
                                         .usage = rhi::BufferUsage::Uniform,
                                         .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                         .debugName = "real_model_scene_irradiance_ubo"}));
    const IrradianceSetUniforms noProbes{};
    DUCT_TRY(
        device.WriteBuffer(resources.irradianceUBO, 0, std::as_bytes(std::span{&noProbes, 1})));
    DUCT_TRY_ASSIGN(resources.frameSampler, device.CreateSampler({}));
    DUCT_TRY_ASSIGN(const auto energy, residency.GetIrradianceFallbackTexture(false));
    DUCT_TRY_ASSIGN(const auto geometry, residency.GetIrradianceFallbackTexture(true));
    DUCT_TRY_ASSIGN(const auto white,
                    render_pipeline_forward::GetStandardPBRWhiteTexture(residency, nullptr));
    DUCT_TRY_ASSIGN(resources.frameBindGroup,
                    device.AllocateBindGroup(resources.frameBindGroupLayout));
    const auto sampled = [&](std::uint32_t slot, rhi::TextureHandle texture) {
        return rhi::BindGroupWrite{
            .bindGroup = resources.frameBindGroup,
            .binding = slot,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = {.texture = texture, .sampler = resources.frameSampler}};
    };
    const std::array writes{
        rhi::BindGroupWrite{
            .bindGroup = resources.frameBindGroup,
            .binding = 0,
            .type = rhi::BindingType::UniformBuffer,
            .buffer = {.buffer = resources.frameUBO, .range = sizeof(FrameUniforms)}},
        rhi::BindGroupWrite{
            .bindGroup = resources.frameBindGroup,
            .binding = 1,
            .type = rhi::BindingType::UniformBuffer,
            .buffer = {.buffer = resources.irradianceUBO, .range = sizeof(IrradianceSetUniforms)}},
        sampled(2, energy.get().texture),
        sampled(3, geometry.get().texture),
        sampled(4, energy.get().texture),
        sampled(7, white.get().texture),
        sampled(8, energy.get().texture),
    };
    return device.UpdateBindGroup(writes);
}

auto SyncRealModelPresentationResources(duct::rhi::Device& device,
                                        const duct::rhi::PresentationTargetInfo& targetInfo,
                                        ScenePresentationRenderResources& resources)
    -> duct::Result<void> {
    const auto width = targetInfo.width;
    const auto height = targetInfo.height;
    if (width == 0U || height == 0U) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Real-model presentation target extent is zero",
                                       duct::ErrorSubsystem::Rendering);
    }
    if (targetInfo.colorFormat != resources.presentationFormat) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model presentation format changed; full pipeline recreation is required",
            duct::ErrorSubsystem::Rendering);
    }
    if (resources.depthTexture.IsValid() && resources.renderWidth == width &&
        resources.renderHeight == height) {
        return duct::Result<void>::Ok();
    }

    if (resources.depthTexture.IsValid()) {
        device.WaitIdle();
        device.DestroyTexture(resources.depthTexture);
        resources.depthTexture.Reset();
    }
    resources.renderWidth = width;
    resources.renderHeight = height;

    duct::rhi::TextureDesc depthDesc;
    depthDesc.width = resources.renderWidth;
    depthDesc.height = resources.renderHeight;
    depthDesc.format = resources.depthFormat;
    depthDesc.usage = duct::rhi::TextureUsage::DepthStencilAttachment;
    depthDesc.debugName = "real_model_scene_depth";
    auto depthResult = device.CreateTexture(depthDesc);
    if (depthResult.IsErr()) {
        return duct::Result<void>::Err(std::move(depthResult).TakeError());
    }
    resources.depthTexture = depthResult.Unwrap();
    return duct::Result<void>::Ok();
}

void DestroyRealModelCaptureResources(duct::rhi::Device& device,
                                      ScenePresentationRenderResources& resources) noexcept {
    if (resources.captureReadbackBuffer.IsValid()) {
        device.DestroyBuffer(resources.captureReadbackBuffer);
        resources.captureReadbackBuffer.Reset();
    }
    if (resources.captureDepthTexture.IsValid()) {
        device.DestroyTexture(resources.captureDepthTexture);
        resources.captureDepthTexture.Reset();
    }
    if (resources.captureColorTexture.IsValid()) {
        device.DestroyTexture(resources.captureColorTexture);
        resources.captureColorTexture.Reset();
    }
}

auto CreateRealModelCaptureResources(duct::rhi::Device& device,
                                     ScenePresentationRenderResources& resources)
    -> duct::Result<void> {
    if (resources.captureColorTexture.IsValid() && resources.captureDepthTexture.IsValid() &&
        resources.captureReadbackBuffer.IsValid()) {
        return duct::Result<void>::Ok();
    }

    device.WaitIdle();
    DestroyRealModelCaptureResources(device, resources);

    duct::rhi::TextureDesc colorDesc;
    colorDesc.width = kRealModelCaptureWidth;
    colorDesc.height = kRealModelCaptureHeight;
    colorDesc.format = kRealModelCaptureFormat;
    colorDesc.usage =
        duct::rhi::TextureUsage::ColorAttachment | duct::rhi::TextureUsage::TransferSrc;
    colorDesc.debugName = "real_model_environment_golden_color";
    auto colorResult = device.CreateTexture(colorDesc);
    if (colorResult.IsErr()) {
        return duct::Result<void>::Err(std::move(colorResult).TakeError());
    }
    resources.captureColorTexture = colorResult.Unwrap();

    duct::rhi::TextureDesc depthDesc;
    depthDesc.width = kRealModelCaptureWidth;
    depthDesc.height = kRealModelCaptureHeight;
    depthDesc.format = resources.depthFormat;
    depthDesc.usage = duct::rhi::TextureUsage::DepthStencilAttachment;
    depthDesc.debugName = "real_model_environment_golden_depth";
    auto depthResult = device.CreateTexture(depthDesc);
    if (depthResult.IsErr()) {
        DestroyRealModelCaptureResources(device, resources);
        return duct::Result<void>::Err(std::move(depthResult).TakeError());
    }
    resources.captureDepthTexture = depthResult.Unwrap();

    duct::rhi::BufferDesc readbackDesc;
    readbackDesc.size = kRealModelCaptureByteCount;
    readbackDesc.usage = duct::rhi::BufferUsage::TransferDst;
    readbackDesc.memoryUsage = duct::rhi::MemoryUsage::GpuToCpu;
    readbackDesc.debugName = "real_model_environment_golden_readback";
    auto readbackResult = device.CreateBuffer(readbackDesc);
    if (readbackResult.IsErr()) {
        DestroyRealModelCaptureResources(device, resources);
        return duct::Result<void>::Err(std::move(readbackResult).TakeError());
    }
    resources.captureReadbackBuffer = readbackResult.Unwrap();
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto MakeRealModelCaptureTarget(const ScenePresentationRenderResources& resources)
    -> RealModelRenderTarget {
    RealModelRenderTarget target;
    target.colorTarget.kind = duct::rhi::RenderingAttachmentTargetKind::Texture;
    target.colorTarget.texture = resources.captureColorTexture;
    target.depthTexture = resources.captureDepthTexture;
    target.colorFormat = kRealModelCaptureFormat;
    target.scenePipeline = resources.capturePipeline;
    target.skyboxPipeline = resources.captureSkyboxPipeline;
    target.width = kRealModelCaptureWidth;
    target.height = kRealModelCaptureHeight;
    target.colorFinalState = duct::rhi::ResourceState::CopySrc;
    return target;
}

[[nodiscard]] auto
MakeRealModelPresentationTarget(const ScenePresentationRenderResources& resources,
                                const duct::rhi::AcquiredPresentationTarget& acquired)
    -> RealModelRenderTarget {
    RealModelRenderTarget target;
    target.colorTarget.kind = duct::rhi::RenderingAttachmentTargetKind::PresentationTarget;
    target.colorTarget.presentationTarget = acquired.target;
    target.depthTexture = resources.depthTexture;
    target.colorFormat = acquired.info.colorFormat;
    target.scenePipeline = resources.pipeline;
    target.skyboxPipeline = resources.skyboxPipeline;
    target.width = acquired.info.width;
    target.height = acquired.info.height;
    target.colorFinalState = duct::rhi::ResourceState::Present;
    return target;
}

} // namespace duct::tests::rendering::real_model_fixture
