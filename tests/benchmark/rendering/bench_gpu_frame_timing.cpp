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
#include "engine/platform/timer.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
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
#include "tools/asset_manifest_io/asset_manifest_json.h"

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
    std::uint32_t width = 1920;
    std::uint32_t height = 1080;
    std::uint32_t warmupFrames = 120;
    std::uint32_t frames = 600;
    std::filesystem::path output = "gpu_frame_timing.csv";
    std::filesystem::path shaderRoot;
    std::filesystem::path manifest;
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
        } else if (key == "--shader-root") {
            result.shaderRoot = argv[index + 1];
        } else if (key == "--manifest") {
            result.manifest = std::filesystem::absolute(argv[index + 1]);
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
            else
                return Result<Options>::Err(ErrorCode::InvalidData, "Unknown benchmark option",
                                            ErrorSubsystem::Rendering);
        }
    }
    if (result.frames > 1'000'000 || result.warmupFrames > 1'000'000) {
        return Result<Options>::Err(ErrorCode::InvalidData, "Benchmark frame count is too large",
                                    ErrorSubsystem::Rendering);
    }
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
    DUCT_TRY_ASSIGN(auto sidecars, asset_importer::BuildSidecarOutputs(
                                       imported, localSource, meshPath, hash,
                                       asset_importer::BuildImporterProfile(
                                           asset_importer::kDefaultImporterProfile),
                                       database));
    for (const auto& warning : imported.warnings) {
        std::cout << "Import warning: " << warning.message << '\n';
    }
    for (const auto& warning : sidecars.warnings) {
        std::cout << "Sidecar warning: " << warning << '\n';
    }
    for (const auto& plan : sidecars.plans) {
        DUCT_TRY(WriteBytes(plan.finalPath, plan.bytes));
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

// Reuse one immutable cook for paired format measurements instead of paying encoding on
// every run. The scene construction and fixed orbit below are identical to ImportContent.
auto LoadContent(const std::filesystem::path& path) -> Result<Content> {
    io::VFS files;
    DUCT_TRY(files.Mount({.virtualRoot = "/content", .physicalRoot = path.parent_path()}));
    DUCT_TRY_ASSIGN(auto bytes, files.ReadBinary("/content/" + path.filename().string()));
    DUCT_TRY_ASSIGN(auto manifest, asset_manifest_io::ParseManifestFromJson(bytes));
    const auto meshEntry =
        std::find_if(manifest.assets.begin(), manifest.assets.end(),
                     [&](const auto& asset) { return asset.assetId == manifest.rootMeshAssetId; });
    DUCT_TRY_ASSIGN(auto meshBytes, files.ReadBinary("/content/" + meshEntry->path));
    DUCT_TRY_ASSIGN(auto mesh, resource::Traits<resource::MeshResource>::LoadFromBytes(meshBytes));
    std::uint32_t materialSlots = 0;
    for (const auto& submesh : mesh.GetSubMeshes())
        materialSlots = std::max(materialSlots, submesh.materialSlot + 1);
    std::vector<asset_importer::ProducedAssetInfo> produced;
    for (const auto& asset : manifest.assets)
        produced.push_back({.kind = asset.kind,
                            .slot = asset.slot,
                            .outputPath = path.parent_path() / asset.path,
                            .assetId = asset.assetId,
                            .artifactId = asset.artifactId,
                            .dependencies = {}});
    Content result;
    DUCT_TRY_ASSIGN(result.materials,
                    tests::rendering::SelectMeshMaterials(materialSlots, produced));
    result.center = math::Center(mesh.GetAsset().bounds.aabb);
    result.radius = 3.F * math::Length(math::Extents(mesh.GetAsset().bounds.aabb));
    result.manifest = std::move(manifest);
    std::cout << "Cooked manifest: " << path.string() << '\n';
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
};

auto PopulateScene(app::EngineContext& context, const Content& content,
                   const std::filesystem::path& directory, SceneServices& services, bool shadows)
    -> Result<void> {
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
    lighting.get().castsShadow = shadows;
    DUCT_TRY_ASSIGN(auto environmentPath,
                    context.assetRegistry->GetPath(scene_renderer::kDefaultEnvironmentAssetId));
    DUCT_TRY_ASSIGN(auto environmentResource,
                    context.resourceRegistry->Load<resource::EnvironmentResource>(environmentPath));
    (void)environmentResource;
    DUCT_TRY_ASSIGN(auto environment, context.sceneWorld->CreateEntity());
    DUCT_TRY_ASSIGN(auto environmentComponent,
                    context.world->AddComponent<scene::EnvironmentComponent>(environment));
    environmentComponent.get().environment.assetId = scene_renderer::kDefaultEnvironmentAssetId;
    environmentComponent.get().isActive = true;
    DUCT_TRY_ASSIGN(auto cameraEntity, context.sceneWorld->CreateEntity());
    DUCT_TRY_ASSIGN(auto cameraComponent,
                    context.world->AddComponent<camera::CameraComponent>(cameraEntity));
    cameraComponent.get().active = true;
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

auto SetOrbitCamera(SceneServices& services, const Content& content, std::uint32_t frame)
    -> Result<void> {
    // A 600-frame measured run covers exactly one orbit, independent of wall-clock pacing.
    constexpr float kOrbitStep = 2.0F * math::kPi / 600.0F;
    const float angle = static_cast<float>(frame) * kOrbitStep;
    const auto position = content.center + math::float3{content.radius * std::sin(angle), 0.0F,
                                                        content.radius * std::cos(angle)};
    DUCT_TRY_ASSIGN(auto view, math::float4x4::TryLookAt(position, content.center, {0, 1, 0}));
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

auto WriteResults(const Options& options, const std::vector<Row>& rows,
                  std::uint64_t cpuWorkBeginNs, std::uint64_t cpuWorkEndNs) -> Result<void> {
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
        << "Scene: " << options.sample
        << " + DirectionalLight + kiara_1_dawn; fixed 600-frame orbit.\n"
        << "Requested present mode=Immediate; actual present mode=Immediate.\n"
        << "GPU timestamps measure the command-list frame range, excluding Present and CPU waits.\n"
        << "Each pass includes its preceding barriers. Unattributed includes ExecuteFinalBarriers\n"
        << "and command recording outside all pass ranges; it does not represent all barriers.\n"
        << "Editor UI belongs to editor_swapchain when present. This Application scene benchmark\n"
        << "has no editor UI, so it has no editor_swapchain column.\n"
        << "P50/P99: nearest-rank, sorted sample at ceil(p * n), one-based.\n"
        << "1% low: mean GPU frame ms of the slowest ceil(n / 100) frames, at least one;\n"
        << "FPS = 1000 / that mean GPU frame ms.\n"
        << "column,avgMs,P50Ms,P99Ms,maxMs\n";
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
    DUCT_TRY_ASSIGN(auto content, options.manifest.empty() ? ImportContent(sample, temporary.Path())
                                                           : LoadContent(options.manifest));
    const auto contentDirectory =
        options.manifest.empty() ? temporary.Path() : options.manifest.parent_path();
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
        DUCT_TRY(
            PopulateScene(context.engine, content, contentDirectory, services, options.shadows));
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
        setup.outputSet.outputs.front() =
            render::OutputDesc{.outputId = render::OutputId{"benchmark.viewport"},
                               .surfaceId = render::SurfaceId{"benchmark.view"},
                               .kind = render::OutputKind::ViewportTexture,
                               .format = rhi::Format::B8G8R8A8_UNorm,
                               .extent = {.width = options.width, .height = options.height},
                               .extentPolicy = render::ViewportExtentPolicy::Fixed};
        services.world->SetSingleton<scene::Viewport>(scene::Viewport{
            static_cast<float>(options.width) / static_cast<float>(options.height)});
        return app::SceneRenderPathAdapter::Create(context.engine,
                                                   options.shaderRoot.empty()
                                                       ? std::string(context.shaderDirectory)
                                                       : options.shaderRoot.string(),
                                                   std::move(setup))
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
    const auto phaseCount = options.pairedReflections ? pairedStates.size() : 1;
    for (std::size_t stage = 0; stage < phaseCount; ++stage) {
        auto phase = options;
        if (options.pairedReflections) {
            phase.localReflections = pairedStates[stage];
            phase.pairedReflections = false;
            const auto extension = phase.output.extension();
            phase.output.replace_extension();
            phase.output +=
                "-" + std::to_string(stage + 1) + (phase.localReflections ? "-two-boxes" : "-none");
            phase.output += extension.native();
            DUCT_TRY(SetReflectionBoxes(services, phase.localReflections));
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
            DUCT_TRY(SetOrbitCamera(services, content, orbitFrame));
            DUCT_TRY_ASSIGN(auto outcome, app::product_render_runtime::RenderOneFrame(application));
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
        DUCT_TRY(WriteResults(phase, rows, cpuWorkBeginNs, cpuWorkEndNs));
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
    if (parsed.Unwrap().manifest.empty() &&
        std::any_of(sample->files.begin(), sample->files.end(), [](const auto& file) {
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
