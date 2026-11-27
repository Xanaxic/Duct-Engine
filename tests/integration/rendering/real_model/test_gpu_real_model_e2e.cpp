#include "real_model_fixture.h"

namespace duct::tests::rendering::real_model_fixture {

// ── Error printing helpers ─────────────────────────────────────────

void PrintError(std::string_view step, ErrorCode code, std::string_view message) {
    std::printf("[FAIL] %.*s: ErrorCode=%u message=%.*s\n", static_cast<int>(step.size()),
                step.data(), static_cast<unsigned>(code), static_cast<int>(message.size()),
                message.data());
}

[[maybe_unused]] void PrintResultError(std::string_view step, const duct::Result<void>& result) {
    PrintError(step, result.GetError().Code(), result.GetError().Message());
}

void WriteBinaryFile(const std::filesystem::path& path, const std::vector<std::byte>& bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    EXPECT_TRUE(file);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    EXPECT_TRUE(file.good());
}

auto FindProducedAssetInfo(const std::vector<duct::asset_importer::ProducedAssetInfo>& infos,
                           const duct::resource::AssetKindId& kind, std::uint32_t slot)
    -> const duct::asset_importer::ProducedAssetInfo* {
    const auto it = std::find_if(infos.begin(), infos.end(), [kind, slot](const auto& info) {
        return info.kind == kind && info.slot == slot;
    });
    return it == infos.end() ? nullptr : &*it;
}

auto ResolveEngineResourceRootForRealModelTest() -> duct::Result<std::filesystem::path> {
    const std::filesystem::path root{DUCT_ENGINE_RESOURCE_DIR};
    if (root.empty()) {
        return duct::Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath,
            "DUCT_ENGINE_RESOURCE_DIR is not defined for real-model IBL validation",
            duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<std::filesystem::path>::Ok(root);
}

void PrintUploadSubmissionDiagnostics(const duct::gpu_runtime::Runtime& gpuRuntime) {
    const auto diagnostics = gpuRuntime.CaptureUploadSubmissionDiagnostics();
    std::printf("[UPLOAD_DIAGNOSTICS] directWrites=%llu directWriteBytes=%llu stagingCopies=%llu "
                "stagingBytes=%llu blockingSubmissions=%llu blockingSubmissionNs=%llu "
                "maxCopiesPerSubmission=%llu\n",
                static_cast<unsigned long long>(diagnostics.directWriteOperationCount),
                static_cast<unsigned long long>(diagnostics.directWriteBytes),
                static_cast<unsigned long long>(diagnostics.stagingCopyOperationCount),
                static_cast<unsigned long long>(diagnostics.stagingCopyBytes),
                static_cast<unsigned long long>(diagnostics.blockingSubmissionCount),
                static_cast<unsigned long long>(diagnostics.blockingSubmissionNanoseconds),
                static_cast<unsigned long long>(diagnostics.maxCopyOperationsPerSubmission));
}

void TestRenderImportedModel(duct::platform::Platform& platform, duct::platform::Window& window,
                             duct::rhi::Device& device,
                             duct::rhi::PresentationTargetHandle primaryTarget,
                             duct::gpu_runtime::Runtime& gpuRuntime,
                             const duct::tests::rendering::GltfSample& sample,
                             duct::tests::rendering::GpuFailureEvidence* failureEvidence) {
#if !defined(DUCT_FORWARD_REAL_MODEL_GOLDEN)
    (void)window;
    (void)failureEvidence;
#endif
    auto tempDirResult = duct::tests::TempDir::Create("gpu_real_model_e2e");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    auto tempDir = std::move(tempDirResult).Unwrap();
    const auto modelPath = sample.ModelPath(DUCT_GLTF_SAMPLE_ASSETS_DIR);
    auto sourceBytesResult = ReadBinaryFileBytes(modelPath);
    ASSERT_TRUE(sourceBytesResult.IsOk()) << sourceBytesResult.GetError().Message();
    auto sourceBytes = std::move(sourceBytesResult).Unwrap();
    const auto sourceContentHash =
        duct::core::Sha256(std::span<const std::byte>{sourceBytes.data(), sourceBytes.size()});

    auto copyResult =
        duct::tests::rendering::CopyGltfSample(sample, DUCT_GLTF_SAMPLE_ASSETS_DIR, tempDir.Path());
    ASSERT_TRUE(copyResult.IsOk()) << copyResult.GetError().Message();
    const auto sourcePath = copyResult.Unwrap();

    std::printf("[TEST] Importing real model: %s\n", sourcePath.string().c_str());

    // 1. Import the glTF in-process through the asset importer core.
    auto importResult = duct::asset_importer::ImportMesh(sourcePath);
    ASSERT_TRUE(importResult.IsOk()) << importResult.GetError().Message();
    auto importData = std::move(importResult).Unwrap();

    const auto importedVerts = importData.mesh.GetVertexCount();
    const auto importedIndices = importData.mesh.GetIndexCount();
    std::printf("[INFO] Imported: %u verts, %u indices, %u submesh(es), %u material slot(s)\n",
                importedVerts, importedIndices, importData.subMeshCount,
                importData.materialSlotCount);

    // Real geometry, not a degenerate placeholder.
    EXPECT_GT(importedVerts, 0u);
    EXPECT_GT(importedIndices, 0u);
    EXPECT_EQ(importedIndices % 3u, 0u);
    EXPECT_GE(importData.subMeshCount, 1u);
    EXPECT_GE(importData.mesh.GetSubMeshes().size(), 1u);

    // 2. Build the importer outputs exactly as the CLI does: mesh sidecar, texture/material
    // sidecars, then an asset manifest that runtime resource resolution can mount.
    auto meshOutputPath = sourcePath;
    meshOutputPath.replace_extension(".ductmesh");

    auto writeResult = duct::resource::WriteMeshToBytes(importData.mesh);
    ASSERT_TRUE(writeResult.IsOk()) << writeResult.GetError().Message();
    WriteBinaryFile(meshOutputPath, std::move(writeResult).Unwrap());

    auto assetDatabaseResult = duct::asset_database::CreateDatabase(tempDir.Path());
    ASSERT_TRUE(assetDatabaseResult.IsOk()) << assetDatabaseResult.GetError().Message();
    auto assetDatabase = std::move(assetDatabaseResult).Unwrap();

    auto meshAssetIdResult = assetDatabase.PrepareAsset(
        sourcePath, duct::resource::asset_kind_ids::kMesh, 0,
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName()),
        meshOutputPath);
    ASSERT_TRUE(meshAssetIdResult.IsOk()) << meshAssetIdResult.GetError().Message();
    const auto meshAssetId = meshAssetIdResult.Unwrap();

    auto sidecarResult = duct::asset_importer::BuildSidecarOutputs(
        importData, sourcePath, meshOutputPath, sourceContentHash,
        duct::asset_importer::BuildImporterProfile(duct::asset_importer::kDefaultImporterProfile),
        assetDatabase);
    ASSERT_TRUE(sidecarResult.IsOk()) << sidecarResult.GetError().Message();
    auto sidecarData = std::move(sidecarResult).Unwrap();

    for (const auto& warning : sidecarData.warnings) {
        std::printf("[INFO] Sidecar warning: %s\n", warning.c_str());
    }
    for (const auto& plan : sidecarData.plans) {
        WriteBinaryFile(plan.finalPath, *plan.bytes);
    }

    auto meshArtifactResult = assetDatabase.RecordArtifact(
        meshAssetId, sourceContentHash,
        std::string(duct::asset_importer::BuildImporterProfile(
            duct::asset_importer::kDefaultImporterProfile)),
        std::string(duct::asset_importer::kImporterPlatform), "ductmesh.v3", meshOutputPath);
    ASSERT_TRUE(meshArtifactResult.IsOk()) << meshArtifactResult.GetError().Message();
    const auto meshArtifactId = std::move(meshArtifactResult).Unwrap();

    const auto manifestPath = duct::asset_importer::MakeManifestOutputPath(meshOutputPath);
    auto manifestResult = duct::asset_importer::BuildImportManifest(
        meshAssetId, meshArtifactId, sidecarData.assetInfos, meshOutputPath, manifestPath);
    ASSERT_TRUE(manifestResult.IsOk()) << manifestResult.GetError().Message();
    auto manifest = std::move(manifestResult).Unwrap();

    const auto* materialInfo =
        FindProducedAssetInfo(sidecarData.assetInfos, duct::resource::asset_kind_ids::kMaterial, 0);
    const auto* albedoInfo = FindProducedAssetInfo(
        sidecarData.assetInfos, duct::resource::asset_kind_ids::kBaseColorTexture, 0);
    const auto* normalInfo = FindProducedAssetInfo(
        sidecarData.assetInfos, duct::resource::asset_kind_ids::kNormalTexture, 0);
    const auto* mrInfo = FindProducedAssetInfo(
        sidecarData.assetInfos, duct::resource::asset_kind_ids::kMetallicRoughnessTexture, 0);
    const auto* emissiveInfo = FindProducedAssetInfo(
        sidecarData.assetInfos, duct::resource::asset_kind_ids::kEmissiveTexture, 0);

    const auto* aoInfo = FindProducedAssetInfo(
        sidecarData.assetInfos, duct::resource::asset_kind_ids::kOcclusionTexture, 0);
    ASSERT_NE(aoInfo, nullptr);
    ASSERT_NE(materialInfo, nullptr);

    ASSERT_NE(albedoInfo, nullptr);
    ASSERT_NE(normalInfo, nullptr);
    ASSERT_NE(mrInfo, nullptr);
    ASSERT_NE(emissiveInfo, nullptr);

    const auto textureInfoCount = static_cast<std::size_t>(std::count_if(
        sidecarData.assetInfos.begin(), sidecarData.assetInfos.end(), [](const auto& info) {
            return info.kind == duct::resource::asset_kind_ids::kBaseColorTexture ||
                   info.kind == duct::resource::asset_kind_ids::kNormalTexture ||
                   info.kind == duct::resource::asset_kind_ids::kMetallicRoughnessTexture ||
                   info.kind == duct::resource::asset_kind_ids::kEmissiveTexture ||
                   info.kind == duct::resource::asset_kind_ids::kOcclusionTexture;
        }));
    EXPECT_EQ(textureInfoCount, 5u);
    EXPECT_EQ(manifest.dependencies.size(), 5u);

    duct::io::VFS vfs;
    duct::io::MountDesc mount;
    mount.virtualRoot = "/sample";
    mount.physicalRoot = tempDir.Path();
    auto mountResult = vfs.Mount(mount);
    ASSERT_TRUE(mountResult.IsOk()) << mountResult.GetError().Message();

    duct::resource::AssetRegistry assetRegistry;
    auto engineResourceRootResult = ResolveEngineResourceRootForRealModelTest();
    ASSERT_TRUE(engineResourceRootResult.IsOk()) << engineResourceRootResult.GetError().Message();
    auto engineMountResult =
        duct::app::InitializeEngineResources(assetRegistry, vfs, engineResourceRootResult.Unwrap());
    ASSERT_TRUE(engineMountResult.IsOk()) << engineMountResult.GetError().Message();

    duct::resource::Registry registry(vfs);
    duct::resource::ManifestMountDesc manifestMount;
    manifestMount.virtualRoot = "/sample";
    auto manifestMountResult =
        duct::resource::MountAssetManifest(manifest, assetRegistry, manifestMount);
    ASSERT_TRUE(manifestMountResult.IsOk()) << manifestMountResult.GetError().Message();
    auto mountedManifest = std::move(manifestMountResult).Unwrap();
    EXPECT_TRUE(mountedManifest.rootMeshAssetId == meshAssetId);
    EXPECT_EQ(mountedManifest.assets.size(), manifest.assets.size());

    auto loadResult =
        LoadRegisteredAsset<duct::resource::MeshResource>(assetRegistry, registry, meshAssetId);
    ASSERT_TRUE(loadResult.IsOk()) << loadResult.GetError().Message();
    auto handle = std::move(loadResult).Unwrap();

    auto getResult = registry.Get<duct::resource::MeshResource>(handle);
    ASSERT_TRUE(getResult.IsOk());
    auto& loadedMesh = std::move(getResult).Unwrap().get();

    auto environmentLoad = LoadRegisteredAsset<duct::resource::EnvironmentResource>(
        assetRegistry, registry, duct::scene_renderer::kDefaultEnvironmentAssetId);
    ASSERT_TRUE(environmentLoad.IsOk()) << environmentLoad.GetError().Message();
    auto environmentGet =
        registry.Get<duct::resource::EnvironmentResource>(environmentLoad.Unwrap());
    ASSERT_TRUE(environmentGet.IsOk()) << environmentGet.GetError().Message();
    const auto& environmentResource = environmentGet.Unwrap().get();
    EXPECT_GT(environmentResource.GetPrefilterMipLevels(), 1U);
    EXPECT_GT(environmentResource.GetMaxPrefilterLod(), 0.0F);

    auto brdfLutLoad = LoadRegisteredAsset<duct::resource::TextureResource>(
        assetRegistry, registry, duct::scene_renderer::kBrdfLutAssetId);
    ASSERT_TRUE(brdfLutLoad.IsOk()) << brdfLutLoad.GetError().Message();
    auto brdfLutGet = registry.Get<duct::resource::TextureResource>(brdfLutLoad.Unwrap());
    ASSERT_TRUE(brdfLutGet.IsOk()) << brdfLutGet.GetError().Message();
    const auto& brdfLut = brdfLutGet.Unwrap().get();
    EXPECT_EQ(brdfLut.GetWidth(), 256U);
    EXPECT_EQ(brdfLut.GetHeight(), 256U);
    EXPECT_EQ(brdfLut.GetFormat(), duct::resource::TextureFormat::R16G16_SFloat);

    auto verifyTexture = [&](const duct::asset_importer::ProducedAssetInfo* info,
                             duct::resource::TextureFormat expectedFormat,
                             std::string_view filenameSuffix) -> bool {
        if (info == nullptr) {
            ADD_FAILURE() << "missing texture info";
            return false;
        }
        const auto filenameText = info->outputPath.filename().generic_string();
        if (filenameText.find(filenameSuffix) == std::string::npos) {
            ADD_FAILURE() << "texture output path missing suffix: " << filenameText;
            return false;
        }
        auto textureLoad = LoadRegisteredAsset<duct::resource::TextureResource>(
            assetRegistry, registry, info->assetId);
        if (textureLoad.IsErr()) {
            ADD_FAILURE() << textureLoad.GetError().Message();
            return false;
        }
        auto textureGet =
            registry.Get<duct::resource::TextureResource>(std::move(textureLoad).Unwrap());
        if (textureGet.IsErr()) {
            ADD_FAILURE() << textureGet.GetError().Message();
            return false;
        }
        const auto& texture = textureGet.Unwrap().get();
        EXPECT_EQ(texture.GetFormat(), expectedFormat);
        EXPECT_GT(texture.GetWidth(), 0u);
        EXPECT_GT(texture.GetHeight(), 0u);
        EXPECT_GT(texture.GetByteSize(), 0u);
        return true;
    };

    ASSERT_TRUE(
        verifyTexture(albedoInfo, duct::resource::TextureFormat::BC7_SRGB, "_albedo.ducttex"));
    ASSERT_TRUE(
        verifyTexture(emissiveInfo, duct::resource::TextureFormat::BC7_SRGB, "_emissive.ducttex"));
    ASSERT_TRUE(
        verifyTexture(normalInfo, duct::resource::TextureFormat::BC5_UNorm, "_normal.ducttex"));
    ASSERT_TRUE(verifyTexture(mrInfo, duct::resource::TextureFormat::BC7_UNorm,
                              "_metallic_roughness.ducttex"));
    ASSERT_TRUE(
        verifyTexture(aoInfo, duct::resource::TextureFormat::BC7_UNorm, "_occlusion.ducttex"));

    auto materialLoad = LoadRegisteredAsset<duct::resource::MaterialResource>(
        assetRegistry, registry, materialInfo->assetId);
    ASSERT_TRUE(materialLoad.IsOk()) << materialLoad.GetError().Message();
    auto materialHandle = std::move(materialLoad).Unwrap();
    auto materialGet = registry.Get<duct::resource::MaterialResource>(materialHandle);
    ASSERT_TRUE(materialGet.IsOk()) << materialGet.GetError().Message();
    const auto& loadedMaterial = materialGet.Unwrap().get();

    EXPECT_TRUE(loadedMaterial.GetBaseColorMap().assetId == albedoInfo->assetId);
    EXPECT_TRUE(loadedMaterial.GetNormalMap().assetId == normalInfo->assetId);
    EXPECT_TRUE(loadedMaterial.GetMetallicRoughnessMap().assetId == mrInfo->assetId);
    EXPECT_TRUE(loadedMaterial.GetEmissiveMap().assetId == emissiveInfo->assetId);
    EXPECT_TRUE(loadedMaterial.GetOcclusionMap().assetId == aoInfo->assetId);

    // Round-trip preserves geometry exactly.
    EXPECT_EQ(loadedMesh.GetVertexCount(), importedVerts);
    EXPECT_EQ(loadedMesh.GetIndexCount(), importedIndices);
    EXPECT_EQ(loadedMesh.GetSubMeshes().size(), importData.mesh.GetSubMeshes().size());

    const auto& bounds = loadedMesh.GetBoundingBox();
    const auto boundsCenter = duct::math::Center(bounds);
    const auto boundsRadius = (std::max)(duct::math::Length(duct::math::Extents(bounds)), 0.5F);
    const auto cameraDistance = boundsRadius * 3.25F;
    std::printf("[INFO] Mesh bounds: min(%.3f, %.3f, %.3f) max(%.3f, %.3f, %.3f), "
                "center(%.3f, %.3f, %.3f), radius %.3f, cameraZ %.3f\n",
                static_cast<double>(bounds.min.x), static_cast<double>(bounds.min.y),
                static_cast<double>(bounds.min.z), static_cast<double>(bounds.max.x),
                static_cast<double>(bounds.max.y), static_cast<double>(bounds.max.z),
                static_cast<double>(boundsCenter.x), static_cast<double>(boundsCenter.y),
                static_cast<double>(boundsCenter.z), static_cast<double>(boundsRadius),
                static_cast<double>(cameraDistance));

    duct::ecs::World world;

    auto renderableEntity = world.CreateEntity();
    {
        duct::scene::Transform transform;
        transform.position = -boundsCenter;
        EXPECT_TRUE(world.AddComponent<duct::scene::Transform>(renderableEntity, transform).IsOk());
        duct::scene::TransformDirty dirty{true};
        EXPECT_TRUE(
            world.AddComponent<duct::scene::TransformDirty>(renderableEntity, dirty).IsOk());
        duct::scene::LocalToWorld ltw;
        EXPECT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(renderableEntity, ltw).IsOk());

        duct::scene::MeshRenderer meshRenderer;
        meshRenderer.meshRef.assetId = meshAssetId;
        auto materials = duct::tests::rendering::SelectMeshMaterials(importData.materialSlotCount,
                                                                     sidecarData.assetInfos);
        ASSERT_TRUE(materials.IsOk()) << materials.GetError().Message();
        for (const auto& id : materials.Unwrap()) {
            meshRenderer.materials.push_back(
                duct::resource::Ref<duct::resource::MaterialResource>{.assetId = id});
        }
        meshRenderer.visible = true;
        EXPECT_TRUE(
            world.AddComponent<duct::scene::MeshRenderer>(renderableEntity, meshRenderer).IsOk());
    }
    duct::tests::scene::QueueTransformDirty(world, renderableEntity);

    auto cameraEntity = world.CreateEntity();
    {
        duct::scene::Transform camTransform;
        camTransform.position = {0.0f, 0.0f, cameraDistance};
        EXPECT_TRUE(world.AddComponent<duct::scene::Transform>(cameraEntity, camTransform).IsOk());
        duct::scene::TransformDirty camDirty{true};
        EXPECT_TRUE(world.AddComponent<duct::scene::TransformDirty>(cameraEntity, camDirty).IsOk());
        duct::scene::LocalToWorld camLtw;
        EXPECT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(cameraEntity, camLtw).IsOk());

        duct::camera::CameraComponent cameraComp;
        cameraComp.active = true;
        cameraComp.farPlane = (std::max)(100.0F, cameraDistance + boundsRadius * 8.0F);
        EXPECT_TRUE(
            world.AddComponent<duct::camera::CameraComponent>(cameraEntity, cameraComp).IsOk());
    }
    duct::tests::scene::QueueTransformDirty(world, cameraEntity);

    auto lightEntity = world.CreateEntity();
    {
        duct::scene::DirectionalLight light;
        duct::scene::LocalToWorld lightPose;
        lightPose.rotation =
            duct::math::TryFromToRotation({0, 0, -1}, {0.35F, 0.8F, 0.45F}).Unwrap();
        EXPECT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(lightEntity, lightPose).IsOk());
        light.intensity = 4.0F;
        light.ambientStrength = 0.12F;
        EXPECT_TRUE(world.AddComponent<duct::scene::DirectionalLight>(lightEntity, light).IsOk());
    }

    auto environmentEntity = world.CreateEntity();
    {
        duct::scene::EnvironmentComponent environment;
        environment.environment.assetId = duct::scene_renderer::kDefaultEnvironmentAssetId;
        environment.isActive = true;
        EXPECT_TRUE(
            world.AddComponent<duct::scene::EnvironmentComponent>(environmentEntity, environment)
                .IsOk());
    }

    // Resolve transforms and camera view.
    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();
    world.SetSingleton<duct::scene::Viewport>(duct::scene::Viewport{16.0f / 9.0f});
    duct::camera::CameraSystem camSys(world);
    camSys.OnUpdate();
    duct::scene_renderer::RenderCameraSystem renderCamSys(world);
    renderCamSys.OnUpdate();
    duct::scene_renderer::RenderLightingSystem renderLightingSys(world);
    renderLightingSys.OnUpdate();
    duct::scene_renderer::RenderEnvironmentSystem renderEnvironmentSys(world);
    renderEnvironmentSys.OnUpdate();
    auto environmentDataResult = world.GetSingleton<duct::scene_renderer::RenderEnvironmentData>();
    ASSERT_TRUE(environmentDataResult.IsOk()) << environmentDataResult.GetError().Message();
    const auto& environmentData = environmentDataResult.Unwrap().get();
    auto environmentStatusResult = ValidateRealModelEnvironmentData(environmentData);
    ASSERT_TRUE(environmentStatusResult.IsOk()) << environmentStatusResult.GetError().Message();

#if defined(DUCT_FORWARD_REAL_MODEL_GOLDEN)
    ASSERT_NE(failureEvidence, nullptr);
    auto captureStarted = failureEvidence->MarkCaptureStarted();
    ASSERT_TRUE(captureStarted.IsOk()) << captureStarted.GetError().Message();
    RealModelCaptureImage forwardCapture;
    auto forwardRuntimeResult = RenderForwardRealModelGoldenFrames(
        platform, window, device, primaryTarget, gpuRuntime, vfs, assetRegistry, registry, world,
        cwt, camSys, 1, cameraDistance, forwardCapture);
    ASSERT_TRUE(forwardRuntimeResult.IsOk()) << forwardRuntimeResult.GetError().Message();
    PrintUploadSubmissionDiagnostics(gpuRuntime);
    const auto uploadDiagnostics = gpuRuntime.CaptureUploadSubmissionDiagnostics();
    EXPECT_EQ(uploadDiagnostics.blockingSubmissionCount, 1U)
        << "real-model startup uploads must remain one explicit blocking batch";
    EXPECT_GT(uploadDiagnostics.stagingCopyOperationCount, 1U);
    EXPECT_EQ(uploadDiagnostics.maxCopyOperationsPerSubmission,
              uploadDiagnostics.stagingCopyOperationCount)
        << "all real-model startup copies must remain consolidated in one submission";

    ASSERT_EQ(forwardCapture.width, kRealModelCaptureWidth);
    ASSERT_EQ(forwardCapture.height, kRealModelCaptureHeight);
    ASSERT_EQ(forwardCapture.pixels.size(), kRealModelCaptureByteCount);
    auto actualEvidence = failureEvidence->WriteRgba8Ppm(
        "actual/viewport.ppm", forwardCapture.width, forwardCapture.height, forwardCapture.pixels);
    ASSERT_TRUE(actualEvidence.IsOk()) << actualEvidence.GetError().Message();

    const std::array<Rgba8Pixel, 8> borderSamples{{
        ReadRgba8Pixel(forwardCapture, 8, 8),
        ReadRgba8Pixel(forwardCapture, forwardCapture.width / 2U, 8),
        ReadRgba8Pixel(forwardCapture, forwardCapture.width - 9U, 8),
        ReadRgba8Pixel(forwardCapture, 8, forwardCapture.height / 2U),
        ReadRgba8Pixel(forwardCapture, forwardCapture.width - 9U, forwardCapture.height / 2U),
        ReadRgba8Pixel(forwardCapture, 8, forwardCapture.height - 9U),
        ReadRgba8Pixel(forwardCapture, forwardCapture.width / 2U, forwardCapture.height - 9U),
        ReadRgba8Pixel(forwardCapture, forwardCapture.width - 9U, forwardCapture.height - 9U),
    }};
    int maxBorderRange = 0;
    std::uint8_t minimumBorderAlpha = 255U;
    for (std::size_t i = 0; i < borderSamples.size(); ++i) {
        minimumBorderAlpha = (std::min)(minimumBorderAlpha, borderSamples[i].a);
        for (std::size_t j = i + 1; j < borderSamples.size(); ++j) {
            maxBorderRange =
                (std::max)(maxBorderRange, PixelDistance(borderSamples[i], borderSamples[j]));
        }
    }
    const auto centerRegionX = forwardCapture.width / 4U;
    const auto centerRegionY = forwardCapture.height / 4U;
    const auto centerAverage = AverageRegion(forwardCapture, centerRegionX, centerRegionY,
                                             forwardCapture.width / 2U, forwardCapture.height / 2U);
    const auto topBorderAverage = AverageRegion(forwardCapture, 0, 0, forwardCapture.width, 12);
    const double centerVsSkybox = AverageDistance(centerAverage, topBorderAverage);
    const double centerLuma = PixelLuma(
        ReadRgba8Pixel(forwardCapture, forwardCapture.width / 2U, forwardCapture.height / 2U));

    const std::string comparisonMetadata = "{\n"
                                           "  \"schemaVersion\": 1,\n"
                                           "  \"comparison\": \"semantic-real-model-rgba8\",\n"
                                           "  \"width\": " +
                                           std::to_string(forwardCapture.width) +
                                           ",\n"
                                           "  \"height\": " +
                                           std::to_string(forwardCapture.height) +
                                           ",\n"
                                           "  \"observed\": {\n"
                                           "    \"minimumBorderAlpha\": " +
                                           std::to_string(minimumBorderAlpha) +
                                           ",\n"
                                           "    \"maxBorderRange\": " +
                                           std::to_string(maxBorderRange) +
                                           ",\n"
                                           "    \"centerVsSkybox\": " +
                                           std::to_string(centerVsSkybox) +
                                           ",\n"
                                           "    \"centerLuma\": " +
                                           std::to_string(centerLuma) +
                                           "\n"
                                           "  },\n"
                                           "  \"thresholds\": {\n"
                                           "    \"minimumBorderAlpha\": 250,\n"
                                           "    \"minimumSkyboxBorderRange\": " +
                                           std::to_string(kMinimumSkyboxBorderRange) +
                                           ",\n"
                                           "    \"minimumHelmetCenterDelta\": " +
                                           std::to_string(kMinimumHelmetCenterDelta) +
                                           ",\n"
                                           "    \"minimumCenterLumaExclusive\": 8.0\n"
                                           "  }\n"
                                           "}\n";
    auto comparisonEvidence =
        failureEvidence->WriteText("metadata/comparison.json", comparisonMetadata);
    ASSERT_TRUE(comparisonEvidence.IsOk()) << comparisonEvidence.GetError().Message();
    auto evidenceReady = failureEvidence->MarkEvidenceReady();
    ASSERT_TRUE(evidenceReady.IsOk()) << evidenceReady.GetError().Message();

    EXPECT_GE(minimumBorderAlpha, 250U);
    EXPECT_GE(maxBorderRange, kMinimumSkyboxBorderRange);
    EXPECT_GE(centerVsSkybox, kMinimumHelmetCenterDelta);
    EXPECT_GT(centerLuma, 8.0);
    auto evidenceCompleted = failureEvidence->MarkCompleted();
    EXPECT_TRUE(evidenceCompleted.IsOk()) << evidenceCompleted.GetError().Message();
    if (!::testing::Test::HasFailure()) {
        std::printf("[PASS] Forward runtime rendered imported model (%u indices)\n",
                    importedIndices);
    }
#else

    ScenePresentationRenderResources renderResources(device);
    auto renderResourcesResult =
        CreateRealModelRenderResources(device, primaryTarget, renderResources);
    ASSERT_TRUE(renderResourcesResult.IsOk()) << renderResourcesResult.GetError().Message();
    EXPECT_TRUE(renderResources.skyboxPipeline.IsValid());

    duct::render_residency::Manager residency(device, gpuRuntime,
                                              renderResources.materialBindGroupLayout,
                                              renderResources.environmentBindGroupLayout);
    auto frameBinding = PrepareRealModelFrameBindings(device, residency, renderResources);
    ASSERT_TRUE(frameBinding.IsOk()) << frameBinding.GetError().Message();
    auto environmentBindingResult = ResolveRealModelEnvironmentBinding(
        environmentData, assetRegistry, registry, residency, renderResources);
    ASSERT_TRUE(environmentBindingResult.IsOk()) << environmentBindingResult.GetError().Message();
    EXPECT_TRUE(renderResources.environmentBindGroup.IsValid());
    EXPECT_TRUE(renderResources.hasEnvironmentLighting);
    EXPECT_GT(renderResources.environmentMaxPrefilterLod, 0.0F);
    EXPECT_GT(renderResources.environmentPrefilterMipLevels, 1U);

    duct::scene_renderer::SceneRenderer sceneRenderer(world, registry, assetRegistry);

    auto updateResult = sceneRenderer.OnUpdate(duct::tests::rendering::ViewFromWorld(world),
                                               duct::tests::rendering::EmptyCulling());
    EXPECT_TRUE(updateResult.IsOk());

    // 5. Verify scene extraction: one render item per submesh of a real model.
    const auto& renderItems = sceneRenderer.GetRenderItemBatch().GetItems();
    EXPECT_FALSE(renderItems.empty());
    EXPECT_EQ(renderItems.size(), loadedMesh.GetSubMeshes().size());

    std::uint32_t extractedIndices = 0;
    for (const auto& item : renderItems) {
        EXPECT_TRUE(!item.resolvedMesh.IsNull());
        EXPECT_TRUE(!item.resolvedMaterial.IsNull());
        EXPECT_TRUE(item.resolvedMaterial == materialHandle);
        EXPECT_GT(item.indexCount, 0u);
        EXPECT_EQ(item.indexCount % 3u, 0u);
        extractedIndices += item.indexCount;
    }
    EXPECT_EQ(extractedIndices, importedIndices);

    auto uploadTextureEntry = [&](const duct::core::AssetId& assetId, std::string_view label,
                                  duct::render_residency::TexturePolicy policy)
        -> duct::Result<std::reference_wrapper<const duct::render_residency::TextureRecord>> {
        auto textureLoad =
            LoadRegisteredAsset<duct::resource::TextureResource>(assetRegistry, registry, assetId);
        if (textureLoad.IsErr()) {
            return duct::
                Result<std::reference_wrapper<const duct::render_residency::TextureRecord>>::Err(
                    std::move(textureLoad).TakeError().Code(),
                    std::string(label) + ": " +
                        std::string(std::move(textureLoad).TakeError().Message()),
                    duct::ErrorSubsystem::Rendering);
        }
        const auto textureHandle = textureLoad.Unwrap();
        auto textureGet = registry.Get<duct::resource::TextureResource>(textureHandle);
        if (textureGet.IsErr()) {
            return duct::
                Result<std::reference_wrapper<const duct::render_residency::TextureRecord>>::Err(
                    std::move(textureGet).TakeError().Code(),
                    std::string(label) + ": " +
                        std::string(std::move(textureGet).TakeError().Message()),
                    duct::ErrorSubsystem::Rendering);
        }
        auto textureGpuResult =
            residency.GetOrUploadTexture(textureHandle, textureGet.Unwrap(), policy);
        if (textureGpuResult.IsErr()) {
            return duct::
                Result<std::reference_wrapper<const duct::render_residency::TextureRecord>>::Err(
                    std::move(textureGpuResult).TakeError().Code(),
                    std::string(label) + ": " +
                        std::string(std::move(textureGpuResult).TakeError().Message()),
                    duct::ErrorSubsystem::Rendering);
        }
        return textureGpuResult;
    };

    auto albedoGpuResult =
        uploadTextureEntry(albedoInfo->assetId, "albedo",
                           duct::render_residency::TexturePolicy{

                               .colorSpace = duct::resource::MaterialColorSpace::SRGB,
                           });
    ASSERT_TRUE(albedoGpuResult.IsOk()) << albedoGpuResult.GetError().Message();
    auto normalGpuResult =
        uploadTextureEntry(normalInfo->assetId, "normal",
                           duct::render_residency::TexturePolicy{

                               .colorSpace = duct::resource::MaterialColorSpace::Normal,
                           });
    ASSERT_TRUE(normalGpuResult.IsOk()) << normalGpuResult.GetError().Message();
    auto metallicRoughnessGpuResult =
        uploadTextureEntry(mrInfo->assetId, "metallic-roughness",
                           duct::render_residency::TexturePolicy{

                               .colorSpace = duct::resource::MaterialColorSpace::Data,
                           });
    ASSERT_TRUE(metallicRoughnessGpuResult.IsOk())
        << metallicRoughnessGpuResult.GetError().Message();
    auto emissiveGpuResult =
        uploadTextureEntry(emissiveInfo->assetId, "emissive",
                           duct::render_residency::TexturePolicy{

                               .colorSpace = duct::resource::MaterialColorSpace::SRGB,
                           });
    ASSERT_TRUE(emissiveGpuResult.IsOk()) << emissiveGpuResult.GetError().Message();

    auto occlusionGpuResult = uploadTextureEntry(
        aoInfo->assetId, "occlusion", {.colorSpace = duct::resource::MaterialColorSpace::Data});
    ASSERT_TRUE(occlusionGpuResult.IsOk()) << occlusionGpuResult.GetError().Message();

    auto drawPayloadResult = BuildRealModelDrawPayloads(
        sceneRenderer, registry, residency, materialHandle, loadedMaterial,
        albedoGpuResult.Unwrap().get(), normalGpuResult.Unwrap().get(),
        metallicRoughnessGpuResult.Unwrap().get(), emissiveGpuResult.Unwrap().get(),
        occlusionGpuResult.Unwrap().get());
    ASSERT_TRUE(drawPayloadResult.IsOk()) << drawPayloadResult.GetError().Message();
    auto drawPayloads = std::move(drawPayloadResult).Unwrap();
    EXPECT_EQ(drawPayloads.size(), loadedMesh.GetSubMeshes().size());
    EXPECT_GE(residency.Metrics().current.materialCount, 1u);
    EXPECT_GT(residency.Metrics().current.materialBytes, 0u);
    EXPECT_GE(residency.Metrics().current.textureCount, 6u);
    EXPECT_GT(residency.Metrics().current.textureBytes, 0u);

    std::uint32_t drawnIndices = 0;
    for (const auto& cmd : drawPayloads) {
        EXPECT_TRUE(cmd.vertexBuffer.IsValid());
        EXPECT_TRUE(cmd.indexBuffer.IsValid());
        EXPECT_TRUE(cmd.materialBindGroup.IsValid());
        EXPECT_GT(cmd.indexCount, 0u);
        EXPECT_EQ(cmd.indexCount % 3u, 0u);
        EXPECT_FLOAT_EQ(cmd.metallicFactor, loadedMaterial.GetMetallicFactor());
        EXPECT_FLOAT_EQ(cmd.roughnessFactor, loadedMaterial.GetRoughnessFactor());
        EXPECT_FLOAT_EQ(cmd.normalScale, loadedMaterial.GetNormalScale());
        drawnIndices += cmd.indexCount;
    }
    EXPECT_EQ(drawnIndices, importedIndices);

    // 6. Metrics agree with scene extraction and report no hard errors.
    const auto& metrics = sceneRenderer.GetFrameMetrics();
    EXPECT_TRUE(metrics.hasActiveCamera);
    EXPECT_EQ(metrics.generatedRenderItemCount, drawPayloads.size());
    EXPECT_EQ(metrics.visibleEntityCount, 1u);
    EXPECT_EQ(metrics.culledEntityCount, 0u);
    EXPECT_EQ(metrics.hardResourceErrorCount, 0u);
    EXPECT_GE(residency.Metrics().current.materialCount, 1u);
    EXPECT_GT(residency.Metrics().current.materialBytes, 0u);

    auto materialRecord = residency.GetOrUploadMaterial(
        materialHandle, loadedMaterial, albedoGpuResult.Unwrap().get(),
        normalGpuResult.Unwrap().get(), metallicRoughnessGpuResult.Unwrap().get(),
        emissiveGpuResult.Unwrap().get(), occlusionGpuResult.Unwrap().get());
    ASSERT_TRUE(materialRecord.IsOk()) << materialRecord.GetError().Message();
    auto lowRoughnessOverrideResult = CreateRealModelMaterialOverride(
        device, gpuRuntime, renderResources.materialBindGroupLayout, loadedMaterial,
        albedoGpuResult.Unwrap().get(), normalGpuResult.Unwrap().get(),
        metallicRoughnessGpuResult.Unwrap().get(), emissiveGpuResult.Unwrap().get(),
        occlusionGpuResult.Unwrap().get(), materialRecord.Unwrap().get().samplers, 0.08F,
        "real_model_low_roughness_material_ubo");
    ASSERT_TRUE(lowRoughnessOverrideResult.IsOk())
        << lowRoughnessOverrideResult.GetError().Message();
    auto lowRoughnessOverride = std::move(lowRoughnessOverrideResult).Unwrap();

    auto highRoughnessOverrideResult = CreateRealModelMaterialOverride(
        device, gpuRuntime, renderResources.materialBindGroupLayout, loadedMaterial,
        albedoGpuResult.Unwrap().get(), normalGpuResult.Unwrap().get(),
        metallicRoughnessGpuResult.Unwrap().get(), emissiveGpuResult.Unwrap().get(),
        occlusionGpuResult.Unwrap().get(), materialRecord.Unwrap().get().samplers, 1.0F,
        "real_model_high_roughness_material_ubo");
    ASSERT_TRUE(highRoughnessOverrideResult.IsOk())
        << highRoughnessOverrideResult.GetError().Message();
    auto highRoughnessOverride = std::move(highRoughnessOverrideResult).Unwrap();

    auto environmentCaptureResult = RenderRealModelCaptureFrame(
        device, primaryTarget, world, camSys, renderCamSys, renderLightingSys, renderEnvironmentSys,
        sceneRenderer, drawPayloads, renderResources, true);
    ASSERT_TRUE(environmentCaptureResult.IsOk()) << environmentCaptureResult.GetError().Message();

    auto directOnlyCaptureResult = RenderRealModelCaptureFrame(
        device, primaryTarget, world, camSys, renderCamSys, renderLightingSys, renderEnvironmentSys,
        sceneRenderer, drawPayloads, renderResources, false);
    ASSERT_TRUE(directOnlyCaptureResult.IsOk()) << directOnlyCaptureResult.GetError().Message();

    auto lowRoughnessCaptureResult = RenderRealModelCaptureFrame(
        device, primaryTarget, world, camSys, renderCamSys, renderLightingSys, renderEnvironmentSys,
        sceneRenderer, drawPayloads, renderResources, true, lowRoughnessOverride.bindGroup);
    ASSERT_TRUE(lowRoughnessCaptureResult.IsOk()) << lowRoughnessCaptureResult.GetError().Message();

    auto highRoughnessCaptureResult = RenderRealModelCaptureFrame(
        device, primaryTarget, world, camSys, renderCamSys, renderLightingSys, renderEnvironmentSys,
        sceneRenderer, drawPayloads, renderResources, true, highRoughnessOverride.bindGroup);
    ASSERT_TRUE(highRoughnessCaptureResult.IsOk())
        << highRoughnessCaptureResult.GetError().Message();

    auto environmentGoldenResult = ValidateRealModelEnvironmentGolden(
        environmentCaptureResult.Unwrap(), directOnlyCaptureResult.Unwrap(),
        lowRoughnessCaptureResult.Unwrap(), highRoughnessCaptureResult.Unwrap());
    ASSERT_TRUE(environmentGoldenResult.IsOk()) << environmentGoldenResult.GetError().Message();

    auto presentResult = RenderRealModelFrames(
        platform, device, primaryTarget, world, camSys, renderCamSys, renderLightingSys,
        renderEnvironmentSys, sceneRenderer, drawPayloads, renderResources);
    ASSERT_TRUE(presentResult.IsOk()) << presentResult.GetError().Message();

    PrintUploadSubmissionDiagnostics(gpuRuntime);

    device.WaitIdle();
    lowRoughnessOverride.Destroy();
    highRoughnessOverride.Destroy();
    residency.Shutdown();
    renderResources.Destroy();
    if (!::testing::Test::HasFailure()) {
        std::printf("[PASS] Rendered and presented imported model (%zu draw payload(s), %u "
                    "indices)\n",
                    drawPayloads.size(), drawnIndices);
    }
#endif
}

auto RunRealModelE2EIntegration(const duct::tests::rendering::GltfSample& sample)
    -> duct::tests::rendering::GpuTestOutcome {
    return RunRealModelGpuTest(sample, TestRenderImportedModel);
}

#if !defined(DUCT_REAL_MODEL_COMPARISON)
TEST(RealModelE2EIntegration, ImportsAndRendersRealGltfModel) {
    const auto entries = duct::tests::rendering::GltfSamples();
    const auto helmet = std::find_if(entries.begin(), entries.end(), [](const auto& sample) {
        return sample.name == "DamagedHelmet";
    });
    ASSERT_NE(helmet, entries.end());
    const auto outcome = RunRealModelE2EIntegration(*helmet);
    if (outcome.Status() == duct::tests::rendering::GpuTestOutcomeStatus::Skipped) {
        GTEST_SKIP() << outcome.Reason();
    }
    EXPECT_EQ(outcome.Status(), duct::tests::rendering::GpuTestOutcomeStatus::Passed)
        << outcome.Reason();
}
#endif

} // namespace duct::tests::rendering::real_model_fixture
