#include "editor-app/app/product/editor_lightmap_scene.h"

#include "engine/core/io/vfs.h"
#include "engine/ecs/world.h"
#include "engine/rendering/render_runtime/ray_bake_gpu_scene.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/scene_world.h"
#include "tests/shared/rendering/gpu_failure_evidence.h"
#include "tests/shared/rendering/mock_rhi_device.h"
#include "tools/asset_manifest_io/asset_manifest_json.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace duct::editor {
namespace {

TEST(RayBakeSceneAdmission, UntracedSceneCanShutDownDuringUnrelatedGpuWork) {
    for (const bool hasCompletion : {false, true}) {
        tests::rendering::MockDevice device;
        auto limits = device.GetFeatureProfile().limits;
        limits.maxStorageBufferRange = 4096;
        device.SetDeviceLimits(limits);
        auto gpu = gpu_runtime::Runtime::Create({.device = &device}).Unwrap();
        const std::array<BakeUint4, 4> packed{};
        auto created = render_runtime::RayBakeGpuScene::Create(gpu, packed);
        ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
        auto scene = std::move(created).Unwrap();
        frame_graph::Builder builder;
        (void)scene->Import(builder);
        const auto buffer = builder.GetResourceDeclarations().front().buffer;
        device.MarkCompletedGpuProgressForTest({hasCompletion ? 1U : 0U});
        device.MarkSubmittedGpuProgressForTest({2});
        device.SetFailNextCompletedToken(true);
        const auto waits = device.GetWaitIdleCount();
        auto shutdown = scene->Shutdown();
        ASSERT_TRUE(shutdown.IsOk()) << shutdown.GetError().Message();
        EXPECT_EQ(device.GetWaitIdleCount(), waits);
        gpu.CollectRetired();
        EXPECT_EQ(device.GetBufferInfo(buffer).IsErr(), hasCompletion);
        device.MarkCompletedGpuProgressForTest({2});
        gpu.CollectRetired();
        EXPECT_TRUE(device.GetBufferInfo(buffer).IsErr());
    }
}

TEST(RayBakeSceneAdmission, RejectsOversizedStorageBeforeAllocationOrUpload) {
    tests::rendering::MockDevice device;
    auto limits = device.GetFeatureProfile().limits;
    limits.maxStorageBufferRange = 128;
    device.SetDeviceLimits(limits);
    auto created = gpu_runtime::Runtime::Create({.device = &device});
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    auto& gpu = created.Unwrap();
    const auto before = device.GetMockBufferCount();
    std::array<BakeUint4, 10> packed{};
    packed[0] = {4, 1, 6, 1};
    const auto scene = render_runtime::RayBakeGpuScene::Create(gpu, packed);
    ASSERT_TRUE(scene.IsErr());
    EXPECT_EQ(scene.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(scene.GetError().Message().find(
                  "triangles=1, nodes=1, required=160 bytes, maxStorageBufferRange=128 bytes"),
              std::string::npos);
    EXPECT_EQ(device.GetMockBufferCount(), before);
    EXPECT_EQ(device.GetWriteBufferCount(), 0U);
}

TEST(RayBakeSceneAdmission, RejectsWhenTheSceneExceedsAvailableDeviceLocalBudget) {
    tests::rendering::MockDevice device;
    auto limits = device.GetFeatureProfile().limits;
    limits.maxStorageBufferRange = 1024;
    device.SetDeviceLimits(limits);
    device.SetMemoryBudgetSnapshot(
        {.heaps = {{.domain = rhi::GpuMemoryDomain::DeviceLocalHostVisible,
                    .budgetBytes = 16U << 20,
                    .budgetSupported = true},
                   {.domain = rhi::GpuMemoryDomain::DeviceLocal,
                    .usageBytes = 384,
                    .budgetBytes = 512,
                    .budgetSupported = true}}});
    unsigned samples = 0;
    auto created = gpu_runtime::Runtime::Create({.device = &device, .budgetProvider = [&] {
                                                     ++samples;
                                                     return device.CaptureMemoryBudget();
                                                 }});
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    auto& gpu = created.Unwrap();
    const auto before = device.GetMockBufferCount();
    std::array<BakeUint4, 10> packed{};
    packed[0] = {4, 1, 6, 1};
    const auto scene = render_runtime::RayBakeGpuScene::Create(gpu, packed);
    ASSERT_TRUE(scene.IsErr());
    EXPECT_EQ(scene.GetError().Code(), ErrorCode::OutOfGPUMemory);
    EXPECT_NE(scene.GetError().Message().find("remaining device-local budget (128 bytes)"),
              std::string::npos);
    EXPECT_EQ(device.GetMockBufferCount(), before);
    EXPECT_EQ(device.GetWriteBufferCount(), 0U);
    EXPECT_EQ(samples, 1U);
    device.SetMemoryBudgetSnapshot(
        {.heaps = {{.domain = rhi::GpuMemoryDomain::DeviceLocal,
                    .budgetBytes = 16U << 20,
                    .budgetSupported = true},
                   {.domain = rhi::GpuMemoryDomain::DeviceLocalHostVisible,
                    .budgetBytes = 1,
                    .budgetSupported = true}}});
    EXPECT_TRUE(render_runtime::RayBakeGpuScene::Create(gpu, packed).IsErr()); // same snapshot
    EXPECT_EQ(samples, 1U);
    gpu.RefreshMemoryBudgetIfDue(std::chrono::steady_clock::now() + std::chrono::seconds(2));
    const std::array<BakeUint4, 4> emptyScene{};
    auto accepted = render_runtime::RayBakeGpuScene::Create(gpu, emptyScene);
    ASSERT_TRUE(accepted.IsOk()) << FormatError(accepted.GetError());
    EXPECT_EQ(samples, 2U);
}

TEST(RayBakeSceneAdmission, AlphaUsesItsOwnStorageLimitAndSharesTheDeviceBudget) {
    tests::rendering::MockDevice device;
    auto limits = device.GetFeatureProfile().limits;
    limits.maxStorageBufferRange = 128;
    device.SetDeviceLimits(limits);
    device.SetMemoryBudgetSnapshot(
        {.heaps = {{.usageBytes = 384, .budgetBytes = 512, .budgetSupported = true}}});
    auto created = gpu_runtime::Runtime::Create(
        {.device = &device, .budgetProvider = [&device] { return device.CaptureMemoryBudget(); }});
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    auto& gpu = created.Unwrap();
    const auto before = device.GetMockBufferCount();
    const std::array<BakeUint4, 4> packed{};
    const std::array<std::uint32_t, 33> alpha{};
    const auto storage = render_runtime::RayBakeGpuScene::Create(gpu, packed, alpha);
    ASSERT_TRUE(storage.IsErr());
    EXPECT_EQ(storage.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(storage.GetError().Message().find("MASK alpha requires 132 bytes"),
              std::string::npos);
    const auto budget =
        render_runtime::RayBakeGpuScene::Create(gpu, packed, std::span{alpha}.first(17));
    ASSERT_TRUE(budget.IsErr());
    EXPECT_EQ(budget.GetError().Code(), ErrorCode::OutOfGPUMemory);
    EXPECT_EQ(device.GetMockBufferCount(), before);
    EXPECT_EQ(device.GetWriteBufferCount(), 0U);
}

TEST(RayBakeGpuOwnership, KeepsOneImportAndRetiresOnlyAfterTheLastConsumerToken) {
    tests::rendering::MockDevice device;
    auto limits = device.GetFeatureProfile().limits;
    limits.maxStorageBufferRange = 1024;
    device.SetDeviceLimits(limits);
    auto runtime = gpu_runtime::Runtime::Create({.device = &device});
    ASSERT_TRUE(runtime.IsOk()) << FormatError(runtime.GetError());
    auto& gpu = runtime.Unwrap();
    const std::array<BakeUint4, 4> skyOnly{};
    auto created = render_runtime::RayBakeGpuScene::Create(gpu, skyOnly);
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    auto& scene = *created.Unwrap();
    frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto imported = scene.Import(builder);
    EXPECT_EQ(scene.Import(builder), imported);
    ASSERT_EQ(builder.GetResourceDeclarations().size(), 1U);
    const auto buffer = builder.GetResourceDeclarations().front().buffer;

    const auto first = device.GetLastSubmittedGpuProgress().value + 1;
    const rhi::GpuProgressValue last{first + 1};
    device.MarkSubmittedGpuProgressForTest(last);
    scene.RecordSubmission(device.GraphicsRetirementToken(last));
    scene.RecordSubmission(device.GraphicsRetirementToken({first}));
    const auto retired = scene.Shutdown();
    ASSERT_TRUE(retired.IsOk()) << FormatError(retired.GetError());
    device.MarkCompletedGpuProgressForTest({first});
    gpu.CollectRetired();
    EXPECT_FALSE(device.GetBufferDestroyed(buffer.index));
    device.MarkCompletedGpuProgressForTest(last);
    gpu.CollectRetired();
    EXPECT_EQ(device.GetBufferDestroyCount(buffer.index), 1U);
}

// Opt-in measurement on published meshes. The VFS reads manifests and artifacts; the
// identity placements and snapshot exist only in this process, with no project transaction.
TEST(RayBakeSceneCapacity, PublishedMeshes) {
    const auto root =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_RAY_BAKE_PUBLISHED_MESHES");
    ASSERT_TRUE(root.IsOk()) << FormatError(root.GetError());
    if (!root.Unwrap())
        GTEST_SKIP()
            << "Set DUCT_RAY_BAKE_PUBLISHED_MESHES to the directory containing the manifests";
    const std::filesystem::path path{*root.Unwrap()};
    std::vector<std::string> manifests;
    std::error_code error;
    auto items = std::filesystem::directory_iterator(path, error);
    ASSERT_FALSE(error) << error.message();
    for (auto end = std::filesystem::directory_iterator{}; items != end; items.increment(error)) {
        ASSERT_FALSE(error) << error.message();
        if (items->path().extension() == ".ductmanifest")
            manifests.push_back(items->path().filename().string());
    }
    ASSERT_FALSE(error) << error.message();
    ASSERT_FALSE(manifests.empty()) << path;
    std::ranges::sort(manifests);

    io::VFS vfs;
    resource::Registry resources{vfs};
    resource::AssetRegistry assets;
    ecs::World world;
    scene::World scene{world};
    const auto mounted = vfs.Mount({.virtualRoot = "/published", .physicalRoot = path});
    ASSERT_TRUE(mounted.IsOk()) << FormatError(mounted.GetError());
    ASSERT_TRUE(scene.InitializeSnapshotCodecs().IsOk());
    for (const auto& file : manifests) {
        SCOPED_TRACE(file);
        const auto manifest =
            asset_manifest_io::LoadAndMountManifest(vfs, assets, "/published/" + file);
        ASSERT_TRUE(manifest.IsOk()) << FormatError(manifest.GetError());
        scene::MeshRenderer renderer;
        renderer.meshRef.assetId = manifest.Unwrap().rootMeshAssetId;
        renderer.mobility = scene::MeshMobility::Static;
        for (const auto& asset : manifest.Unwrap().assets) {
            if (asset.typeHash != resource::Traits<resource::MaterialResource>::GetTypeHash())
                continue;
            if (renderer.materials.size() <= asset.slot)
                renderer.materials.resize(std::size_t{asset.slot} + 1);
            renderer.materials[asset.slot].assetId = asset.assetId;
        }
        const auto entity = scene.CreateEntity().Unwrap();
        const auto added = world.AddComponent<scene::MeshRenderer>(entity, std::move(renderer));
        ASSERT_TRUE(added.IsOk()) << FormatError(added.GetError());
    }
    std::printf("[RAY_BAKE_CAPACITY] loaded %zu manifests from %s\n", manifests.size(),
                path.string().c_str());
    std::fflush(stdout);
    const auto frozen = FreezeRayBakeScene(scene, assets, resources);
    ASSERT_TRUE(frozen.IsOk()) << FormatError(frozen.GetError());
    std::printf("[RAY_BAKE_CAPACITY] frozen; freeze_ms=%.3f\n", frozen.Unwrap().freezeMs);
    std::fflush(stdout);
    const auto prepared = PackRayBakeScene(frozen.Unwrap(), std::atomic_bool{false});
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    const auto& sceneData = prepared.Unwrap();
    const auto nodes = sceneData.header.geometry[1], triangles = sceneData.header.geometry[3];
    ASSERT_GT(nodes, 0U);
    ASSERT_GT(triangles, 0U);
    const auto bytes = std::uint64_t{sceneData.scene.size()} * sizeof(BakeUint4);
    const auto blendMaterials =
        std::ranges::count_if(frozen.Unwrap().materials, [](const auto& item) {
            return item.second->GetAlphaMode() == resource::MaterialAlphaMode::Blend;
        });
    std::printf("[RAY_MASK_SCALE] materials=%zu triangles=%zu blend_materials=%zu "
                "source_planes=%zu unique_planes=%zu alpha_bytes=%zu aux_bytes=%zu\n",
                sceneData.maskMaterials, sceneData.maskTriangles,
                static_cast<std::size_t>(blendMaterials), sceneData.alphaSourcePlanes,
                sceneData.alphaUniquePlanes, sceneData.maskAlpha.size() * sizeof(std::uint32_t),
                sceneData.maskAuxBytes);
    const auto delta = std::uint64_t{triangles} * (112 - sizeof(GpuBakeTriangle));
    std::printf("[RAY_BAKE_CAPACITY] triangles=%u nodes=%u bytes=%llu comparable_112B_bytes=%llu "
                "saved_bytes=%llu bvh_ms=%.3f\n",
                triangles, nodes, static_cast<unsigned long long>(bytes),
                static_cast<unsigned long long>(bytes + delta),
                static_cast<unsigned long long>(delta), sceneData.bvhMs);
}

} // namespace
} // namespace duct::editor
