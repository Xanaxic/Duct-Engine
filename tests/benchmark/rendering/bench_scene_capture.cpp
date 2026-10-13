#include "engine/rendering/pipelines/forward/forward_geometry_pass.h"
#include "engine/rendering/pipelines/forward/forward_material_support.h"
#include "engine/rendering/pipelines/forward/forward_pipeline_frame_state.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline_internal.h"
#include "engine/rendering/pipelines/forward/forward_runtime_controls.h"

#include "engine/camera/camera_system.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/io/vfs.h"
#include "engine/core/math/quat.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_core/frame_context.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/rendering/mock_rhi_device.h"
#include "tests/shared/rendering/preview_sample_scene.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#ifndef DUCT_SHADER_PACKAGE_ROOT
#define DUCT_SHADER_PACKAGE_ROOT "../../../../shaders"
#endif

#ifndef DUCT_ENGINE_RESOURCE_DIR
#define DUCT_ENGINE_RESOURCE_DIR "resources/engine"
#endif

#include "allocation_probe.h"
#include "engine/rendering/scene_renderer/culling_system.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace {
void MountForwardPreviewResources(duct::io::VFS& vfs,
                                  duct::resource::AssetRegistry& assetRegistry) {
    auto mount = vfs.Mount(duct::io::MountDesc{
        .virtualRoot = "/engine",
        .physicalRoot = DUCT_ENGINE_RESOURCE_DIR,
        .priority = 200,
    });
    ASSERT_TRUE(mount.IsOk()) << mount.GetError().Message();

    const auto registerAsset = [&assetRegistry](duct::core::AssetId id, const char* path,
                                                std::uint64_t typeHash) {
        auto registered = assetRegistry.RegisterAsset(id, path, typeHash);
        ASSERT_TRUE(registered.IsOk()) << registered.GetError().Message();
    };
    registerAsset(duct::scene_renderer::kBrdfLutAssetId, duct::scene_renderer::kBrdfLutVfsPath,
                  duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash());
    registerAsset(duct::scene_renderer::kPreviewMeshAssetId,
                  duct::scene_renderer::kPreviewMeshVfsPath,
                  duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash());
    registerAsset(duct::scene_renderer::kPreviewTextureAssetId,
                  duct::scene_renderer::kPreviewTextureVfsPath,
                  duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash());
    registerAsset(duct::scene_renderer::kPreviewMaterialAssetId,
                  duct::scene_renderer::kPreviewMaterialVfsPath,
                  duct::resource::Traits<duct::resource::MaterialResource>::GetTypeHash());
}

auto AllocationInstrumentationEnabled() -> bool {
#if defined(_MSC_VER)
    char* setting = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&setting, &length, "DUCT_CAPTURE_PROFILE_ALLOCATIONS") != 0) {
        ADD_FAILURE() << "allocation profile environment query failed";
        return true;
    }
    const bool enabled = setting == nullptr || std::string_view(setting) != "off";
    std::free(setting);
    return enabled;
#else
    const char* setting = std::getenv("DUCT_CAPTURE_PROFILE_ALLOCATIONS");
    return setting == nullptr || std::string_view(setting) != "off";
#endif
}

struct Profile {
    bool instrument = true;
    double micros = 0;
    duct::tests::allocation_probe::Sample allocation{};
    template <class Function> void Measure(Function&& function) {
        if (instrument) {
            duct::tests::allocation_probe::Begin();
        }
        const auto start = std::chrono::steady_clock::now();
        function();
        const auto stop = std::chrono::steady_clock::now();
        const auto sample = instrument ? duct::tests::allocation_probe::End()
                                       : duct::tests::allocation_probe::Sample{};
        micros += std::chrono::duration<double, std::micro>(stop - start).count();
        allocation.allocations += sample.allocations;
        allocation.bytes += sample.bytes;
        allocation.peakLiveBytes = std::max(allocation.peakLiveBytes, sample.peakLiveBytes);
    }
    void Print(std::size_t count, const char* scenario, const char* phase, int frames) const {
        std::printf("PROFILE,%zu,%s,%s,%.3f,%.2f,%.2f,%llu\n", count, scenario, phase,
                    micros / frames, static_cast<double>(allocation.allocations) / frames,
                    static_cast<double>(allocation.bytes) / frames,
                    static_cast<unsigned long long>(allocation.peakLiveBytes));
    }
};

TEST(SceneCaptureProfile, MeasuresCaptureCullingAndMockGpuPrepare) {
    ASSERT_TRUE(duct::tests::allocation_probe::IsAvailable())
        << "Windows allocation profiling requires Debug CRT";
    const bool instrument = AllocationInstrumentationEnabled();
    std::printf("ALLOCATION_INSTRUMENTATION,%s\n", instrument ? "on" : "off");
    constexpr int kWarmup = 5;
    constexpr int kFrames = 20;
#if defined(_MSC_VER)
    std::puts("ALLOCATION_SCOPE,Debug CRT normal/client blocks including malloc; peak includes "
              "preexisting live blocks");
#else
    std::puts("ALLOCATION_SCOPE,C++ new allocations; peak includes allocations born in the "
              "measured interval");
#endif
    std::puts(
        "PROFILE,candidates,scenario,phase,mean_us,mean_allocations,mean_bytes,peak_live_bytes");
    for (const std::size_t count : {std::size_t{0}, std::size_t{100}, std::size_t{10000}}) {
        duct::tests::rendering::MockDevice device;
        device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
        duct::io::VFS vfs;
        duct::resource::Registry resources(vfs);
        duct::resource::AssetRegistry assets;
        MountForwardPreviewResources(vfs, assets);
        ASSERT_TRUE(duct::tests::rendering::LoadPreviewSampleResources(assets, resources).IsOk());
        duct::ecs::World world;
        duct::scene::World sceneWorld(world);
        duct::scene::ComputeWorldTransforms transforms(world);
        duct::camera::CameraSystem cameraSystem(world);
        duct::jobs::JobSystem jobs;
        ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{.workerCount = 2}).IsOk());
        std::vector<duct::ecs::EntityHandle> entities;
        auto addMesh = [&]() {
            auto created = sceneWorld.CreateEntity();
            EXPECT_TRUE(created.IsOk());
            auto entity = created.Unwrap();
            auto added = world.AddComponent<duct::scene::MeshRenderer>(entity);
            EXPECT_TRUE(added.IsOk());
            auto& mesh = added.Unwrap().get();
            mesh.meshRef.assetId = duct::scene_renderer::kPreviewMeshAssetId;
            mesh.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
            mesh.materials.back().assetId = duct::scene_renderer::kPreviewMaterialAssetId;
            return entity;
        };
        for (std::size_t i = 0; i < count; ++i) {
            entities.push_back(addMesh());
        }
        auto sourceResult = duct::scene_renderer::RenderSceneSource::Create({
            .mainWorld = {.world = &world,
                          .sceneWorld = &sceneWorld,
                          .computeWorldTransforms = &transforms,
                          .cameraSystem = &cameraSystem},
            .jobSystem = &jobs,
            .vfs = &vfs,
            .assetRegistry = &assets,
            .resourceRegistry = &resources,
        });
        ASSERT_TRUE(sourceResult.IsOk()) << sourceResult.GetError().Message();
        auto source = std::move(sourceResult).Unwrap();
        auto gpuResult = duct::gpu_runtime::Runtime::Create({.device = &device});
        ASSERT_TRUE(gpuResult.IsOk());
        auto gpu = std::move(gpuResult).Unwrap();
        auto libraryResult = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
        ASSERT_TRUE(libraryResult.IsOk());
        auto library = std::move(libraryResult).Unwrap();
        auto pipelineResult = duct::render_pipeline_forward::PipelineInstance::Create({
            .device = {.rhiDevice = &device,
                       .gpuRuntime = &gpu,
                       .assetRegistry = &assets,
                       .resourceRegistry = &resources,
                       .primaryPresentationTarget = device.PrimaryPresentationTarget()},
            .shaderLibrary = library,
            .options = {.environmentPolicy =
                            duct::render_pipeline_forward::EnvironmentPolicy::AllowNoEnvironment},
            .sceneSource = source.get(),
        });
        ASSERT_TRUE(pipelineResult.IsOk()) << pipelineResult.GetError().Message();
        auto pipeline = std::move(pipelineResult).Unwrap();
        duct::scene_renderer::CullingSystem culling(jobs);
        for (const char* scenario : {"static", "moving", "invisible", "remove_add"}) {
            Profile capture{.instrument = instrument};
            Profile cull{.instrument = instrument};
            Profile prepare{.instrument = instrument};
            for (int frame = -kWarmup; frame < kFrames; ++frame) {
                if (std::string_view(scenario) == "remove_add" && !entities.empty()) {
                    ASSERT_TRUE(sceneWorld.DestroyEntity(entities.back()).IsOk());
                    entities.back() = addMesh();
                }
                using duct::math::float3;
                using duct::math::float4x4;
                const float x = std::string_view(scenario) == "moving"
                                    ? static_cast<float>(frame % 5) * 0.1F
                                    : 0.0F;
                const bool invisible = std::string_view(scenario) == "invisible";
                const auto position = float3{x, 0, invisible ? -5.0F : 5.0F};
                const auto view =
                    float4x4::TryLookAt(position, position + float3{0, 0, -1}, float3{0, 1, 0})
                        .Unwrap();
                const auto projection =
                    float4x4::TryPerspective(duct::math::kPi / 4, 16.0F / 9.0F, 0.1F, 1000.0F)
                        .Unwrap();
                duct::scene_renderer::RenderSceneCaptureRequest request{
                    .serial = duct::render::FrameSerial{1},
                    .worldId = source->MainWorldId(),
                    .outputId = duct::render::OutputId{"profile.viewport"},
                    .extent = {.width = 1280, .height = 720},
                    .camera =
                        duct::scene_renderer::ExternalCameraRequest{
                            .view =
                                {
                                    .hasActiveCamera = true,
                                    .viewMatrix = view,
                                    .projectionMatrix = projection,
                                    .viewProjectionMatrix = projection * view,
                                    .cameraPosition = position,
                                }},
                };
                auto captureWork = [&]() {
                    auto result = source->Capture({request});
                    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
                };
                if (frame >= 0) {
                    capture.Measure(captureWork);
                } else {
                    captureWork();
                }
                auto published = source->ReadFrame(request.serial, request.outputId);
                ASSERT_TRUE(published.IsOk());
                const auto& frozen = published.Unwrap().get();
                ASSERT_EQ(frozen.scene.candidates.size(), count);
                ASSERT_EQ(frozen.visibility.items.GetItems().size(), invisible ? 0U : count);
                std::vector<duct::scene_renderer::CullingCandidate> candidates;
                for (const auto& candidate : frozen.scene.candidates) {
                    if (candidate.hasWorldBounds) {
                        candidates.push_back(
                            {candidate.sourceRuntimeEntity, candidate.worldBounds});
                    }
                }
                auto cullWork = [&]() {
                    auto result = culling.Run(frozen.view.camera, candidates);
                    EXPECT_TRUE(result.IsOk());
                };
                if (frame >= 0) {
                    cull.Measure(cullWork);
                } else {
                    cullWork();
                }
                duct::render::FrameToken token;
                duct::render::FrameSnapshot snapshot{.serial = request.serial};
                ASSERT_TRUE(
                    pipeline->BeginFrame({.snapshot = snapshot, .frameToken = token}).IsOk());
                ASSERT_TRUE(pipeline->SetFrameSettings({.serial = request.serial}).IsOk());
                duct::render::FrameContext context;
                auto prepareWork = [&]() {
                    auto result =
                        pipeline->Extract({.snapshot = snapshot, .frameContext = context});
                    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
                };
                if (frame >= 0) {
                    prepare.Measure(prepareWork);
                } else {
                    prepareWork();
                }
                ASSERT_TRUE(
                    pipeline->EndFrame({.serial = request.serial, .submitted = false}).IsOk());
                source->InvalidateFrame();
            }
            capture.Print(count, scenario, "capture", kFrames);
            cull.Print(count, scenario, "culling", kFrames);
            prepare.Print(count, scenario, "mock_gpu_prepare", kFrames);
        }
        pipeline->Shutdown();
        source.reset();
        ASSERT_TRUE(jobs.Shutdown().IsOk());
    }
}
TEST(SceneCaptureBenchmark, MultiviewStorageIsReusedAndRemovedViewsReleaseCapacity) {
    ASSERT_TRUE(duct::tests::allocation_probe::IsAvailable());
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountForwardPreviewResources(vfs, assets);
    ASSERT_TRUE(duct::tests::rendering::LoadPreviewSampleResources(assets, resources).IsOk());
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.workerCount = 2}).IsOk());
    constexpr std::size_t kEntities = 256;
    for (std::size_t i = 0; i < kEntities; ++i) {
        auto entity = sceneWorld.CreateEntity().Unwrap();
        auto& mesh = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
        mesh.meshRef.assetId = duct::scene_renderer::kPreviewMeshAssetId;
        mesh.materials = {{.assetId = duct::scene_renderer::kPreviewMaterialAssetId}};
    }
    for (std::size_t viewCount : {2U, 4U}) {
        auto created = duct::scene_renderer::RenderSceneSource::Create(
            {.mainWorld = {.world = &world,
                           .sceneWorld = &sceneWorld,
                           .computeWorldTransforms = &transforms},
             .jobSystem = &jobs,
             .vfs = &vfs,
             .assetRegistry = &assets,
             .resourceRegistry = &resources});
        ASSERT_TRUE(created.IsOk());
        auto source = std::move(created).Unwrap();
        std::vector<duct::scene_renderer::RenderSceneCaptureRequest> requests;
        for (std::size_t view = 0; view < viewCount; ++view) {
            requests.push_back({.serial = {1},
                                .worldId = source->MainWorldId(),
                                .outputId = {"capacity." + std::to_string(view)},
                                .extent = {128, 128},
                                .camera = duct::scene_renderer::ExternalCameraRequest{
                                    .view = {.hasActiveCamera = true}}});
        }
        duct::tests::allocation_probe::Begin();
        ASSERT_TRUE(source->Capture(requests).IsOk());
        struct Storage {
            const void* candidates;
            const void* items;
            const void* visibility;
        };
        std::vector<Storage> storage;
        for (const auto& request : requests) {
            const auto& frame = source->ReadFrame(request.serial, request.outputId).Unwrap().get();
            ASSERT_EQ(frame.scene.candidates.size(), kEntities);
            ASSERT_EQ(frame.visibility.items.GetItems().size(), kEntities);
            storage.push_back({frame.scene.candidates.data(),
                               frame.visibility.items.GetItems().data(),
                               frame.visibility.items.GetVisibilitySet().GetEntries().data()});
        }
        const auto frozen =
            source->ReadFrame(requests[0].serial, requests[0].outputId).Unwrap().get();
        for (int iteration = 0; iteration < 8; ++iteration) {
            const auto before = duct::tests::allocation_probe::Read();
            ASSERT_TRUE(source->Capture(requests).IsOk());
            const auto after = duct::tests::allocation_probe::Read();
            std::printf("views=%zu frame=%d allocations=%llu bytes=%llu live=%llu\n", viewCount,
                        iteration,
                        static_cast<unsigned long long>(after.allocations - before.allocations),
                        static_cast<unsigned long long>(after.bytes - before.bytes),
                        static_cast<unsigned long long>(after.liveBytes));
            for (std::size_t view = 0; view < viewCount; ++view) {
                const auto& frame =
                    source->ReadFrame(requests[view].serial, requests[view].outputId)
                        .Unwrap()
                        .get();
                EXPECT_EQ(frame.scene.candidates.data(), storage[view].candidates);
                EXPECT_EQ(frame.visibility.items.GetItems().data(), storage[view].items);
                EXPECT_EQ(frame.visibility.items.GetVisibilitySet().GetEntries().data(),
                          storage[view].visibility);
                EXPECT_NE(frame.scene.candidates.data(), frozen.scene.candidates.data());
            }
        }
        const auto beforeRemoval = duct::tests::allocation_probe::Read();
        const auto removed = requests.back();
        requests.resize(1);
        ASSERT_TRUE(source->Capture(requests).IsOk());
        const auto afterRemoval = duct::tests::allocation_probe::Read();
        std::printf(
            "views=%zu -> 1 released_bytes=%llu\n", viewCount,
            static_cast<unsigned long long>(beforeRemoval.liveBytes - afterRemoval.liveBytes));
        EXPECT_LE(afterRemoval.liveBytes + (viewCount - 1) * kEntities *
                                               sizeof(duct::scene_renderer::RenderSceneCandidate),
                  beforeRemoval.liveBytes);
        EXPECT_TRUE(source->ReadFrame(removed.serial, removed.outputId).IsErr());
        EXPECT_EQ(source->ReadFrame(requests[0].serial, requests[0].outputId)
                      .Unwrap()
                      .get()
                      .scene.candidates.data(),
                  storage[0].candidates);
        EXPECT_EQ(frozen.visibility.items.GetItems().size(), kEntities);
        source.reset();
        [[maybe_unused]] const auto sample = duct::tests::allocation_probe::End();
    }
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}
TEST(SceneCaptureProfile, WholeWorldCloneAcrossRootShapes) {
    constexpr int kIterations = 3;
    for (const bool hierarchy : {false, true}) {
        for (const std::size_t count : {1000U, 2000U, 4000U}) {
            duct::ecs::World sourceWorld;
            duct::scene::World source(sourceWorld);
            ASSERT_TRUE(source.InitializeSnapshotCodecs().IsOk());
            auto root = duct::ecs::EntityHandle::Null();
            for (std::size_t index = 0; index < count; ++index) {
                auto created = source.CreateEntity();
                ASSERT_TRUE(created.IsOk());
                ASSERT_TRUE(source.SetTransform(created.Unwrap(), {}).IsOk());
                if (index == 0)
                    root = created.Unwrap();
                else if (hierarchy)
                    ASSERT_TRUE(source.SetParent(created.Unwrap(), root).IsOk());
            }
            Profile profile{.instrument = AllocationInstrumentationEnabled()};
            for (int iteration = 0; iteration < kIterations; ++iteration) {
                duct::ecs::World targetWorld;
                duct::scene::World target(targetWorld);
                ASSERT_TRUE(target.InitializeSnapshotCodecs().IsOk());
                profile.Measure([&] {
                    auto cloned = source.CloneTo(target);
                    ASSERT_TRUE(cloned.IsOk()) << cloned.GetError().Message();
                });
                ASSERT_EQ(target.EntityCount(), count);
                ASSERT_EQ(source.EntityCount(), count);
            }
            profile.Print(count, hierarchy ? "subtree" : "flat-roots", "world-clone", kIterations);
        }
    }
}

} // namespace
