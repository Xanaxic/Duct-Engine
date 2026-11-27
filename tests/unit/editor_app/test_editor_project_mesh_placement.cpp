#include "editor_project_assets_fixture.h"

#include "editor-app/app/product/diagnostics/editor_output_log_store.h"
#include "editor-app/app/product/dispatch/editor_asset_browser_session.h"
#include "editor-app/app/product/editor_asset_references.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_binding.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workbench/document/editor_scene_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_file_io.h"
#include "engine/application/engine_context.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/error.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/recent_log.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/rendering/render_assets/environment/cube_prefilter.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/rename_entity_command.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "tests/shared/irradiance_volume_fixture.h"
#include "tests/shared/temp_dir.h"
#include "tests/unit/editor_app/editor_box_resource_test_support.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_database/project_asset_write_session.h"
#include "tools/asset_importer/project_asset_import.h"
#include "tools/asset_manifest_io/asset_manifest_json.h"

#include "tests/shared/scoped_env_var.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <future>
#include <gtest/gtest.h>
#include <optional>
#include <semaphore>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace duct::editor {

using project_assets_test::EditorProjectAssetsTest;

TEST_F(EditorProjectAssetsTest, MeshPlacementFollowsContentReimportWithoutReopen) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf").Unwrap().assetId;
    const AssetDragPayload payload{project.id, assets.Snapshot()->sessionEpoch, id};
    resource::Registry resources(vfs);
    auto prepared = assets.PrepareMeshPlacement(payload, resources);
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    EXPECT_EQ(prepared.Unwrap().meshId, id);
    ASSERT_EQ(prepared.Unwrap().materialIds.size(), 1U);
    EXPECT_FALSE(prepared.Unwrap().materialIds.front().IsNull());
    auto stale = payload;
    ++stale.sessionEpoch;
    EXPECT_TRUE(assets.PrepareMeshPlacement(stale, resources).IsErr());
    stale = payload;
    stale.projectId = core::GenerateProjectIdV4();
    EXPECT_TRUE(assets.PrepareMeshPlacement(stale, resources).IsErr());
    const auto boundPath = std::string(registry.GetPath(id).Unwrap());
    ASSERT_TRUE(assets.Reimport(id).IsOk());
    Complete();
    EXPECT_TRUE(assets.Snapshot()->reboundAssets.empty());
    auto retained = assets.PrepareMeshPlacement(payload, resources);
    ASSERT_TRUE(retained.IsOk()) << retained.GetError().Message();
    EXPECT_EQ(retained.Unwrap().meshId, id);
    EXPECT_EQ(boundPath, registry.GetPath(id).Unwrap());
    {
        std::ofstream changed(project.contentRoot / "mesh.gltf", std::ios::app);
        changed << '\n';
        ASSERT_TRUE(changed.good());
    }
    ASSERT_TRUE(assets.Reimport(id).IsOk());
    Complete();
    EXPECT_NE(boundPath, std::string(registry.GetPath(id).Unwrap()));
    EXPECT_NE(std::ranges::find(assets.Snapshot()->reboundAssets, id),
              assets.Snapshot()->reboundAssets.end());
    auto refreshed = assets.PrepareMeshPlacement(payload, resources);
    ASSERT_TRUE(refreshed.IsOk()) << refreshed.GetError().Message();
    assets.Close();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    EXPECT_TRUE(assets.PrepareMeshPlacement(payload, resources).IsErr());
    const AssetDragPayload reopened{project.id, assets.Snapshot()->sessionEpoch, id};
    auto current = assets.PrepareMeshPlacement(reopened, resources);
    ASSERT_TRUE(current.IsOk()) << current.GetError().Message();
    ASSERT_TRUE(io::WriteTextFileAtomic(project.contentRoot / "mesh.gltf", "changed").IsOk());
    EXPECT_TRUE(assets.PrepareMeshPlacement(reopened, resources).IsErr());
}

TEST_F(EditorProjectAssetsTest, ContentReimportRefreshesSceneAndPlacementResources) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf").Unwrap().assetId;
    assets.Close();
    project.defaultScene = "Main.ductscene";
    test_support::BoxResourceHarness resources;
    ASSERT_TRUE(resources.Initialize().IsOk());
    ASSERT_TRUE(resources.vfs.Mount({"/project", project.contentRoot}).IsOk());
    ecs::World world;
    scene::World sceneWorld(world);
    app::EngineContext engine{};
    engine.project = &project;
    engine.jobSystem = &jobs;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;
    resources.Bind(engine);
    DomainSession domain;
    ASSERT_TRUE(domain.Initialize(engine).IsOk());
    ASSERT_TRUE(domain.ProjectAssets().Snapshot());
    const AssetDragPayload payload{project.id, domain.ProjectAssets().Snapshot()->sessionEpoch, id};
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain.PlaceAsset(payload, {2.0F, 0.0F, 3.0F}).IsOk());
    const auto entity = *domain.EditContext().selection.primary;
    const auto* renderer = world.TryGetComponent<scene::MeshRenderer>(entity);
    ASSERT_NE(renderer, nullptr);
    auto oldMesh = duct::scene_renderer::FindLoadedResourceRef(
        renderer->meshRef, *engine.assetRegistry, *engine.resourceRegistry);
    ASSERT_TRUE(oldMesh.IsOk()) << oldMesh.GetError().Message();
    const auto oldMeshHandle = oldMesh.Unwrap();
    auto oldMeshResource = engine.resourceRegistry->Get(oldMeshHandle);
    ASSERT_TRUE(oldMeshResource.IsOk());
    EXPECT_EQ(oldMeshResource.Unwrap().get().GetVertexCount(), 3U);
    auto oldMaterial = duct::scene_renderer::FindLoadedResourceRef(
        renderer->materials.front(), *engine.assetRegistry, *engine.resourceRegistry);
    ASSERT_TRUE(oldMaterial.IsOk()) << oldMaterial.GetError().Message();
    const auto oldMaterialHandle = oldMaterial.Unwrap();
    const auto unloadedBefore = engine.resourceRegistry->GetUnloadedCount();
    ASSERT_TRUE(domain.EndFrame().IsOk());

    ASSERT_TRUE(
        io::WriteTextFileAtomic(
            project.contentRoot / "mesh.gltf",
            R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],
            "meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0}]}],
            "buffers":[{"uri":"mesh.bin","byteLength":72}],
            "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":48},{"buffer":0,"byteOffset":48,"byteLength":24}],
            "accessors":[{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3"},
                         {"bufferView":1,"componentType":5125,"count":6,"type":"SCALAR"}],
            "materials":[{"name":"Surface"}]})")
            .IsOk());
    constexpr std::array<float, 12> positions{0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 1, 0};
    // A quad with consistent winding, sharing the diagonal between vertices 1 and 2.
    constexpr std::array<std::uint32_t, 6> indices{0, 1, 2, 1, 3, 2};
    std::array<std::byte, sizeof(positions) + sizeof(indices)> bytes{};
    std::memcpy(bytes.data(), positions.data(), sizeof(positions));
    std::memcpy(bytes.data() + sizeof(positions), indices.data(), sizeof(indices));
    ASSERT_TRUE(io::WriteBinaryFileAtomic(project.contentRoot / "mesh.bin", bytes).IsOk());

    ASSERT_TRUE(domain.ProjectAssets().Reimport(id).IsOk());
    ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    EXPECT_FALSE(engine.resourceRegistry->IsValid(oldMeshHandle));
    EXPECT_FALSE(engine.resourceRegistry->IsValid(oldMaterialHandle));
    const auto* refreshed = world.TryGetComponent<scene::MeshRenderer>(entity);
    ASSERT_NE(refreshed, nullptr);
    auto newMesh = duct::scene_renderer::FindLoadedResourceRef(
        refreshed->meshRef, *engine.assetRegistry, *engine.resourceRegistry);
    ASSERT_TRUE(newMesh.IsOk()) << newMesh.GetError().Message();
    const auto newMeshHandle = newMesh.Unwrap();
    EXPECT_NE(newMeshHandle, oldMeshHandle);
    auto newMeshResource = engine.resourceRegistry->Get(newMeshHandle);
    ASSERT_TRUE(newMeshResource.IsOk());
    // Verify the new indexed geometry, independently of vertex splitting for UV seams.
    const auto& mesh = newMeshResource.Unwrap().get();
    const auto vertices = mesh.GetVertices();
    const auto reimportedIndices = mesh.GetIndices();
    ASSERT_EQ(reimportedIndices.size(), indices.size());
    for (std::size_t corner = 0; corner < indices.size(); ++corner) {
        SCOPED_TRACE(corner);
        const auto index = reimportedIndices[corner];
        ASSERT_LT(index, vertices.size());
        const auto& position = vertices[index].position;
        const auto source = indices[corner] * 3;
        EXPECT_FLOAT_EQ(position.x, positions[source]);
        EXPECT_FLOAT_EQ(position.y, positions[source + 1]);
        EXPECT_FLOAT_EQ(position.z, positions[source + 2]);
    }
    auto newMaterial = duct::scene_renderer::FindLoadedResourceRef(
        refreshed->materials.front(), *engine.assetRegistry, *engine.resourceRegistry);
    ASSERT_TRUE(newMaterial.IsOk()) << newMaterial.GetError().Message();
    EXPECT_NE(newMaterial.Unwrap(), oldMaterialHandle);
    EXPECT_GT(engine.resourceRegistry->GetUnloadedCount(), unloadedBefore);
    ASSERT_TRUE(domain.PlaceAsset(payload, {0.0F, 0.0F, 0.0F}).IsOk());
}

TEST_F(EditorProjectAssetsTest, PlacedMeshUndoRedoSaveAndStartupReopenKeepPersistentReferences) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf").Unwrap().assetId;
    assets.Close();
    project.defaultScene = "Main.ductscene";
    test_support::BoxResourceHarness resources;
    ASSERT_TRUE(resources.Initialize().IsOk());
    ASSERT_TRUE(resources.vfs.Mount({"/project", project.contentRoot}).IsOk());
    ecs::World world;
    scene::World sceneWorld(world);
    app::EngineContext engine{};
    engine.project = &project;
    engine.jobSystem = &jobs;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;
    resources.Bind(engine);
    DomainSession domain;
    auto initialized = domain.Initialize(engine);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    ASSERT_TRUE(resources.assets.IsRegistered(id));
    ASSERT_TRUE(domain.ProjectAssets().Snapshot());
    const AssetDragPayload payload{project.id, domain.ProjectAssets().Snapshot()->sessionEpoch, id};
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    auto placed = domain.PlaceAsset(payload, {2.0F, 0.0F, 3.0F});
    ASSERT_TRUE(placed.IsOk()) << placed.GetError().Message();
    ASSERT_TRUE(domain.EditContext().selection.primary);
    const auto entity = *domain.EditContext().selection.primary;
    const auto sceneId = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(sceneId);
    const auto* renderer = world.TryGetComponent<scene::MeshRenderer>(entity);
    ASSERT_NE(renderer, nullptr);
    EXPECT_EQ(renderer->meshRef.assetId, id);
    const auto materialId = renderer->materials.front().assetId;
    auto* document = domain.Documents().GetActiveDocument();
    ASSERT_NE(document, nullptr);
    ASSERT_TRUE(document->CommandStack().Undo(document->CommandContext()).IsOk());
    EXPECT_FALSE(sceneWorld.FindBySceneId(*sceneId));
    // The entity is gone but the session placement lease still holds the references;
    // the render borrow path must resolve mesh and material after the delete.
    resource::Ref<resource::MeshResource> meshBorrow;
    meshBorrow.assetId = id;
    auto borrowedMesh =
        scene_renderer::FindLoadedResourceRef(meshBorrow, resources.assets, resources.resources);
    ASSERT_TRUE(borrowedMesh.IsOk()) << borrowedMesh.GetError().Message();
    EXPECT_TRUE(resources.resources.IsValid(borrowedMesh.Unwrap()));
    resource::Ref<resource::MaterialResource> materialBorrow;
    materialBorrow.assetId = materialId;
    auto borrowedMaterial = scene_renderer::FindLoadedResourceRef(materialBorrow, resources.assets,
                                                                  resources.resources);
    ASSERT_TRUE(borrowedMaterial.IsOk()) << borrowedMaterial.GetError().Message();
    ASSERT_TRUE(document->CommandStack().Redo(document->CommandContext()).IsOk());
    ASSERT_TRUE(sceneWorld.FindBySceneId(*sceneId));
    ASSERT_TRUE(document->Save().IsOk());
    EXPECT_FALSE(document->IsDirty());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    domain.Shutdown();
    ecs::World reopenedWorld;
    scene::World reopenedScene(reopenedWorld);
    engine.world = &reopenedWorld;
    engine.sceneWorld = &reopenedScene;
    ASSERT_TRUE(domain.Initialize(engine).IsOk());
    EXPECT_TRUE(resources.assets.IsRegistered(id));
    const auto reopenedEntity = reopenedScene.FindBySceneId(*sceneId);
    ASSERT_TRUE(reopenedEntity);
    const auto* reopenedRenderer =
        reopenedWorld.TryGetComponent<scene::MeshRenderer>(*reopenedEntity);
    ASSERT_NE(reopenedRenderer, nullptr);
    EXPECT_EQ(reopenedRenderer->meshRef.assetId, id);
    ASSERT_EQ(reopenedRenderer->materials.size(), 1U);
    EXPECT_EQ(reopenedRenderer->materials.front().assetId, materialId);
    resource::Ref<resource::MeshResource> reopenedMesh;
    reopenedMesh.assetId = reopenedRenderer->meshRef.assetId;
    auto reopenedLoaded =
        scene_renderer::FindLoadedResourceRef(reopenedMesh, resources.assets, resources.resources);
    ASSERT_TRUE(reopenedLoaded.IsOk()) << reopenedLoaded.GetError().Message();
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    EXPECT_TRUE(domain.PlaceAsset(payload, {}).IsErr());
    EXPECT_FALSE(domain.Documents().GetActiveDocument()->IsDirty());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    domain.Shutdown();
}

TEST_F(EditorProjectAssetsTest,
       RepeatedPlacementHoldsOneSlotAndSessionCloseReleasesPlacementResources) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf").Unwrap().assetId;
    assets.Close();
    project.defaultScene = "Main.ductscene";
    test_support::BoxResourceHarness resources;
    ASSERT_TRUE(resources.Initialize().IsOk());
    ASSERT_TRUE(resources.vfs.Mount({"/project", project.contentRoot}).IsOk());
    ecs::World world;
    scene::World sceneWorld(world);
    app::EngineContext engine{};
    engine.project = &project;
    engine.jobSystem = &jobs;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;
    resources.Bind(engine);
    const auto beforeSession = resources.resources.GetLoadedCount();
    DomainSession domain;
    auto initialized = domain.Initialize(engine);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    const auto sessionBaseline = resources.resources.GetLoadedCount();
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    const AssetDragPayload payload{project.id, domain.ProjectAssets().Snapshot()->sessionEpoch, id};
    ASSERT_TRUE(domain.PlaceAsset(payload, {1.0F, 0.0F, 0.0F}).IsOk());
    const auto placedCount = resources.resources.GetLoadedCount();
    EXPECT_GT(placedCount, sessionBaseline);
    ASSERT_TRUE(domain.PlaceAsset(payload, {2.0F, 0.0F, 0.0F}).IsOk());
    EXPECT_EQ(resources.resources.GetLoadedCount(), placedCount);
    const auto meshPath = std::string(resources.assets.GetPath(id).Unwrap());
    EXPECT_TRUE(resources.resources.FindLoaded<resource::MeshResource>(meshPath).IsOk());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    domain.Shutdown();
    EXPECT_EQ(resources.resources.GetLoadedCount(), beforeSession);
}

TEST_F(EditorProjectAssetsTest, RepeatedPlacementHoldsASingleReferencePerPlacedResource) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf").Unwrap().assetId;
    assets.Close();
    project.defaultScene = "Main.ductscene";
    test_support::BoxResourceHarness resources;
    ASSERT_TRUE(resources.Initialize().IsOk());
    ASSERT_TRUE(resources.vfs.Mount({"/project", project.contentRoot}).IsOk());
    ecs::World world;
    scene::World sceneWorld(world);
    app::EngineContext engine{};
    engine.project = &project;
    engine.jobSystem = &jobs;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;
    resources.Bind(engine);
    DomainSession domain;
    auto initialized = domain.Initialize(engine);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    const AssetDragPayload payload{project.id, domain.ProjectAssets().Snapshot()->sessionEpoch, id};
    ASSERT_TRUE(domain.PlaceAsset(payload, {1.0F, 0.0F, 0.0F}).IsOk());
    ASSERT_TRUE(domain.PlaceAsset(payload, {2.0F, 0.0F, 0.0F}).IsOk());

    const auto meshPath = std::string(resources.assets.GetPath(id).Unwrap());
    auto found = resources.resources.FindLoaded<resource::MeshResource>(meshPath);
    ASSERT_TRUE(found.IsOk());
    ASSERT_TRUE(resources.resources.Unload<resource::MeshResource>(found.Unwrap()).IsOk());
    EXPECT_FALSE(resources.resources.IsValid(found.Unwrap()));
    EXPECT_TRUE(resources.resources.FindLoaded<resource::MeshResource>(meshPath).IsErr());

    ASSERT_TRUE(domain.EndFrame().IsOk());
    domain.Shutdown();
}

TEST_F(EditorProjectAssetsTest, PlaceMeshFailureReleasesPreparedPlacementReferences) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf").Unwrap().assetId;
    assets.Close();
    project.defaultScene = "Main.ductscene";
    test_support::BoxResourceHarness resources;
    ASSERT_TRUE(resources.Initialize().IsOk());
    ASSERT_TRUE(resources.vfs.Mount({"/project", project.contentRoot}).IsOk());
    ecs::World world;
    scene::World sceneWorld(world);
    app::EngineContext engine{};
    engine.project = &project;
    engine.jobSystem = &jobs;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;
    resources.Bind(engine);
    DomainSession domain;
    auto initialized = domain.Initialize(engine);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    const auto sessionBaseline = resources.resources.GetLoadedCount();
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    const AssetDragPayload payload{project.id, domain.ProjectAssets().Snapshot()->sessionEpoch, id};

    domain.EditContext().sceneWorld = nullptr;
    EXPECT_TRUE(domain.PlaceAsset(payload, {1.0F, 0.0F, 0.0F}).IsErr());
    EXPECT_EQ(resources.resources.GetLoadedCount(), sessionBaseline);

    domain.EditContext().sceneWorld = &sceneWorld;
    ASSERT_TRUE(domain.EndFrame().IsOk());
    domain.Shutdown();
}

TEST_F(EditorProjectAssetsTest, PlacementAcceptsRepeatedMaterialSlotAndRejectsMissingArtifact) {
    WriteMeshSource();
    const auto source = project.contentRoot / "mesh.gltf";
    std::ifstream stream(source);
    std::string json{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
    stream.close();
    const std::string primitive = R"({"attributes":{"POSITION":0},"indices":1,"material":0})";
    const auto pos = json.find(primitive);
    ASSERT_NE(pos, std::string::npos);
    json.replace(pos, primitive.size(), primitive + "," + primitive);
    ASSERT_TRUE(io::WriteTextFileAtomic(source, json).IsOk());
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(source, {}).IsOk());
    Complete();
    const auto id = asset_database::LoadSourceMeta(source).Unwrap().assetId;
    resource::Registry resources(vfs);
    const auto emptyCount = resources.GetLoadedCount();
    const AssetDragPayload payload{project.id, assets.Snapshot()->sessionEpoch, id};
    {
        auto placed = assets.PrepareMeshPlacement(payload, resources);
        ASSERT_TRUE(placed.IsOk()) << placed.GetError().Message();
        EXPECT_FALSE(placed.Unwrap().materialIds.empty());
    }
    EXPECT_EQ(resources.GetLoadedCount(), emptyCount);
    const auto& records = assets.Snapshot()->catalog.assets;
    const auto root = std::ranges::find_if(records, [&](const auto& r) { return r.assetId == id; });
    ASSERT_NE(root, records.end());
    ASSERT_TRUE(std::filesystem::remove(project.projectRoot / root->artifact->latestOutputPath));
    EXPECT_TRUE(assets.PrepareMeshPlacement(payload, resources).IsErr());
    EXPECT_EQ(resources.GetLoadedCount(), emptyCount);
}

TEST_F(EditorProjectAssetsTest, PlacementIgnoresUnrelatedTrashButRejectsChangedSelectedInput) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    const auto source = project.contentRoot / "mesh.gltf";
    ASSERT_TRUE(assets.ImportSource(source, {}).IsOk());
    Complete();
    const auto id = asset_database::LoadSourceMeta(source).Unwrap().assetId;
    const AssetDragPayload payload{project.id, assets.Snapshot()->sessionEpoch, id};
    const auto unrelated =
        project.projectRoot / ".duct/trash" / core::FormatGuid(core::GenerateAssetIdV4());
    ASSERT_TRUE(std::filesystem::create_directories(unrelated));
    ASSERT_TRUE(
        io::WriteTextFileAtomic(unrelated / "record.json", "corrupt unrelated archive").IsOk());
    const std::atomic_bool cancelled = false;
    EXPECT_TRUE(
        asset_database::QueryAssets({project.projectRoot, project.contentRoot}, cancelled).IsErr());
    resource::Registry resources(vfs);
    {
        auto placed = assets.PrepareMeshPlacement(payload, resources);
        ASSERT_TRUE(placed.IsOk()) << FormatError(placed.GetError());
        EXPECT_TRUE(resources.GetLoadedCount() > 0);
    }
    EXPECT_EQ(resources.GetLoadedCount(), 0U);

    const auto buffer = project.contentRoot / "mesh.bin";
    const auto time = std::filesystem::last_write_time(buffer);
    {
        std::fstream changed(buffer, std::ios::binary | std::ios::in | std::ios::out);
        ASSERT_TRUE(changed.put('\x40').good());
    }
    std::filesystem::last_write_time(buffer, time);
    const auto rejected = assets.PrepareMeshPlacement(payload, resources);
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_NE(rejected.GetError().Message().find("mesh.bin"), std::string_view::npos);
    EXPECT_EQ(resources.GetLoadedCount(), 0U);
}

TEST_F(EditorProjectAssetsTest, PlacementTextureDecodeFailureRollsBackOnlyItsOwnReferences) {
    WriteMeshSource();
    const auto source = project.contentRoot / "mesh.gltf";
    std::ifstream file(source);
    std::string json{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    file.close();
    const std::string suffix = R"("materials":[{"name":"Surface"}])";
    const auto offset = json.find(suffix);
    ASSERT_NE(offset, std::string::npos);
    json.replace(
        offset, suffix.size(),
        R"("images":[{"uri":"data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAQAAAAECAYAAACp8Z5+AAAAFUlEQVR4nGNsaPj/nwEJMCFziBMAAMRTAwYbI5ydAAAAAElFTkSuQmCC"}],)"
        R"("textures":[{"source":0}],"materials":[{"name":"Surface","pbrMetallicRoughness":)"
        R"({"baseColorTexture":{"index":0},"metallicRoughnessTexture":{"index":0}}}])");
    ASSERT_TRUE(io::WriteTextFileAtomic(source, json).IsOk());
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(source, {}).IsOk());
    Complete();
    const auto id = asset_database::LoadSourceMeta(source).Unwrap().assetId;
    const auto& snapshot = *assets.Snapshot();
    const auto corrupt = std::ranges::find_if(snapshot.catalog.assets, [](const auto& row) {
        return row.artifact &&
               row.artifact->kind == resource::asset_kind_ids::kMetallicRoughnessTexture;
    });
    ASSERT_NE(corrupt, snapshot.catalog.assets.end());
    const auto path = project.projectRoot / corrupt->artifact->latestOutputPath;
    ASSERT_TRUE(io::WriteTextFileAtomic(path, "corrupt texture payload").IsOk());
    resource::Registry resources(vfs);
    const auto preloaded =
        resources.Load<resource::MeshResource>(registry.GetPath(id).Unwrap()).Unwrap();
    const auto before = resources.GetHeldRefCountTotal();
    const auto dropped =
        assets.PrepareMeshPlacement({project.id, snapshot.sessionEpoch, id}, resources);
    ASSERT_TRUE(dropped.IsErr());
    EXPECT_EQ(resources.GetHeldRefCountTotal(), before);
    EXPECT_EQ(resources.GetLoadedCount(), 1U);
    EXPECT_TRUE(resources.IsValid(preloaded));
    EXPECT_TRUE(resources.Unload(preloaded).IsOk());
}

TEST_F(EditorProjectAssetsTest, PlacesMultiMaterialMeshWithOneMaterialPerSlot) {
    WriteTwoMaterialMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "two_material.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "two_material.gltf").Unwrap().assetId;
    resource::Registry resources(vfs);
    auto meshPath = std::string(registry.GetPath(id).Unwrap());
    auto loadedMesh = resources.Load<resource::MeshResource>(meshPath);
    ASSERT_TRUE(loadedMesh.IsOk()) << loadedMesh.GetError().Message();
    auto mesh = resources.Get(loadedMesh.Unwrap());
    ASSERT_TRUE(mesh.IsOk());
    const auto& submeshes = mesh.Unwrap().get().GetAsset().submeshes;
    ASSERT_EQ(submeshes.size(), 2U);
    ASSERT_EQ(submeshes[0].materialSlot, 0U);
    ASSERT_EQ(submeshes[1].materialSlot, 1U);

    const AssetDragPayload payload{project.id, assets.Snapshot()->sessionEpoch, id};
    auto prepared = assets.PrepareMeshPlacement(payload, resources);
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    ASSERT_EQ(prepared.Unwrap().materialIds.size(), 2U);
    auto first = scene_renderer::FindLoadedResourceRef(
        resource::Ref<resource::MaterialResource>{prepared.Unwrap().materialIds[0]}, registry,
        resources);
    auto second = scene_renderer::FindLoadedResourceRef(
        resource::Ref<resource::MaterialResource>{prepared.Unwrap().materialIds[1]}, registry,
        resources);
    EXPECT_TRUE(first.IsOk()) << first.GetError().Message();
    EXPECT_TRUE(second.IsOk()) << second.GetError().Message();

    assets.Close();
    project.defaultScene = "Main.ductscene";
    test_support::BoxResourceHarness box;
    ASSERT_TRUE(box.Initialize().IsOk());
    ASSERT_TRUE(box.vfs.Mount({"/project", project.contentRoot}).IsOk());
    ecs::World world;
    scene::World sceneWorld(world);
    app::EngineContext engine{};
    engine.project = &project;
    engine.jobSystem = &jobs;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;
    box.Bind(engine);
    DomainSession domain;
    ASSERT_TRUE(domain.Initialize(engine).IsOk());
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    const AssetDragPayload placedPayload{project.id,
                                         domain.ProjectAssets().Snapshot()->sessionEpoch, id};
    ASSERT_TRUE(domain.PlaceAsset(placedPayload, {}).IsOk());
    const auto entity = domain.EditContext().selection.primary;
    ASSERT_TRUE(entity.has_value());
    const auto* renderer = world.TryGetComponent<scene::MeshRenderer>(*entity);
    ASSERT_NE(renderer, nullptr);
    ASSERT_EQ(renderer->materials.size(), 2U);
    EXPECT_EQ(renderer->materials[0].assetId, prepared.Unwrap().materialIds[0]);
    EXPECT_EQ(renderer->materials[1].assetId, prepared.Unwrap().materialIds[1]);
    ASSERT_TRUE(domain.EndFrame().IsOk());
    domain.Shutdown();
}

TEST_F(EditorProjectAssetsTest, PlacementRejectsMissingSlotMaterial) {
    WriteTwoMaterialMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "two_material.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "two_material.gltf").Unwrap().assetId;
    const auto root =
        std::ranges::find_if(assets.Snapshot()->catalog.assets,
                             [&](const auto& record) { return record.assetId == id; });
    ASSERT_NE(root, assets.Snapshot()->catalog.assets.end());
    ASSERT_TRUE(root->artifact.has_value());
    auto output = io::PathFromUtf8(root->artifact->latestOutputPath);
    ASSERT_TRUE(output.IsOk());
    const auto manifestPath =
        asset_importer::MakeManifestOutputPath(project.projectRoot / output.Unwrap());
    std::ifstream input(manifestPath, std::ios::binary);
    std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    input.close();
    std::vector<std::byte> bytes(text.size());
    std::memcpy(bytes.data(), text.data(), text.size());
    auto parsed = asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(parsed.IsOk()) << parsed.GetError().Message();
    auto manifest = std::move(parsed).Unwrap();
    std::erase_if(manifest.assets, [](const auto& entry) {
        return entry.kind == duct::resource::asset_kind_ids::kMaterial && entry.slot == 1;
    });
    auto written = asset_manifest_io::WriteManifestToJson(manifest);
    ASSERT_TRUE(written.IsOk()) << written.GetError().Message();
    ASSERT_TRUE(io::WriteBinaryFileAtomic(manifestPath, written.Unwrap()).IsOk());

    resource::Registry resources(vfs);
    const AssetDragPayload payload{project.id, assets.Snapshot()->sessionEpoch, id};
    auto placed = assets.PrepareMeshPlacement(payload, resources);
    ASSERT_TRUE(placed.IsErr());
    EXPECT_NE(
        placed.GetError().Message().find("Mesh material slot has no imported material identity"),
        std::string_view::npos);
}

TEST(EditorLargeScene, MeasureMeshPlacement) {
    const auto root = tests::ScopedEnvVar::GetEnv("DUCT_EDITOR_SCENE_BENCH_ROOT");
    const auto name = tests::ScopedEnvVar::GetEnv("DUCT_EDITOR_SCENE_BENCH_PROJECT");
    if (!root || !name)
        GTEST_SKIP() << "Set the isolated benchmark fixture root and project name";
    const auto path = std::filesystem::path(*root) / *name;
    const auto project = config::LoadProject(path / (*name + ".ductproj"));
    ASSERT_TRUE(project.IsOk()) << FormatError(project.GetError());
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.workerCount = 8}).IsOk());
    io::VFS vfs;
    resource::AssetRegistry registry;
    resource::Registry resources{vfs};
    ProjectAssets assets;
    ASSERT_TRUE(assets.Open(project.Unwrap(), jobs, &registry, &vfs).IsOk());
    while (assets.IsScanning()) {
        const auto polled = assets.Poll();
        ASSERT_TRUE(polled.IsOk()) << FormatError(polled.GetError());
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    ASSERT_TRUE(assets.Snapshot());
    const auto& snapshot = *assets.Snapshot();
    const std::string_view mesh =
        std::string_view(*name) == "Bistro" ? "/BistroInterior.ductmesh" : "/Base.ductmesh";
    const auto row = std::ranges::find_if(snapshot.catalog.assets, [&](const auto& record) {
        return record.artifact && record.artifact->latestOutputPath.ends_with(mesh);
    });
    ASSERT_NE(row, snapshot.catalog.assets.end());
    ASSERT_TRUE(row->assetId);
    const auto start = std::chrono::steady_clock::now();
    const auto prepared = assets.PrepareMeshPlacement(
        {snapshot.projectId, snapshot.sessionEpoch, *row->assetId}, resources);
    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    std::printf("placement project=%s seconds=%.6f resources=%zu\n", name->c_str(), seconds,
                resources.GetLoadedCount());
    assets.Close();
}

} // namespace duct::editor
