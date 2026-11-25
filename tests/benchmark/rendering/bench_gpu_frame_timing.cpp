#include "engine/application/application.h"
#include "engine/application/engine_context.h"
#include "engine/application/product_render_frame_driver.h"
#include "engine/application/scene_render_path_adapter.h"
#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/io/vfs.h"
#include "engine/core/math/geometry.h"
#include "engine/core/profiler/profiler.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/platform/timer.h"
#include "engine/rendering/pipelines/forward/forward_light_clusters.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/rendering/scene_renderer/render_lighting_system.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/camera_view.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/viewport.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "gltf_sample_manifest_data.h"
#include "tests/benchmark/rendering/frame_timing_statistics.h"
#include "tests/benchmark/rendering/gpu_benchmark_content.h"
#include "tests/shared/reflection_probe_fixture.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_importer/material_asset_output.h"
#include "tools/asset_importer/mesh_import.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#ifdef _MSC_VER
#include <crtdbg.h>
#endif

namespace {
using namespace duct;

// Owner-thread CPU accounting excludes blocked Present/fence and scheduler time.
// Per-frame accounting can be quantized; paired run means are the comparison unit.
auto ReadThreadCpuNs() -> Result<std::uint64_t> {
#ifdef _WIN32
    FILETIME creation{}, exit{}, kernel{}, user{};
    if (!GetThreadTimes(GetCurrentThread(), &creation, &exit, &kernel, &user)) {
        return Result<std::uint64_t>::Err(
            ErrorCode::PlatformFailure, "GetThreadTimes failed: " + std::to_string(GetLastError()),
            ErrorSubsystem::Platform);
    }
    const auto ticks = [](FILETIME time) {
        return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    };
    return Result<std::uint64_t>::Ok((ticks(kernel) + ticks(user)) * 100);
#else
    timespec time{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time) != 0) {
        return Result<std::uint64_t>::Err(
            ErrorCode::PlatformFailure,
            "clock_gettime failed: " + std::string(std::strerror(errno)), ErrorSubsystem::Platform);
    }
    return Result<std::uint64_t>::Ok(static_cast<std::uint64_t>(time.tv_sec) * 1'000'000'000 +
                                     static_cast<std::uint64_t>(time.tv_nsec));
#endif
}

struct Options {
    std::string backend = "vulkan";
    std::string sample = "DamagedHelmet";
    bool shadows = false;
    bool localReflections = false;
    bool pairedReflections = false;
    bool overlappingReflections = false;
    std::filesystem::path reflectionAssets;
    bool cpuWork = false;
    bool cpuScopes = false;
    bool localLightSweep = false;
    std::uint32_t views = 1;
    std::uint32_t width = 1920;
    std::uint32_t height = 1080;
    std::uint32_t warmupFrames = 120;
    std::uint32_t frames = 600;
    std::filesystem::path output = "gpu_frame_timing.csv";
    std::filesystem::path shaderRoot;
};

auto ParseOptions(int argc, char** argv) -> Result<Options> {
    Options result;
    for (int index = 1; index < argc; index += 2) {
        const std::string_view key(argv[index]);
        if (index + 1 >= argc) {
            return Result<Options>::Err(ErrorCode::InvalidData, "Missing option value",
                                        ErrorSubsystem::Rendering);
        }
        const std::string_view value(argv[index + 1]);
        if (key == "--backend") {
            result.backend = value;
            if (value != "vulkan" && value != "d3d12") {
                return Result<Options>::Err(ErrorCode::InvalidData, "Unknown benchmark backend",
                                            ErrorSubsystem::Rendering);
            }
        } else if (key == "--shadows") {
            if (value != "on" && value != "off") {
                return Result<Options>::Err(ErrorCode::InvalidData, "--shadows requires on or off",
                                            ErrorSubsystem::Rendering);
            }
            result.shadows = value == "on";
        } else if (key == "--reflection-probes") {
            if (value != "none" && value != "two-boxes" && value != "abba") {
                return Result<Options>::Err(ErrorCode::InvalidData,
                                            "--reflection-probes requires none, two-boxes or abba",
                                            ErrorSubsystem::Rendering);
            }
            result.localReflections = value == "two-boxes";
            result.pairedReflections = value == "abba";
        } else if (key == "--reflection-layout") {
            if (value != "split" && value != "overlap")
                return Result<Options>::Err(ErrorCode::InvalidData,
                                            "--reflection-layout requires split or overlap",
                                            ErrorSubsystem::Rendering);
            result.overlappingReflections = value == "overlap";
        } else if (key == "--reflection-assets") {
            result.reflectionAssets = value;
        } else if (key == "--cpu-work") {
            if (value != "on" && value != "off") {
                return Result<Options>::Err(ErrorCode::InvalidData, "--cpu-work requires on or off",
                                            ErrorSubsystem::Rendering);
            }
            result.cpuWork = value == "on";
        } else if (key == "--cpu-scopes") {
            if (value != "on" && value != "off") {
                return Result<Options>::Err(ErrorCode::InvalidData,
                                            "--cpu-scopes requires on or off",
                                            ErrorSubsystem::Rendering);
            }
            result.cpuScopes = value == "on";
        } else if (key == "--local-light-sweep") {
            if (value != "on" && value != "off")
                return Result<Options>::Err(ErrorCode::InvalidData,
                                            "--local-light-sweep requires on or off",
                                            ErrorSubsystem::Rendering);
            result.localLightSweep = value == "on";
        } else if (key == "--shader-root") {
            result.shaderRoot = argv[index + 1];
        } else if (key == "--out") {
            result.output = argv[index + 1];
        } else if (key == "--sample") {
            result.sample = value;
        } else {
            std::uint32_t number = 0;
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), number);
            if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() ||
                (number == 0 && key != "--warmup-frames")) {
                return Result<Options>::Err(ErrorCode::InvalidData, "Invalid numeric option",
                                            ErrorSubsystem::Rendering);
            }
            if (key == "--width")
                result.width = number;
            else if (key == "--height")
                result.height = number;
            else if (key == "--warmup-frames")
                result.warmupFrames = number;
            else if (key == "--frames")
                result.frames = number;
            else if (key == "--views")
                result.views = number;
            else
                return Result<Options>::Err(ErrorCode::InvalidData, "Unknown benchmark option",
                                            ErrorSubsystem::Rendering);
        }
    }
    if (result.frames > 1'000'000 || result.warmupFrames > 1'000'000) {
        return Result<Options>::Err(ErrorCode::InvalidData, "Benchmark frame count is too large",
                                    ErrorSubsystem::Rendering);
    }
    if ((result.views != 1 && result.views != 4) ||
        (result.views == 4 && (!result.localLightSweep || result.width % 2 || result.height % 2)))
        return Result<Options>::Err(ErrorCode::InvalidData,
                                    "Four benchmark views require an even extent and a light sweep",
                                    ErrorSubsystem::Rendering);
    if (result.localLightSweep && (result.sample != "Sponza" || result.shadows ||
                                   result.pairedReflections || result.localReflections))
        return Result<Options>::Err(
            ErrorCode::InvalidData,
            "The frozen local-light sweep requires Sponza, shadows off and no local reflections",
            ErrorSubsystem::Rendering);
    return Result<Options>::Ok(std::move(result));
}

auto WriteBytes(const std::filesystem::path& path, std::span<const std::byte> bytes)
    -> Result<void> {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
    if (!stream) {
        return Result<void>::Err(ErrorCode::PlatformFailure, "Writing benchmark asset failed",
                                 ErrorSubsystem::IO);
    }
    return Result<void>::Ok();
}

struct Content {
    resource::AssetManifest manifest;
    std::vector<core::AssetId> materials;
    math::float3 center;
    float radius = 0.0F;
};

auto ImportContent(const tests::rendering::GltfSample& sample,
                   const std::filesystem::path& directory) -> Result<Content> {
    DUCT_TRY_ASSIGN(auto localSource, tests::rendering::CopyGltfSample(
                                          sample, DUCT_GLTF_SAMPLE_ASSETS_DIR, directory));
    const auto source = sample.ModelPath(DUCT_GLTF_SAMPLE_ASSETS_DIR);
    std::ifstream stream(source, std::ios::binary | std::ios::ate);
    if (!stream || stream.tellg() <= 0) {
        return Result<Content>::Err(ErrorCode::FileCorrupted, "Cannot read " + source.string(),
                                    ErrorSubsystem::Rendering);
    }
    std::vector<std::byte> bytes(static_cast<std::size_t>(stream.tellg()));
    stream.seekg(0);
    stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!stream) {
        return Result<Content>::Err(ErrorCode::PlatformFailure,
                                    "Reading " + source.string() + " failed", ErrorSubsystem::IO);
    }
    auto meshPath = localSource;
    meshPath.replace_extension(".ductmesh");
    const auto importBegin = std::chrono::steady_clock::now();
    DUCT_TRY_ASSIGN(auto imported, asset_importer::ImportMesh(localSource));
    std::cout
        << sample.name << ": ImportMeshSeconds="
        << std::chrono::duration<double>(std::chrono::steady_clock::now() - importBegin).count()
        << '\n';
    DUCT_TRY_ASSIGN(auto meshBytes, resource::WriteMeshToBytes(imported.mesh));
    DUCT_TRY(WriteBytes(meshPath, meshBytes));
    DUCT_TRY_ASSIGN(auto database, asset_database::CreateDatabase(directory));
    DUCT_TRY_ASSIGN(
        auto meshId,
        database.PrepareAsset(localSource, duct::resource::asset_kind_ids::kMesh, 0,
                              std::string(resource::Traits<resource::MeshResource>::GetTypeName()),
                              meshPath));
    const auto hash = core::Sha256(bytes);
    jobs::JobSystem importJobs;
    DUCT_TRY(importJobs.Initialize({}));
    auto encoded = asset_importer::BuildSidecarOutputs(
        imported, localSource, meshPath, hash,
        asset_importer::BuildImporterProfile(asset_importer::kDefaultImporterProfile), database, {},
        &importJobs);
    auto stopped = importJobs.Shutdown();
    if (encoded.IsErr()) {
        auto error = std::move(encoded).TakeError();
        if (stopped.IsErr())
            error = std::move(error).WithRelated(std::move(stopped).TakeError());
        return Result<Content>::Err(std::move(error));
    }
    DUCT_TRY(stopped);
    auto sidecars = std::move(encoded).Unwrap();
    for (const auto& warning : imported.warnings) {
        std::cout << "Import warning: " << warning.message << '\n';
    }
    for (const auto& warning : sidecars.warnings) {
        std::cout << "Sidecar warning: " << warning << '\n';
    }
    for (const auto& plan : sidecars.plans) {
        DUCT_TRY(WriteBytes(plan.finalPath, plan.Bytes()));
    }
    DUCT_TRY_ASSIGN(
        auto artifact,
        database.RecordArtifact(
            meshId, hash,
            asset_importer::BuildImporterProfile(asset_importer::kDefaultImporterProfile),
            std::string(asset_importer::kImporterPlatform), "ductmesh.v3", meshPath));
    DUCT_TRY_ASSIGN(auto manifest, asset_importer::BuildImportManifest(
                                       meshId, artifact, sidecars.assetInfos, meshPath,
                                       asset_importer::MakeManifestOutputPath(meshPath)));
    Content result;
    result.manifest = std::move(manifest);
    DUCT_TRY_ASSIGN(result.materials, tests::rendering::SelectMeshMaterials(
                                          imported.materialSlotCount, sidecars.assetInfos));
    std::cout << sample.name << ": vertices=" << imported.mesh.GetVertexCount()
              << " indices=" << imported.mesh.GetIndexCount()
              << " mesh material slots=" << imported.materialSlotCount << '\n';
    const auto bounds = imported.mesh.GetAsset().bounds.aabb;
    result.center = math::Center(bounds);
    result.radius = 3.0F * math::Length(math::Extents(bounds));
    return Result<Content>::Ok(std::move(result));
}

struct SceneServices {
    ecs::World* world = nullptr;
    scene::World* sceneWorld = nullptr;
    scene::ComputeWorldTransforms* transforms = nullptr;
    camera::CameraSystem* cameraSystem = nullptr;
    ecs::EntityHandle camera;
    std::array<ecs::EntityHandle, 2> reflectionEntities;
    std::array<scene::ReflectionProbe, 2> reflectionSettings;
    std::vector<ecs::EntityHandle> localLightEntities;
};

auto PopulateScene(app::EngineContext& context, const Content& content,
                   const std::filesystem::path& directory, SceneServices& services,
                   const Options& options) -> Result<void> {
    DUCT_TRY(context.vfs->Mount({.virtualRoot = "/benchmark", .physicalRoot = directory}));
    DUCT_TRY_ASSIGN(auto mounted,
                    resource::MountAssetManifest(content.manifest, *context.assetRegistry,
                                                 {.virtualRoot = "/benchmark"}));
    DUCT_TRY_ASSIGN(auto meshPath, context.assetRegistry->GetPath(mounted.rootMeshAssetId));
    DUCT_TRY_ASSIGN(auto mesh, context.resourceRegistry->Load<resource::MeshResource>(meshPath));
    (void)mesh;
    for (const auto& asset : content.manifest.assets) {
        if (asset.typeName == resource::Traits<resource::TextureResource>::GetTypeName()) {
            DUCT_TRY_ASSIGN(auto path, context.assetRegistry->GetPath(asset.assetId));
            DUCT_TRY_ASSIGN(auto loaded,
                            context.resourceRegistry->Load<resource::TextureResource>(path));
            (void)loaded;
        }
    }
    DUCT_TRY_ASSIGN(auto brdfPath, context.assetRegistry->GetPath(scene_renderer::kBrdfLutAssetId));
    DUCT_TRY_ASSIGN(auto brdf, context.resourceRegistry->Load<resource::TextureResource>(brdfPath));
    (void)brdf;
    for (const auto material : content.materials) {
        DUCT_TRY_ASSIGN(auto path, context.assetRegistry->GetPath(material));
        DUCT_TRY_ASSIGN(auto loaded,
                        context.resourceRegistry->Load<resource::MaterialResource>(path));
        (void)loaded;
    }
    DUCT_TRY_ASSIGN(auto model, context.sceneWorld->CreateEntity());
    DUCT_TRY_ASSIGN(auto renderer, context.world->AddComponent<scene::MeshRenderer>(model));
    renderer.get().meshRef.assetId = mounted.rootMeshAssetId;
    for (const auto material : content.materials) {
        renderer.get().materials.push_back({.assetId = material});
    }
    DUCT_TRY_ASSIGN(auto light, context.sceneWorld->CreateEntity());
    DUCT_TRY_ASSIGN(auto lighting, context.world->AddComponent<scene::DirectionalLight>(light));
    lighting.get() = scene::DirectionalLight{};
    scene::Transform lightPose;
    lightPose.rotation = math::TryFromToRotation({0, 0, -1}, {0, 1, 0}).Unwrap();
    DUCT_TRY(context.sceneWorld->SetTransform(light, lightPose));
    lighting.get().castsShadow = options.shadows;
    if (options.localLightSweep) {
        lighting.get().intensity = 0;
        lighting.get().ambientStrength = 0.12F;
    } else {
        DUCT_TRY_ASSIGN(auto environmentPath,
                        context.assetRegistry->GetPath(scene_renderer::kDefaultEnvironmentAssetId));
        DUCT_TRY_ASSIGN(
            auto environmentResource,
            context.resourceRegistry->Load<resource::EnvironmentResource>(environmentPath));
        (void)environmentResource;
        DUCT_TRY_ASSIGN(auto environment, context.sceneWorld->CreateEntity());
        DUCT_TRY_ASSIGN(auto environmentComponent,
                        context.world->AddComponent<scene::EnvironmentComponent>(environment));
        environmentComponent.get().environment.assetId = scene_renderer::kDefaultEnvironmentAssetId;
        environmentComponent.get().isActive = true;
    }
    DUCT_TRY_ASSIGN(auto cameraEntity, context.sceneWorld->CreateEntity());
    DUCT_TRY_ASSIGN(auto cameraComponent,
                    context.world->AddComponent<camera::CameraComponent>(cameraEntity));
    cameraComponent.get().active = true;
    if (options.localLightSweep)
        cameraComponent.get().fovY = 60.0F * math::kPi / 180.0F;
    services = {.world = context.world,
                .sceneWorld = context.sceneWorld,
                .transforms = context.computeWorldTransforms,
                .cameraSystem = context.cameraSystem,
                .camera = cameraEntity};
    return Result<void>::Ok();
}

auto AddReflectionBoxes(app::EngineContext& context, const Content& content,
                        SceneServices& services, const Options& options) -> Result<void> {
    const auto extent = options.overlappingReflections ? content.radius * 2 : content.radius / 3.0F;
    for (std::uint64_t i = 0; i < 2; ++i) {
        auto read = [&]() -> Result<resource::ReflectionProbeResource> {
            if (options.reflectionAssets.empty())
                return tests::ReadReflectionProbeFixture(i == 0 ? "red.ductreflection"
                                                                : "green.ductreflection");
            const auto source =
                options.reflectionAssets / ("reflection_" + std::to_string(i) + ".ductreflection");
            std::ifstream input(source, std::ios::binary);
            if (!input)
                return Result<resource::ReflectionProbeResource>::Err(
                    ErrorCode::FileNotFound,
                    "Cannot read reflection benchmark asset: " + source.string(),
                    ErrorSubsystem::Resource);
            const std::string bytes{std::istreambuf_iterator<char>{input}, {}};
            return resource::Traits<resource::ReflectionProbeResource>::LoadFromBytes(
                std::as_bytes(std::span{bytes.data(), bytes.size()}));
        };
        DUCT_TRY_ASSIGN(auto cube, read());
        std::cout << "Reflection cube " << i << ": " << cube.GetDesc().size << "x"
                  << cube.GetDesc().size << " mips=" << cube.GetDesc().mipLevels << '\n';
        const auto path = "/benchmark/reflection_" + std::to_string(i) + ".ductreflection";
        DUCT_TRY_ASSIGN([[maybe_unused]] auto handle,
                        context.resourceRegistry->RegisterLoaded<resource::ReflectionProbeResource>(
                            path, std::move(cube)));
        const core::AssetId id{0x6b45ad90, i + 1};
        DUCT_TRY(context.assetRegistry->RegisterAsset(
            id, path, resource::Traits<resource::ReflectionProbeResource>::GetTypeHash()));
        DUCT_TRY_ASSIGN(auto entity, context.sceneWorld->CreateEntityWithId({0x6b45ad91, i + 1}));
        DUCT_TRY_ASSIGN(auto component,
                        context.world->AddComponent<scene::ReflectionProbe>(entity));
        auto& probe = component.get();
        auto boxMin = content.center - math::float3{extent, extent, extent};
        auto boxMax = content.center + math::float3{extent, extent, extent};
        if (!options.overlappingReflections) {
            if (i == 0)
                boxMax.x = content.center.x;
            else
                boxMin.x = content.center.x;
        }
        DUCT_TRY(context.sceneWorld->SetTransform(
            entity, {.position = (boxMin + boxMax) * .5F, .scale = boxMax - boxMin}));
        probe.blendDistance = options.overlappingReflections ? extent * 4 : extent * .1F;
        probe.reflection.assetId = id;
        services.reflectionEntities[i] = entity;
        services.reflectionSettings[i] = probe;
    }
    return Result<void>::Ok();
}

auto SetReflectionBoxes(SceneServices& services, bool enabled) -> Result<void> {
    for (std::size_t i = 0; i < services.reflectionEntities.size(); ++i) {
        const auto entity = services.reflectionEntities[i];
        auto* probe = services.world->TryGetComponent<scene::ReflectionProbe>(entity);
        if (!enabled && probe != nullptr) {
            DUCT_TRY(services.world->RemoveComponent<scene::ReflectionProbe>(entity));
        } else if (enabled) {
            if (probe == nullptr) {
                DUCT_TRY_ASSIGN(auto added,
                                services.world->AddComponent<scene::ReflectionProbe>(entity));
                probe = &added.get();
            }
            *probe = services.reflectionSettings[i];
        }
    }
    return Result<void>::Ok();
}

// Matches the indoor, axial camera of the Sponza calibration. The array occupies a fixed
// A 12 x 8 m patch above the visible floor; 16 lights use a coarser 4 x 4 grid.
constexpr math::float3 kSponzaEye{9.0F, -4.4F, 3.7F};
constexpr math::float3 kSponzaAim{-9.0F, -4.4F, 3.7F};
constexpr math::float3 kLightArrayCenter{-4.5F, -4.45F, 0.7F};
constexpr float kLightArrayLength = 12.0F;
constexpr float kLightArrayWidth = 8.0F;

struct LightState {
    std::uint32_t count = 0;
    bool overlap = false;
};

auto SetLightArray(SceneServices& services, LightState state) -> Result<void> {
    const auto side = state.count == 16 ? 4U : 16U;
    const float spacingX = kLightArrayLength / static_cast<float>(side);
    const float spacingZ = kLightArrayWidth / static_cast<float>(side);
    const float range = spacingX * 1.5F;
    constexpr math::Quat kDown{0.70710678F, 0, 0, 0.70710678F};
    for (std::size_t index = 0; index < services.localLightEntities.size(); ++index) {
        const auto entity = services.localLightEntities[index];
        const auto i = static_cast<std::uint32_t>(index);
        auto position = kLightArrayCenter;
        if (!state.overlap) {
            const float middle = 0.5F * static_cast<float>(side - 1);
            position.x += (static_cast<float>(i % side) - middle) * spacingX;
            position.z += (static_cast<float>(i / side) - middle) * spacingZ;
        }
        if (i % 2 == 0) {
            auto& point = *services.world->TryGetComponent<scene::PointLight>(entity);
            point.range = range;
            point.enabled = i < state.count;
        } else {
            auto& spot = *services.world->TryGetComponent<scene::SpotLight>(entity);
            spot.range = range;
            spot.enabled = i < state.count;
        }
        if (i < state.count)
            DUCT_TRY(services.sceneWorld->SetTransform(entity,
                                                       {.position = position, .rotation = kDown}));
    }
    return Result<void>::Ok();
}

auto AddLightArray(SceneServices& services) -> Result<void> {
    services.localLightEntities.reserve(256);
    for (std::uint32_t i = 0; i < 256; ++i) {
        DUCT_TRY_ASSIGN(auto entity, services.sceneWorld->CreateEntityWithId({0x172dad91, i + 1}));
        if (i % 2 == 0) {
            DUCT_TRY_ASSIGN([[maybe_unused]] auto light,
                            services.world->AddComponent<scene::PointLight>(
                                entity, scene::PointLight{.intensity = 2, .enabled = false}));
        } else {
            DUCT_TRY_ASSIGN([[maybe_unused]] auto light,
                            services.world->AddComponent<scene::SpotLight>(
                                entity, scene::SpotLight{.intensity = 2, .enabled = false}));
        }
        services.localLightEntities.push_back(entity);
    }
    return Result<void>::Ok();
}

auto SetBenchmarkCamera(SceneServices& services, const Content& content, bool fixed,
                        std::uint32_t frame) -> Result<void> {
    // A 600-frame measured run covers exactly one orbit, independent of wall-clock pacing.
    constexpr float kOrbitStep = 2.0F * math::kPi / 600.0F;
    const float angle = static_cast<float>(frame) * kOrbitStep;
    const auto position = fixed ? kSponzaEye
                                : content.center + math::float3{content.radius * std::sin(angle), 0,
                                                                content.radius * std::cos(angle)};
    const auto aim = fixed ? kSponzaAim : content.center;
    DUCT_TRY_ASSIGN(auto view, math::float4x4::TryLookAt(position, aim, {0, 1, 0}));
    DUCT_TRY_ASSIGN(auto inverse, view.TryInverse());
    DUCT_TRY_ASSIGN(auto pose, inverse.TryDecompose());
    DUCT_TRY(services.sceneWorld->SetTransform(services.camera,
                                               {.position = position, .rotation = pose.rotation}));
    services.transforms->OnUpdate();
    services.cameraSystem->OnUpdate();
    return Result<void>::Ok();
}

struct Row {
    std::uint32_t frame = 0;
    double cpuMs = 0.0;
    app::GpuFrameTiming gpu;
};

struct LightTableStats {
    std::uint32_t lights = 0;
    std::uint32_t wordsPerCluster = 0;
    std::uint64_t bytesPerView = 0;
};

auto SummarizeLightTable(SceneServices& services, const Options& options, std::uint32_t expected)
    -> Result<LightTableStats> {
    // This observation runs before warmup, using the same extractor and table builder as rendering.
    scene_renderer::RenderLightingSystem lightingSystem(*services.world);
    lightingSystem.OnUpdate();
    DUCT_TRY_ASSIGN(auto lighting,
                    services.world->GetSingleton<scene_renderer::RenderLightingData>());
    DUCT_TRY_ASSIGN(auto camera, services.world->GetSingleton<scene::CameraView>());
    const auto& view = camera.get();
    const auto divisor = options.views == 4 ? 2U : 1U;
    const auto& lights = lighting.get().localLights;
    DUCT_TRY_ASSIGN(auto table,
                    render_pipeline_forward::BuildLightClusterInput(
                        lights ? std::span<const scene_renderer::RenderLocalLight>(*lights)
                               : std::span<const scene_renderer::RenderLocalLight>{},
                        {view.hasActiveCamera, view.viewMatrix, view.projectionMatrix,
                         view.viewProjectionMatrix, view.cameraPosition},
                        {options.width / divisor, options.height / divisor}));
    const auto count = table.uniforms.grid[3];
    if (!view.hasActiveCamera || count != expected) {
        return Result<LightTableStats>::Err(
            ErrorCode::InvalidState,
            "Local light fixture: expected " + std::to_string(expected) +
                " visible lights per view, got " + std::to_string(count),
            ErrorSubsystem::Rendering);
    }
    return Result<LightTableStats>::Ok({count, table.uniforms.grid[2], table.byteSize});
}

auto WriteResults(const Options& options, const std::vector<Row>& rows,
                  std::uint64_t cpuWorkBeginNs, std::uint64_t cpuWorkEndNs, LightState lightState,
                  LightTableStats table) -> Result<void> {
    std::error_code error;
    if (!options.output.parent_path().empty()) {
        std::filesystem::create_directories(options.output.parent_path(), error);
        if (error) {
            return Result<void>::Err(ErrorCode::PlatformFailure, "Creating result directory failed",
                                     ErrorSubsystem::IO);
        }
    }
    std::ofstream csv(options.output);
    csv << std::setprecision(12) << "frame,cpuFrameMs,gpuFrameMs,unattributedMs";
    for (const auto& pass : rows.front().gpu.passes) {
        csv << ',' << std::quoted(pass.name);
    }
    csv << '\n';
    const auto gpuColumns = 3 + rows.front().gpu.passes.size();
    std::vector<std::vector<double>> columns(gpuColumns);
    for (const auto& row : rows) {
        csv << row.frame << ',' << row.cpuMs << ',' << row.gpu.frameGpuNs / 1.0e6 << ','
            << row.gpu.unattributedGpuNs / 1.0e6;
        columns[0].push_back(row.cpuMs);
        columns[1].push_back(row.gpu.frameGpuNs / 1.0e6);
        columns[2].push_back(row.gpu.unattributedGpuNs / 1.0e6);
        if (row.gpu.passes.size() != rows.front().gpu.passes.size()) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Scene pass set changed during benchmark",
                                     ErrorSubsystem::Rendering);
        }
        for (std::size_t index = 0; index < row.gpu.passes.size(); ++index) {
            if (row.gpu.passes[index].name != rows.front().gpu.passes[index].name) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Scene pass order changed during benchmark",
                                         ErrorSubsystem::Rendering);
            }
            const auto milliseconds = row.gpu.passes[index].gpuNs / 1.0e6;
            columns[index + 3].push_back(milliseconds);
            csv << ',' << milliseconds;
        }
        csv << '\n';
    }
    std::ostringstream summary;
    summary
        << std::setprecision(12) << "backend=" << options.backend << " extent=" << options.width
        << 'x' << options.height << " frames=" << options.frames
        << " shadows=" << (options.shadows ? "on" : "off") << " warmup=" << options.warmupFrames
        << '\n'
        << "Reflection probes: " << (options.localReflections ? "two-boxes" : "none") << '\n'
        << "Reflection layout: "
        << (options.overlappingReflections ? "overlap: two local + global" : "split") << '\n'
        << "Reflection assets: " << options.reflectionAssets.string() << '\n'
        << "Scene: " << options.sample << " views=" << options.views
        << (options.localLightSweep
                ? " night fixture; fixed camera.\n"
                : " + DirectionalLight + kiara_1_dawn; fixed 600-frame orbit.\n")
        << "Requested present mode=Immediate; actual present mode=Immediate.\n"
        << "GPU timestamps measure the command-list frame range, excluding Present and CPU waits.\n"
        << "Each pass includes its preceding barriers. Unattributed includes ExecuteFinalBarriers\n"
        << "and command recording outside all pass ranges; it does not represent all barriers.\n"
        << "Editor UI belongs to editor_swapchain when present. This Application scene benchmark\n"
        << "has no editor UI, so it has no editor_swapchain column.\n"
        << "P50/P99: nearest-rank, sorted sample at ceil(p * n), one-based.\n"
        << "1% low: mean GPU frame ms of the slowest ceil(n / 100) frames, at least one;\n"
        << "FPS = 1000 / that mean GPU frame ms.\n";
    if (options.localLightSweep)
        summary << "Local lights=" << lightState.count
                << " layout=" << (lightState.overlap ? "overlap" : "spread")
                << " camera=(9,-4.4,3.7)->(-9,-4.4,3.7), verticalFov=60 degrees"
                   " intensity=2cd ambient=0.12\n"
                << "Table per view: N=" << table.lights << " W=" << table.wordsPerCluster
                << " bytes=" << table.bytesPerView
                << " allViewsBytes=" << options.views * table.bytesPerView << '\n';
    summary << "column,avgMs,P50Ms,P99Ms,maxMs\n";
    for (std::size_t index = 0; index < columns.size(); ++index) {
        const auto statistics = tests::rendering::SummarizeFrameTimings(columns[index]);
        const auto name = index == 0   ? "cpuFrameMs"
                          : index == 1 ? "gpuFrameMs"
                          : index == 2 ? "unattributedMs"
                                       : rows.front().gpu.passes[index - 3].name;
        summary << name << ',' << statistics.average << ',' << statistics.p50 << ','
                << statistics.p99 << ',' << statistics.maximum << '\n';
        if (index == 1) {
            summary << "1% low GPU frame ms=" << statistics.slowestOnePercentAverage
                    << " FPS=" << statistics.onePercentLowFps << '\n';
        }
    }
    if (options.cpuWork) {
        const double totalMs = (cpuWorkEndNs - cpuWorkBeginNs) / 1.0e6;
        summary << "CPU work = cumulative owner-thread kernel + user CPU time across the "
                   "measured loop, divided by measured frames; blocked Present/fence/scheduler "
                   "time is excluded, RHI CPU work is retained. Per-frame accounting bins are "
                   "not interpreted as latency.\n"
                << "cpuWorkBeginNs=" << cpuWorkBeginNs << " cpuWorkEndNs=" << cpuWorkEndNs << '\n'
                << "cpuWorkTotalMs=" << totalMs << " measuredFrames=" << options.frames
                << " cpuWorkAvgMs=" << totalMs / options.frames << '\n';
    }
    auto summaryPath = options.output;
    summaryPath += ".summary.txt";
    std::ofstream summaryFile(summaryPath);
    summaryFile << summary.str();
    csv.flush();
    summaryFile.flush();
    if (!csv || !summaryFile) {
        return Result<void>::Err(ErrorCode::PlatformFailure, "Writing benchmark results failed",
                                 ErrorSubsystem::IO);
    }
    std::cout << summary.str();
    return Result<void>::Ok();
}

auto Run(const Options& options, const tests::rendering::GltfSample& sample) -> Result<void> {
    DUCT_TRY_ASSIGN(auto temporary, tests::TempDir::Create("gpu_frame_timing"));
    DUCT_TRY_ASSIGN(auto content, ImportContent(sample, temporary.Path()));
    const auto configurationPath = temporary.Subpath("engine.toml");
    {
        std::ofstream config(configurationPath);
        config << "[window]\ntitle = \"Duct GPU Frame Benchmark\"\nwidth = 320\nheight = 240\n"
                  "resizable = false\nhigh_dpi = false\n[rendering]\nbackend = \""
               << options.backend
               << "\"\nvsync = \"off\"\nmode = \"scene\"\n"
                  "validation = \"disabled\"\ngpu_based_validation = false\n";
        if (!config) {
            return Result<void>::Err(ErrorCode::PlatformFailure, "Writing benchmark config failed",
                                     ErrorSubsystem::IO);
        }
    }
    SceneServices services;
    const auto configuration = configurationPath.string();
    app::ApplicationDesc desc;
    desc.configPath = configuration.c_str();
    desc.engineResourceRoot = std::filesystem::path(DUCT_ENGINE_RESOURCE_DIR);
    desc.renderPathRequiresEngineResources = true;
    desc.simulateMainWorld = false;
    desc.renderPathFactory =
        [&](app::RenderPathCreateContext context) -> Result<app::RenderPathRuntimeContract> {
        DUCT_TRY(PopulateScene(context.engine, content, temporary.Path(), services, options));
        if (options.localLightSweep)
            DUCT_TRY(AddLightArray(services));
        if (options.localReflections || options.pairedReflections)
            DUCT_TRY(AddReflectionBoxes(context.engine, content, services, options));
        auto targetInfo = context.engine.rhiDevice->GetPresentationTargetInfo(
            context.engine.primaryPresentationTarget);
        if (targetInfo.IsErr()) {
            return PropagateError(std::move(targetInfo).TakeError());
        }
        std::cout << "Requested present mode=Immediate, actual="
                  << static_cast<unsigned>(targetInfo.Unwrap().actualPresentMode) << '\n';
        if (targetInfo.Unwrap().actualPresentMode != rhi::PresentMode::Immediate) {
            return Result<app::RenderPathRuntimeContract>::Err(
                ErrorCode::InvalidState, "P0 stop condition: actual present mode is not Immediate",
                ErrorSubsystem::Rendering);
        }
        if (!context.engine.rhiDevice->GetFeatureProfile().limits.timestampQueries) {
            return Result<app::RenderPathRuntimeContract>::Err(
                ErrorCode::InvalidState, "P0 stop condition: GPU timestamps unavailable",
                ErrorSubsystem::Rendering);
        }
        DUCT_TRY_ASSIGN(auto setup, app::BuildSceneRenderSetupDesc(context.engine));
        setup.capabilityRequest.required.push_back(render::Capability::ViewportTextureOutput);
        setup.outputSet.outputs.clear();
        const auto divisor = options.views == 4 ? 2U : 1U;
        for (std::uint32_t index = 0; index < options.views; ++index) {
            const auto suffix = index == 0 ? std::string{} : "." + std::to_string(index);
            setup.outputSet.outputs.push_back(render::OutputDesc{
                .outputId = render::OutputId{"benchmark.viewport" + suffix},
                .surfaceId = render::SurfaceId{"benchmark.view" + suffix},
                .kind = render::OutputKind::ViewportTexture,
                .format = rhi::Format::B8G8R8A8_UNorm,
                .extent = {.width = options.width / divisor, .height = options.height / divisor},
                .extentPolicy = render::ViewportExtentPolicy::Fixed});
        }
        services.world->SetSingleton<scene::Viewport>(scene::Viewport{
            static_cast<float>(options.width) / static_cast<float>(options.height)});
        return app::SceneRenderPathAdapter::Create(
                   context.engine,
                   options.shaderRoot.empty() ? std::string(context.shaderDirectory)
                                              : options.shaderRoot.string(),
                   std::move(setup),
                   options.localLightSweep
                       ? render_runtime::EnvironmentPolicy::AllowNoEnvironment
                       : render_runtime::EnvironmentPolicy::RequireActiveEnvironment)
            .AndThen([](auto path) {
                return app::RenderPathRuntimeContract::CreateManagedPhysicalized(std::move(path));
            });
    };
    DUCT_TRY_ASSIGN(auto application, app::Application::Create(desc));
    std::unique_ptr<profiler::Recorder> scopeRecorder;
    struct ScopeTotals {
        std::uint64_t calls = 0, inclusiveNs = 0, selfNs = 0, maxNs = 0;
    };
    std::map<std::string, ScopeTotals> scopeTotals;
    if (options.cpuScopes) {
        DUCT_TRY_ASSIGN(scopeRecorder,
                        profiler::Recorder::Create(platform::ReadMonotonicTimeNs, 1));
        scopeRecorder->SetEnabled(true);
    }
    std::uint64_t renderedFrames = 0;
    const std::array<bool, 4> pairedStates{false, true, true, false};
    constexpr std::array lightStates{LightState{},    LightState{16}, LightState{},
                                     LightState{256}, LightState{},   LightState{256, true},
                                     LightState{}};
    const auto phaseCount = options.localLightSweep     ? lightStates.size()
                            : options.pairedReflections ? pairedStates.size()
                                                        : 1;
    for (std::size_t stage = 0; stage < phaseCount; ++stage) {
        auto phase = options;
        const auto lightState = options.localLightSweep ? lightStates[stage] : LightState{};
        LightTableStats table;
        if (options.pairedReflections) {
            phase.localReflections = pairedStates[stage];
            phase.pairedReflections = false;
            const auto extension = phase.output.extension();
            phase.output.replace_extension();
            phase.output +=
                "-" + std::to_string(stage + 1) + (phase.localReflections ? "-two-boxes" : "-none");
            phase.output += extension.native();
            DUCT_TRY(SetReflectionBoxes(services, phase.localReflections));
        } else if (options.localLightSweep) {
            const auto extension = phase.output.extension();
            phase.output.replace_extension();
            phase.output += "-" + std::to_string(stage + 1) + "-n" +
                            std::to_string(lightState.count) +
                            (lightState.overlap ? "-overlap" : "");
            phase.output += extension.native();
            DUCT_TRY(SetLightArray(services, lightState));
            DUCT_TRY(SetBenchmarkCamera(services, content, true, 0));
            DUCT_TRY_ASSIGN(table, SummarizeLightTable(services, phase, lightState.count));
        }
        scopeTotals.clear();
        const auto serialBase = renderedFrames;
        const auto submittedFrames = phase.warmupFrames + phase.frames;
        std::vector<double> cpuTimes(submittedFrames + 3);
        std::uint64_t cpuWorkBeginNs = 0, cpuWorkEndNs = 0;
        std::vector<Row> rows;
        rows.reserve(phase.frames);
        std::uint64_t lastSerial = serialBase;
        // Two ordinary product frames read the final measured slots. They are outside the dataset;
        // no WaitIdle, readback wait, or special command recording loop is introduced.
        for (std::uint32_t frame = 0; frame < submittedFrames + 2; ++frame) {
            if (scopeRecorder) {
                (void)scopeRecorder->BeginFrame(frame > 0);
                if (frame > phase.warmupFrames && frame <= submittedFrames) {
                    const auto completed = scopeRecorder->Latest();
                    if (!completed || completed->empty() || completed->front().dropped > 0) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "CPU scope capture is unavailable or truncated",
                                                 ErrorSubsystem::Rendering);
                    }
                    for (const auto& scope : completed->front().scopes) {
                        auto& total = scopeTotals[scope.name];
                        ++total.calls;
                        total.inclusiveNs += scope.endNs - scope.beginNs;
                        total.selfNs += scope.SelfNs();
                        total.maxNs = std::max(total.maxNs, scope.endNs - scope.beginNs);
                    }
                }
            }
            const auto cpuBegin = std::chrono::steady_clock::now();
            if (phase.cpuWork && frame == phase.warmupFrames) {
                DUCT_TRY_ASSIGN(cpuWorkBeginNs, ReadThreadCpuNs());
            }
            const auto orbitFrame = frame < phase.warmupFrames ? frame : frame - phase.warmupFrames;
            if (!phase.localLightSweep)
                DUCT_TRY(SetBenchmarkCamera(services, content, false, orbitFrame));
            DUCT_TRY_ASSIGN(auto outcome,
                            app::product_render_runtime::RenderOneFrame(application, 1.0F / 60.0F));
            if (!std::holds_alternative<app::FramePresented>(outcome)) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Benchmark frame was not presented",
                                         ErrorSubsystem::Rendering);
            }
            cpuTimes[frame + 1] = std::chrono::duration<double, std::milli>(
                                      std::chrono::steady_clock::now() - cpuBegin)
                                      .count();
            if (phase.cpuWork && frame + 1 == submittedFrames) {
                DUCT_TRY_ASSIGN(cpuWorkEndNs, ReadThreadCpuNs());
            }
            ++renderedFrames;
            const auto& timing = application.GetGpuFrameTiming();
            if (timing.status == app::GpuTimingStatus::Ready && timing.frameSerial > lastSerial) {
                lastSerial = timing.frameSerial;
                if (timing.truncated) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Benchmark GPU timing was truncated",
                                             ErrorSubsystem::Rendering);
                }
                if (timing.frameSerial > serialBase + phase.warmupFrames &&
                    timing.frameSerial <= serialBase + submittedFrames) {
                    rows.push_back(
                        {.frame = static_cast<std::uint32_t>(timing.frameSerial - serialBase) -
                                  phase.warmupFrames - 1,
                         .cpuMs = cpuTimes[timing.frameSerial - serialBase],
                         .gpu = timing});
                }
            }
        }
        if (rows.size() != phase.frames) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Not all measured GPU frames completed",
                                     ErrorSubsystem::Rendering);
        }
        DUCT_TRY(WriteResults(phase, rows, cpuWorkBeginNs, cpuWorkEndNs, lightState, table));
        if (phase.cpuScopes) {
            if (scopeTotals.empty()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "No owner-thread CPU scopes captured",
                                         ErrorSubsystem::Rendering);
            }
            auto path = phase.output;
            path += ".cpu-scopes.csv";
            std::ofstream scopes(path);
            scopes << "scope,calls,inclusiveMsPerFrame,selfMsPerFrame,maxCallMs\n"
                   << std::setprecision(12);
            for (const auto& [name, totals] : scopeTotals) {
                scopes << std::quoted(name) << ',' << totals.calls << ','
                       << totals.inclusiveNs / 1.0e6 / phase.frames << ','
                       << totals.selfNs / 1.0e6 / phase.frames << ',' << totals.maxNs / 1.0e6
                       << '\n';
            }
            if (!scopes) {
                return Result<void>::Err(ErrorCode::PlatformFailure,
                                         "Writing CPU scope results failed", ErrorSubsystem::IO);
            }
        }
    }
    return Result<void>::Ok();
}
} // namespace

int main(int argc, char** argv) {
#ifdef _MSC_VER
    // Benchmarks are non-interactive. Preserve the assertion and failing exit, but report to
    // stderr instead of opening a modal CRT dialog that blocks CTest/watchdog execution.
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
#endif
    std::cout << std::unitbuf;
    auto parsed = ParseOptions(argc, argv);
    if (parsed.IsErr()) {
        std::cerr << duct::FormatError(parsed.GetError()) << '\n';
        return 1;
    }
    const auto entries = duct::tests::rendering::GltfSamples();
    const auto sample = std::find_if(entries.begin(), entries.end(), [&](const auto& entry) {
        return entry.name == parsed.Unwrap().sample;
    });
    if (sample == entries.end()) {
        std::cerr << "Unknown sample: " << parsed.Unwrap().sample << '\n';
        return 1;
    }
    if (std::any_of(sample->files.begin(), sample->files.end(), [](const auto& file) {
            return !std::filesystem::is_regular_file(
                std::filesystem::path(DUCT_GLTF_SAMPLE_ASSETS_DIR) / file);
        })) {
        std::cout << "SKIP: " << sample->name << " asset files are missing\n";
        return 77;
    }
    auto result = Run(parsed.Unwrap(), *sample);
    if (result.IsErr()) {
        std::cerr << duct::FormatError(result.GetError()) << '\n';
        return 1;
    }
    return 0;
}
