#include "real_model_fixture.h"

namespace duct::tests::rendering::real_model_fixture {

#if defined(DUCT_FORWARD_REAL_MODEL_GOLDEN)
[[nodiscard, maybe_unused]] auto FindCalibrationSurface(const duct::resource::MeshResource& mesh,
                                                        duct::math::float3 center,
                                                        duct::math::Ray ray)
    -> std::optional<CalibrationSurface> {
    const auto vertices = mesh.GetVertices();
    const auto indices = mesh.GetIndices();
    std::optional<CalibrationSurface> nearest;
    float distance = (std::numeric_limits<float>::max)();
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        const duct::math::Triangle triangle{vertices[indices[i]].position - center,
                                            vertices[indices[i + 1]].position - center,
                                            vertices[indices[i + 2]].position - center};
        float t, u, v;
        if (!duct::math::IntersectRayTriangle(ray, triangle, t, u, v) || t >= distance)
            continue;
        auto normal = duct::math::Normalize(
            duct::math::Cross(triangle.v1 - triangle.v0, triangle.v2 - triangle.v0));
        if (duct::math::Dot(normal, ray.direction) > 0.0F)
            normal = -normal;
        nearest = CalibrationSurface{ray.origin + t * ray.direction, normal};
        distance = t;
    }
    return nearest;
}

// GTest fatal assertions stay in a void recording body; both callers receive the owned image.
// A failure retains its original assertion and prevents either comparison or PNG publication.
auto RenderImportedModelImage(duct::platform::Platform& platform, duct::platform::Window& window,
                              duct::rhi::Device& device,
                              duct::rhi::PresentationTargetHandle primaryTarget,
                              duct::gpu_runtime::Runtime& gpuRuntime,
                              const duct::tests::rendering::GltfSample& sample,
                              duct::tests::rendering::GpuFailureEvidence* failureEvidence,
                              const RealModelImageSettings& settings)
    -> duct::Result<RealModelCaptureImage> {
    RealModelCaptureImage forwardCapture;
    const auto render = [&] {
        auto tempDirResult = duct::tests::TempDir::Create("gpu_real_model_e2e");
        ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
        auto tempDir = std::move(tempDirResult).Unwrap();
        const auto modelPath = sample.ModelPath(DUCT_GLTF_SAMPLE_ASSETS_DIR);
        auto sourceBytesResult = ReadBinaryFileBytes(modelPath);
        ASSERT_TRUE(sourceBytesResult.IsOk()) << sourceBytesResult.GetError().Message();
        auto sourceBytes = std::move(sourceBytesResult).Unwrap();
        const auto sourceContentHash =
            duct::core::Sha256(std::span<const std::byte>{sourceBytes.data(), sourceBytes.size()});

        auto copyResult = duct::tests::rendering::CopyGltfSample(
            sample, DUCT_GLTF_SAMPLE_ASSETS_DIR, tempDir.Path());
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

        duct::core::AssetId meshAssetId;
        duct::resource::AssetManifest manifest;
        duct::asset_importer::SidecarOutputResult sidecarData;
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
        meshAssetId = meshAssetIdResult.Unwrap();

        duct::jobs::JobSystem importJobs;
        ASSERT_TRUE(importJobs.Initialize({}).IsOk());
        auto sidecarResult = duct::asset_importer::BuildSidecarOutputs(
            importData, sourcePath, meshOutputPath, sourceContentHash,
            duct::asset_importer::BuildImporterProfile(
                duct::asset_importer::kDefaultImporterProfile),
            assetDatabase, {}, &importJobs);
        auto stoppedImportJobs = importJobs.Shutdown();
        ASSERT_TRUE(stoppedImportJobs.IsOk()) << duct::FormatError(stoppedImportJobs.GetError());
        ASSERT_TRUE(sidecarResult.IsOk()) << sidecarResult.GetError().Message();
        sidecarData = std::move(sidecarResult).Unwrap();

        for (const auto& warning : sidecarData.warnings) {
            std::printf("[INFO] Sidecar warning: %s\n", warning.c_str());
        }
        for (const auto& plan : sidecarData.plans) {
            WriteBinaryFile(plan.finalPath, *plan.bytes);
        }

        auto meshArtifactResult = assetDatabase.RecordArtifact(
            meshAssetId, sourceContentHash,
            duct::asset_importer::BuildImporterProfile(
                duct::asset_importer::kDefaultImporterProfile),
            std::string(duct::asset_importer::kImporterPlatform), "ductmesh.v3", meshOutputPath);
        ASSERT_TRUE(meshArtifactResult.IsOk()) << meshArtifactResult.GetError().Message();
        const auto meshArtifactId = std::move(meshArtifactResult).Unwrap();

        const auto manifestPath = duct::asset_importer::MakeManifestOutputPath(meshOutputPath);
        auto manifestResult = duct::asset_importer::BuildImportManifest(
            meshAssetId, meshArtifactId, sidecarData.assetInfos, meshOutputPath, manifestPath);
        ASSERT_TRUE(manifestResult.IsOk()) << manifestResult.GetError().Message();
        manifest = std::move(manifestResult).Unwrap();

        const auto* materialInfo = FindProducedAssetInfo(
            sidecarData.assetInfos, duct::resource::asset_kind_ids::kMaterial, 0);
        ASSERT_NE(materialInfo, nullptr);

        duct::io::VFS vfs;
        duct::io::MountDesc mount;
        mount.virtualRoot = "/sample";
        mount.physicalRoot = tempDir.Path();
        auto mountResult = vfs.Mount(mount);
        ASSERT_TRUE(mountResult.IsOk()) << mountResult.GetError().Message();

        duct::resource::AssetRegistry assetRegistry;
        auto engineResourceRootResult = ResolveEngineResourceRootForRealModelTest();
        ASSERT_TRUE(engineResourceRootResult.IsOk())
            << engineResourceRootResult.GetError().Message();
        auto engineMountResult = duct::app::InitializeEngineResources(
            assetRegistry, vfs, engineResourceRootResult.Unwrap());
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

        for (const auto& info : sidecarData.assetInfos) {
            if (info.kind == duct::resource::asset_kind_ids::kMaterial) {
                auto loaded = LoadRegisteredAsset<duct::resource::MaterialResource>(
                    assetRegistry, registry, info.assetId);
                ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
                auto material = registry.Get<duct::resource::MaterialResource>(loaded.Unwrap());
                ASSERT_TRUE(material.IsOk()) << material.GetError().Message();
                std::printf("[INFO] Material slot %u: alphaMode=%u cutoff=%.3f doubleSided=%u\n",
                            info.slot,
                            static_cast<unsigned>(material.Unwrap().get().GetAlphaMode()),
                            static_cast<double>(material.Unwrap().get().GetAlphaCutoff()),
                            static_cast<unsigned>(material.Unwrap().get().IsDoubleSided()));
            } else {
                auto loaded = LoadRegisteredAsset<duct::resource::TextureResource>(
                    assetRegistry, registry, info.assetId);
                ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
            }
        }

        auto materialLoad = LoadRegisteredAsset<duct::resource::MaterialResource>(
            assetRegistry, registry, materialInfo->assetId);
        ASSERT_TRUE(materialLoad.IsOk()) << materialLoad.GetError().Message();
        auto materialHandle = std::move(materialLoad).Unwrap();
        auto materialGet = registry.Get<duct::resource::MaterialResource>(materialHandle);
        ASSERT_TRUE(materialGet.IsOk()) << materialGet.GetError().Message();

        // Round-trip preserves geometry exactly.
        EXPECT_EQ(loadedMesh.GetVertexCount(), importedVerts);
        EXPECT_EQ(loadedMesh.GetIndexCount(), importedIndices);
        EXPECT_EQ(loadedMesh.GetSubMeshes().size(), importData.mesh.GetSubMeshes().size());

        const auto& bounds = loadedMesh.GetBoundingBox();
        const auto boundsCenter = duct::math::Center(bounds);
        const auto boundsRadius = (std::max)(duct::math::Length(duct::math::Extents(bounds)), 0.5F);
        const float auxiliaryViewDistance = boundsRadius * 3.25F;
        auto cameraDistance = auxiliaryViewDistance;
        duct::math::float3 cameraPosition{0, 0, cameraDistance};
        duct::math::float3 cameraTarget{};
        auto cameraRotation = duct::math::Quat::Identity();
        auto cameraFovY = duct::camera::CameraComponent{}.fovY;
        float cameraNear = 0.1F;
        float cameraFar = (std::max)(100.0F, cameraDistance + boundsRadius * 8.0F);
        if (settings.camera.has_value()) {
            const auto& camera = *settings.camera;
            const auto fit = duct::editor::FrameCameraBounds(bounds, camera.forward, camera.fovY,
                                                             camera.fovY, 1e-3F);
            cameraDistance = camera.distance.value_or(fit.distance * 1.05F);
            cameraTarget = camera.target;
            cameraPosition = cameraTarget - camera.forward * cameraDistance;
            auto rotation = duct::math::TryLookRotation(-camera.forward);
            ASSERT_TRUE(rotation.IsOk()) << rotation.GetError().Message();
            cameraRotation = rotation.Unwrap();
            cameraFovY = camera.fovY;
            cameraNear = (std::max)(fit.radius * 0.001F, 0.0001F);
            cameraFar = cameraDistance + fit.radius * 4.0F;
        }
        if (settings.editorClipPlanes) {
            cameraNear = 0.1F;
            cameraFar = 1000.0F;
        }
        std::printf("[INFO] Mesh bounds: min(%.3f, %.3f, %.3f) max(%.3f, %.3f, %.3f), "
                    "center(%.3f, %.3f, %.3f), radius %.3f, cameraZ %.3f\n",
                    static_cast<double>(bounds.min.x), static_cast<double>(bounds.min.y),
                    static_cast<double>(bounds.min.z), static_cast<double>(bounds.max.x),
                    static_cast<double>(bounds.max.y), static_cast<double>(bounds.max.z),
                    static_cast<double>(boundsCenter.x), static_cast<double>(boundsCenter.y),
                    static_cast<double>(boundsCenter.z), static_cast<double>(boundsRadius),
                    static_cast<double>(cameraDistance));

        duct::ecs::World world;
        const bool night = settings.calibration.has_value();
        std::optional<CalibrationSurface> pointSurface, spotSurface;
        std::optional<CalibrationSurface> pointTwoMeters, spotReceiver;

        auto renderableEntity = world.CreateEntity();
        {
            duct::scene::Transform transform;
            transform.position = -boundsCenter;
            EXPECT_TRUE(
                world.AddComponent<duct::scene::Transform>(renderableEntity, transform).IsOk());
            duct::scene::TransformDirty dirty{true};
            EXPECT_TRUE(
                world.AddComponent<duct::scene::TransformDirty>(renderableEntity, dirty).IsOk());
            duct::scene::LocalToWorld ltw;
            EXPECT_TRUE(
                world.AddComponent<duct::scene::LocalToWorld>(renderableEntity, ltw).IsOk());

            duct::scene::MeshRenderer meshRenderer;
            meshRenderer.meshRef.assetId = meshAssetId;
            auto materials = duct::tests::rendering::SelectMeshMaterials(
                importData.materialSlotCount, sidecarData.assetInfos);
            ASSERT_TRUE(materials.IsOk()) << materials.GetError().Message();
            for (const auto& id : materials.Unwrap()) {
                meshRenderer.materials.push_back(
                    duct::resource::Ref<duct::resource::MaterialResource>{.assetId = id});
            }
            meshRenderer.visible = true;
            EXPECT_TRUE(
                world.AddComponent<duct::scene::MeshRenderer>(renderableEntity, meshRenderer)
                    .IsOk());
        }
        duct::tests::scene::QueueTransformDirty(world, renderableEntity);

        auto cameraEntity = world.CreateEntity();
        {
            duct::scene::Transform camTransform;
            camTransform.position = cameraPosition;
            camTransform.rotation = cameraRotation;
            EXPECT_TRUE(
                world.AddComponent<duct::scene::Transform>(cameraEntity, camTransform).IsOk());
            duct::scene::TransformDirty camDirty{true};
            EXPECT_TRUE(
                world.AddComponent<duct::scene::TransformDirty>(cameraEntity, camDirty).IsOk());
            duct::scene::LocalToWorld camLtw;
            EXPECT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(cameraEntity, camLtw).IsOk());

            duct::camera::CameraComponent cameraComp;
            cameraComp.active = true;
            cameraComp.fovY = cameraFovY;
            cameraComp.nearPlane = cameraNear;
            cameraComp.farPlane = cameraFar;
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
            EXPECT_TRUE(
                world.AddComponent<duct::scene::LocalToWorld>(lightEntity, lightPose).IsOk());
            light.castsShadow = settings.shadows;
            light.shadowDepthBias = settings.shadowDepthBias;
            light.shadowNormalOffset = settings.shadowNormalOffset;
            light.intensity = night ? 0.0F : 4.0F;
            light.ambientStrength = 0.12F;
            EXPECT_TRUE(
                world.AddComponent<duct::scene::DirectionalLight>(lightEntity, light).IsOk());
        }

        auto environmentEntity = world.CreateEntity();
        if (!night) {
            duct::scene::EnvironmentComponent environment;
            environment.environment.assetId = duct::scene_renderer::kDefaultEnvironmentAssetId;
            environment.isActive = true;
            EXPECT_TRUE(
                world
                    .AddComponent<duct::scene::EnvironmentComponent>(environmentEntity, environment)
                    .IsOk());
        }

        if (night) {
            using namespace duct::math;
            const auto wallRay = Normalize(float3{-1, -0.04F, 0.54F});
            // Start in the aisle, beyond the back of the trim immediately in front of this camera.
            pointSurface = FindCalibrationSurface(loadedMesh, boundsCenter,
                                                  {cameraPosition + 0.2F * wallRay, wallRay});
            spotSurface =
                FindCalibrationSurface(loadedMesh, boundsCenter, {{4.2F, -3.7F, 3.25F}, {0, 1, 0}});
            ASSERT_TRUE(pointSurface.has_value());
            ASSERT_TRUE(spotSurface.has_value());
            const auto makeLight = [&](const CalibrationSurface& surface, float offset) {
                auto entity = world.CreateEntity();
                EXPECT_TRUE(
                    world
                        .AddComponent<duct::scene::SceneId>(
                            entity, duct::scene::SceneId{duct::core::GenerateSceneEntityIdV4()})
                        .IsOk());
                duct::scene::Transform pose;
                pose.position = surface.position + offset * surface.inwardNormal;
                pose.rotation = TryFromToRotation({0, 0, 1}, surface.inwardNormal).Unwrap();
                EXPECT_TRUE(world.AddComponent<duct::scene::Transform>(entity, pose).IsOk());
                EXPECT_TRUE(world
                                .AddComponent<duct::scene::TransformDirty>(
                                    entity, duct::scene::TransformDirty{true})
                                .IsOk());
                EXPECT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
                duct::tests::scene::QueueTransformDirty(world, entity);
                return entity;
            };
            const auto& params = *settings.calibration;
            const auto alongWall = Normalize(Cross(pointSurface->inwardNormal, float3{0, 1, 0}));
            const auto twoMeterTarget =
                pointSurface->position -
                std::sqrt(4.0F - params.pointOffset * params.pointOffset) * alongWall;
            pointTwoMeters = FindCalibrationSurface(
                loadedMesh, boundsCenter,
                {twoMeterTarget + 0.15F * pointSurface->inwardNormal, -pointSurface->inwardNormal});
            ASSERT_TRUE(pointTwoMeters.has_value());
            EXPECT_NEAR(
                Length(pointTwoMeters->position -
                       (pointSurface->position + params.pointOffset * pointSurface->inwardNormal)),
                2.0F, 0.025F);
            const auto point = makeLight(*pointSurface, params.pointOffset);
            const auto spot = makeLight(*spotSurface, 0.1F);
            spotReceiver =
                FindCalibrationSurface(loadedMesh, boundsCenter,
                                       {spotSurface->position + 0.1F * spotSurface->inwardNormal,
                                        spotSurface->inwardNormal});
            ASSERT_TRUE(spotReceiver.has_value());
            ASSERT_TRUE(world
                            .AddComponent<duct::scene::PointLight>(
                                point, duct::scene::PointLight{.color = {1, 1, 1},
                                                               .intensity = params.candela,
                                                               .range = 5.0F,
                                                               .enabled = params.candela != 0.0F})
                            .IsOk());
            ASSERT_TRUE(world
                            .AddComponent<duct::scene::SpotLight>(
                                spot, duct::scene::SpotLight{.color = {1, 1, 1},
                                                             .intensity = params.candela,
                                                             .range = 5.0F,
                                                             .innerHalfAngle = kPi / 9,
                                                             .outerHalfAngle = kPi / 6,
                                                             .enabled = params.candela != 0.0F})
                            .IsOk());
        }

        if (settings.bakeReflections || settings.bakeIrradiance) {
            for (auto entity : {renderableEntity, lightEntity, environmentEntity})
                ASSERT_TRUE(
                    world
                        .AddComponent<duct::scene::SceneId>(
                            entity, duct::scene::SceneId{duct::core::GenerateSceneEntityIdV4()})
                        .IsOk());
            duct::scene::Transform lightTransform;
            lightTransform.rotation =
                world.TryGetComponent<duct::scene::LocalToWorld>(lightEntity)->rotation;
            ASSERT_TRUE(
                world.AddComponent<duct::scene::Transform>(lightEntity, lightTransform).IsOk());
            ASSERT_TRUE(world
                            .AddComponent<duct::scene::TransformDirty>(
                                lightEntity, duct::scene::TransformDirty{true})
                            .IsOk());
            ASSERT_TRUE(world.AddComponent<duct::scene::Transform>(environmentEntity).IsOk());
            ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(environmentEntity).IsOk());
            ASSERT_TRUE(world
                            .AddComponent<duct::scene::TransformDirty>(
                                environmentEntity, duct::scene::TransformDirty{true})
                            .IsOk());
            duct::scene::World author(world);
            ASSERT_TRUE(author.RebuildIndices().IsOk());
            const duct::math::float3 centers[]{{0, -3.4F, 4.5F}, {0, .1F, 0}};
            const duct::math::float3 sizes[]{{22, 4.8F, 4}, {22, 11.8F, 4.8F}};
            const duct::math::float3 captures[]{{0, -4.2F, 3.7F}, {0, -3, 0}};
            for (std::size_t i = 0; i < (settings.bakeReflections ? 2U : 0U); ++i) {
                auto entity = author.CreateEntity();
                ASSERT_TRUE(entity.IsOk());
                ASSERT_TRUE(
                    author
                        .SetTransform(entity.Unwrap(), {.position = centers[i], .scale = sizes[i]})
                        .IsOk());
                ASSERT_TRUE(
                    world
                        .AddComponent<duct::scene::ReflectionProbe>(
                            entity.Unwrap(),
                            duct::scene::ReflectionProbe{.captureOffset = captures[i] - centers[i],
                                                         .blendDistance = i == 0 ? .7F : 1.F})
                        .IsOk());
            }
        }
        if (settings.bakeIrradiance) {
            duct::scene::World author(world);
            ASSERT_TRUE(author.RebuildIndices().IsOk());
            const auto entity = author.CreateEntity().Unwrap();
            ASSERT_TRUE(
                author.SetTransform(entity, {.position = {0, 0, 0}, .scale = {30, 16, 18}}).IsOk());
            ASSERT_TRUE(world
                            .AddComponent<duct::scene::IrradianceVolume>(
                                entity, duct::scene::IrradianceVolume{.spacing = 8})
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
        auto environmentDataResult =
            world.GetSingleton<duct::scene_renderer::RenderEnvironmentData>();
        ASSERT_TRUE(environmentDataResult.IsOk()) << environmentDataResult.GetError().Message();
        const auto& environmentData = environmentDataResult.Unwrap().get();
        if (!night) {
            auto environmentStatusResult = ValidateRealModelEnvironmentData(environmentData);
            ASSERT_TRUE(environmentStatusResult.IsOk())
                << environmentStatusResult.GetError().Message();
        }

        ASSERT_NE(failureEvidence, nullptr);
        auto captureStarted = failureEvidence->MarkCaptureStarted();
        ASSERT_TRUE(captureStarted.IsOk()) << captureStarted.GetError().Message();
        auto forwardRuntimeResult = RenderForwardRealModelGoldenFrames(
            platform, window, device, primaryTarget, gpuRuntime, vfs, assetRegistry, registry,
            world, cwt, camSys, 1, (std::max)(cameraDistance, auxiliaryViewDistance),
            forwardCapture, settings.extent, settings.indirectLightingView,
            settings.bakeReflections || settings.bakeIrradiance, night);
        ASSERT_TRUE(forwardRuntimeResult.IsOk()) << forwardRuntimeResult.GetError().Message();
        PrintUploadSubmissionDiagnostics(gpuRuntime);
        const auto uploadDiagnostics = gpuRuntime.CaptureUploadSubmissionDiagnostics();
        if (!settings.bakeReflections && !settings.bakeIrradiance) {
            EXPECT_EQ(uploadDiagnostics.blockingSubmissionCount, 1U)
                << "real-model startup uploads must remain one explicit blocking batch";
            EXPECT_GT(uploadDiagnostics.stagingCopyOperationCount, 1U);
            EXPECT_EQ(uploadDiagnostics.maxCopyOperationsPerSubmission,
                      uploadDiagnostics.stagingCopyOperationCount)
                << "all real-model startup copies must remain consolidated in one submission";
        } else {
            EXPECT_GT(uploadDiagnostics.blockingSubmissionCount, 1U);
        }

        std::ostringstream cameraRecord;
        cameraRecord << "{\"sample\":\"" << sample.name << "\",\"width\":" << settings.extent.width
                     << ",\"height\":" << settings.extent.height
                     << ",\"fovYRadians\":" << cameraFovY << ",\"position\":[" << cameraPosition.x
                     << ',' << cameraPosition.y << ',' << cameraPosition.z
                     << "],\"rotationQuaternion\":[" << cameraRotation.x << ',' << cameraRotation.y
                     << ',' << cameraRotation.z << ',' << cameraRotation.w << "],\"target\":["
                     << cameraTarget.x << ',' << cameraTarget.y << ',' << cameraTarget.z
                     << "],\"sourceBoundsCenter\":[" << boundsCenter.x << ',' << boundsCenter.y
                     << ',' << boundsCenter.z << "],\"near\":" << cameraNear
                     << ",\"far\":" << cameraFar
                     << ",\"shadows\":" << (settings.shadows ? "true" : "false")
                     << ",\"depthBiasTexels\":" << settings.shadowDepthBias
                     << ",\"normalOffsetTexels\":" << settings.shadowNormalOffset;
        if (night) {
            const auto writeVec = [&](std::string_view name, duct::math::float3 v) {
                cameraRecord << ",\"" << name << "\":[" << v.x << ',' << v.y << ',' << v.z << ']';
            };
            cameraRecord << ",\"case\":\"" << settings.calibration->label << '"'
                         << ",\"candela\":" << settings.calibration->candela
                         << ",\"pointOffsetMeters\":" << settings.calibration->pointOffset
                         << ",\"spotOffsetMeters\":0.1,\"rangeMeters\":5,\"exposure\":1"
                         << ",\"ambientStrength\":0.12,\"environment\":false";
            writeVec("pointSurface", pointSurface->position);
            writeVec("pointNormal", pointSurface->inwardNormal);
            writeVec("pointTwoMeters", pointTwoMeters->position);
            writeVec("spotSurface", spotSurface->position);
            writeVec("spotAxis", spotSurface->inwardNormal);
            writeVec("spotReceiver", spotReceiver->position);
        }
        cameraRecord << "}\n";
        forwardCapture.cameraRecord = cameraRecord.str();
    };
    render();
    if (::testing::Test::HasFailure()) {
        return duct::Result<RealModelCaptureImage>::Err(
            ErrorCode::InvalidData, "Real model rendering reported a test failure",
            duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<RealModelCaptureImage>::Ok(std::move(forwardCapture));
}

#if !defined(DUCT_REAL_MODEL_COMPARISON)
void TestRenderModelGolden(duct::platform::Platform& platform, duct::platform::Window& window,
                           duct::rhi::Device& device,
                           duct::rhi::PresentationTargetHandle primaryTarget,
                           duct::gpu_runtime::Runtime& gpuRuntime,
                           const duct::tests::rendering::GltfSample& sample,
                           duct::tests::rendering::GpuFailureEvidence* failureEvidence) {
    auto rendered = RenderImportedModelImage(platform, window, device, primaryTarget, gpuRuntime,
                                             sample, failureEvidence, {});
    if (rendered.IsErr()) {
        PrintResultError("Forward golden rendering", rendered);
        return;
    }
    const auto forwardCapture = std::move(rendered).Unwrap();
    ASSERT_EQ(forwardCapture.width, kRealModelCaptureWidth);
    ASSERT_EQ(forwardCapture.height, kRealModelCaptureHeight);
    ASSERT_EQ(forwardCapture.pixels.size(), kRealModelCaptureByteCount);
    auto actualEvidence = failureEvidence->WriteRgba8Ppm(
        "actual/viewport.ppm", forwardCapture.width, forwardCapture.height, forwardCapture.pixels);
    ASSERT_TRUE(actualEvidence.IsOk()) << actualEvidence.GetError().Message();

    const auto backend = device.GetBackend() == duct::rhi::Backend::D3D12 ? "d3d12" : "vulkan";
    const auto actualRoot = std::filesystem::path(DUCT_REAL_MODEL_ACTUAL_DIR) / backend;
    const auto filename = sample.name + ".ppm";
    const std::string header = "P6\n" + std::to_string(forwardCapture.width) + " " +
                               std::to_string(forwardCapture.height) + "\n255\n";
    std::vector<std::byte> ppm;
    const auto headerBytes = std::as_bytes(std::span{header.data(), header.size()});
    ppm.insert(ppm.end(), headerBytes.begin(), headerBytes.end());
    for (std::size_t i = 0; i < forwardCapture.pixels.size(); i += 4) {
        ppm.insert(ppm.end(), forwardCapture.pixels.begin() + i,
                   forwardCapture.pixels.begin() + i + 3);
    }
    auto writeActual =
        duct::tests::rendering::detail::WriteEvidenceBytes(actualRoot, filename, ppm);
    ASSERT_TRUE(writeActual.IsOk()) << writeActual.GetError().Message();
    const auto baseline = std::filesystem::path(DUCT_REAL_MODEL_BASELINE_DIR) / backend / filename;
    const std::string metadata = "{\"sample\":\"" + sample.name +
                                 "\",\"comparison\":\"exact-rgb-ppm\",\"baseline\":\"" +
                                 baseline.generic_string() + "\"}\n";
    auto comparison = failureEvidence->WriteText("metadata/comparison.json", metadata);
    ASSERT_TRUE(comparison.IsOk()) << comparison.GetError().Message();
    auto ready = failureEvidence->MarkEvidenceReady();
    ASSERT_TRUE(ready.IsOk()) << ready.GetError().Message();
    ASSERT_TRUE(std::filesystem::is_regular_file(baseline))
        << "Missing golden baseline: " << baseline << "; actual image: " << actualRoot / filename;
    auto expected = ReadBinaryFileBytes(baseline);
    ASSERT_TRUE(expected.IsOk()) << expected.GetError().Message();
    EXPECT_EQ(expected.Unwrap(), ppm) << "Golden image differs; actual: " << actualRoot / filename;
    auto completed = failureEvidence->MarkCompleted();
    EXPECT_TRUE(completed.IsOk()) << completed.GetError().Message();
    return;
}
#endif
#endif

#if defined(DUCT_FORWARD_REAL_MODEL_GOLDEN) && !defined(DUCT_REAL_MODEL_COMPARISON)
auto RunRealModelGoldenIntegration(const duct::tests::rendering::GltfSample& sample)
    -> duct::tests::rendering::GpuTestOutcome {
    return RunRealModelGpuTest(sample, TestRenderModelGolden);
}
#endif

#if defined(DUCT_FORWARD_REAL_MODEL_GOLDEN) && !defined(DUCT_REAL_MODEL_COMPARISON)
TEST(RealModelViewportGrid, AxialGridIsVisibleAndDoesNotChangeTheOtherView) {
    const auto samples = duct::tests::rendering::GltfSamples();
    const auto helmet =
        std::ranges::find(samples, "DamagedHelmet", &duct::tests::rendering::GltfSample::name);
    ASSERT_NE(helmet, samples.end());
    const auto outcome =
        RunRealModelGpuTest(*helmet, [](auto& platform, auto& window, auto& device, auto target,
                                        auto& gpu, const auto& sample, auto* evidence) {
            const auto result = RenderImportedModelImage(platform, window, device, target, gpu,
                                                         sample, evidence, {});
            ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
        });
    if (outcome.Status() == duct::tests::rendering::GpuTestOutcomeStatus::Skipped)
        GTEST_SKIP() << outcome.Reason();
    EXPECT_EQ(outcome.Status(), duct::tests::rendering::GpuTestOutcomeStatus::Passed)
        << outcome.Reason();
}

class RealModelGolden : public ::testing::TestWithParam<duct::tests::rendering::GltfSample> {};

TEST_P(RealModelGolden, ImportsRendersAndMatchesBaseline) {
    const auto outcome = RunRealModelGoldenIntegration(GetParam());
    if (outcome.Status() == duct::tests::rendering::GpuTestOutcomeStatus::Skipped) {
        GTEST_SKIP() << outcome.Reason();
    }
    EXPECT_EQ(outcome.Status(), duct::tests::rendering::GpuTestOutcomeStatus::Passed)
        << outcome.Reason();
}

auto GoldenManifestSamples() -> std::vector<duct::tests::rendering::GltfSample> {
    auto samples = duct::tests::rendering::GltfSamples();
    std::erase_if(samples, [](const auto& sample) { return !sample.IsGoldenEligible(); });
    return samples;
}

INSTANTIATE_TEST_SUITE_P(Manifest, RealModelGolden, ::testing::ValuesIn(GoldenManifestSamples()),
                         [](const auto& info) { return info.param.name; });
#endif

} // namespace duct::tests::rendering::real_model_fixture
