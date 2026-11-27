#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_document_controller.h"

#include "editor-app/app/product/editor_asset_references.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/workbench/document/editor_scene_binding.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workbench/document/editor_scene_file_io.h"

#include "engine/application/engine_context.h"
#include "engine/core/config/project_config.h"
#include "engine/core/hash/crc32.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/io/vfs.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_load_request.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_lightmaps.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "engine/ui/editor_tools/editor_tool.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/editor_tools/select_tool.h"
#include "engine/ui/editor_tools/translate_tool.h"
#include "tests/shared/temp_dir.h"
#include "tests/unit/editor_app/assets/editor_box_resource_test_support.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_database/project_asset_write_session.h"

#include <gtest/gtest.h>

#if defined(DUCT_PLATFORM_WINDOWS) && defined(_DEBUG)
#include <crtdbg.h>
#endif

#include <array>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

struct ControllerHarness {
    duct::core::TypeRegistry typeRegistry;
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    duct::scene::Serializer serializer{typeRegistry};
    duct::editor_framework::CommandStack commandStack;
    duct::editor_framework::EditContext editContext{.sceneWorld = &sceneWorld};
    duct::editor::SceneInteractionSession interaction;
    duct::editor::SelectionController selectionController;
    duct::editor::ToolManager tools;
    std::optional<duct::editor::SceneEditCoordinator> sceneEdit;
    duct::editor_framework::DocumentRegistry documents;
    duct::editor::SceneBinding binding;
    duct::editor::ProjectSession projectSession;
    duct::io::VFS resourceVfs;
    duct::resource::Registry resources{resourceVfs};
    duct::resource::AssetRegistry assets;

    ControllerHarness() {
        sceneEdit.emplace(editContext, interaction, selectionController);
        sceneEdit->SetToolManager(&tools);
        EXPECT_TRUE(tools.Register(std::make_unique<duct::editor::SelectTool>()).IsOk());
        EXPECT_TRUE(tools.Register(std::make_unique<duct::editor::TranslateTool>()).IsOk());
        EXPECT_TRUE(tools.Activate("select").IsOk());
    }

    void BindActiveDocument() { sceneEdit->SetActiveDocument(documents.GetActiveDocument()); }

    [[nodiscard]] auto Controller() -> duct::editor::SceneDocumentController {
        return duct::editor::SceneDocumentController(duct::editor::SceneDocumentControllerDesc{
            .documents = &documents,
            .sceneWorld = &sceneWorld,
            .serializer = &serializer,
            .commandStack = &commandStack,
            .sceneEdit = &*sceneEdit,
            .binding = &binding,
            .projectSession = &projectSession,
        });
    }

    void SetProject(std::filesystem::path projectRoot, std::filesystem::path contentRoot) {
        std::filesystem::create_directories(contentRoot);
        projectSession.project = duct::config::Project{
            .name = "ControllerProject",
            .projectPath = projectRoot / "ControllerProject.ductproj",
            .projectRoot = std::move(projectRoot),
            .contentRoot = std::move(contentRoot),
            .defaultScene = "Scenes/Main.ductscene",
            .engineConfigPath = "Config/engine.toml",
        };
    }

    [[nodiscard]] auto RegisterUnsaved(bool requiresInitialSave = true)
        -> duct::editor_framework::DocumentInstanceId {
        auto doc = duct::editor::SceneDocument::Create(
            duct::editor::SceneDocumentSource::Unsaved("Untitled.ductscene"), sceneWorld,
            serializer, commandStack, ProjectContentRoot(), 41, requiresInitialSave,
            projectSession.HasProject() ? std::optional{projectSession.project->projectRoot}
                                        : std::nullopt);
        EXPECT_TRUE(doc.IsOk()) << doc.GetError().Message();
        auto handle = documents.Register(std::move(doc).Unwrap());
        EXPECT_TRUE(handle.IsOk()) << handle.GetError().Message();
        documents.SetActiveDocument(handle.Unwrap());
        binding = duct::editor::SceneBinding{
            .requiresInitialSave = requiresInitialSave,
        };
        BindActiveDocument();
        return handle.Unwrap();
    }

    [[nodiscard]] auto RegisterProjectScene(const std::filesystem::path& absolutePath,
                                            const std::filesystem::path& relativePath)
        -> duct::editor_framework::DocumentInstanceId {
        auto doc = duct::editor::SceneDocument::Create(
            duct::editor::SceneDocumentSource::ProjectSceneFile(absolutePath, relativePath),
            sceneWorld, serializer, commandStack, ProjectContentRoot(), 0, false,
            projectSession.project->projectRoot);
        EXPECT_TRUE(doc.IsOk()) << doc.GetError().Message();
        auto handle = documents.Register(std::move(doc).Unwrap());
        EXPECT_TRUE(handle.IsOk()) << handle.GetError().Message();
        documents.SetActiveDocument(handle.Unwrap());
        binding = duct::editor::SceneBinding{
            .scenePath = absolutePath,
            .loadedFromDisk = true,
            .requiresInitialSave = false,
        };
        BindActiveDocument();
        return handle.Unwrap();
    }

    [[nodiscard]] auto ProjectContentRoot() const -> std::optional<std::filesystem::path> {
        if (projectSession.HasProject()) {
            return projectSession.project->contentRoot;
        }
        return std::nullopt;
    }
};

[[nodiscard]] auto ReadTransform(duct::scene::World& world, duct::ecs::EntityHandle entity)
    -> duct::scene::Transform {
    const auto* transform = world.GetWorld().TryGetComponent<duct::scene::Transform>(entity);
    EXPECT_NE(transform, nullptr);
    return transform != nullptr ? *transform : duct::scene::Transform{};
}

[[nodiscard]] auto MakeGizmoObservation(duct::core::SceneEntityId entityId,
                                        const duct::scene::Transform& source,
                                        const duct::scene::Transform& candidate, bool usingGizmo,
                                        bool changed) -> duct::editor::GizmoObservation {
    duct::editor::GizmoObservation observation;
    observation.entityId = entityId;
    observation.source = source;
    observation.candidate = candidate;
    observation.available = true;
    observation.usingGizmo = usingGizmo;
    observation.changed = changed;
    observation.started = usingGizmo;
    observation.ended = !usingGizmo;
    return observation;
}

[[nodiscard]] auto LoadSavedPositionX(duct::scene::Serializer& serializer,
                                      const std::filesystem::path& path,
                                      duct::core::SceneEntityId id) -> float {
    auto bytes = duct::editor::ReadBinaryFile(path);
    EXPECT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    if (bytes.IsErr()) {
        return -1.0F;
    }
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    auto loaded = serializer.Load(sceneWorld, bytes.Unwrap());
    EXPECT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    if (loaded.IsErr()) {
        return -1.0F;
    }
    const auto handle = sceneWorld.FindBySceneId(id);
    EXPECT_TRUE(handle.has_value());
    if (!handle.has_value()) {
        return -1.0F;
    }
    return ReadTransform(sceneWorld, *handle).position.x;
}

struct SceneResourceIds {
    duct::core::AssetId meshId{0x1111000000000001ULL, 1};
    duct::core::AssetId materialId{0x2222000000000002ULL, 1};
    duct::core::AssetId textureId{0x3333000000000003ULL, 1};
};

[[nodiscard]] auto RegisterSceneResources(duct::editor::test_support::BoxResourceHarness& harness,
                                          const SceneResourceIds& ids, bool withTexture) -> bool {
    auto mesh = harness.resources.RegisterLoaded<duct::resource::MeshResource>(
        "/scene/mesh", duct::resource::MeshResource{});
    EXPECT_TRUE(mesh.IsOk()) << mesh.GetError().Message();
    if (mesh.IsErr()) {
        return false;
    }
    duct::resource::MaterialTextureSlots slots;
    if (withTexture) {
        slots.baseColorMap.texture.assetId = ids.textureId;
    }
    auto material = harness.resources.RegisterLoaded<duct::resource::MaterialResource>(
        "/scene/material",
        duct::resource::MaterialResource(duct::math::float4{1.0F, 1.0F, 1.0F, 1.0F}, 0.0F, 0.5F,
                                         1.0F, duct::math::float3{}, slots));
    EXPECT_TRUE(material.IsOk()) << material.GetError().Message();
    if (material.IsErr()) {
        return false;
    }
    if (withTexture) {
        auto texture = harness.resources.RegisterLoaded<duct::resource::TextureResource>(
            "/scene/texture", duct::resource::TextureResource{});
        EXPECT_TRUE(texture.IsOk()) << texture.GetError().Message();
        if (texture.IsErr()) {
            return false;
        }
        auto registeredTexture = harness.assets.RegisterAsset(
            ids.textureId, "/scene/texture",
            duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash());
        EXPECT_TRUE(registeredTexture.IsOk()) << registeredTexture.GetError().Message();
        if (registeredTexture.IsErr()) {
            return false;
        }
    }
    auto registeredMesh = harness.assets.RegisterAsset(
        ids.meshId, "/scene/mesh",
        duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash());
    EXPECT_TRUE(registeredMesh.IsOk()) << registeredMesh.GetError().Message();
    if (registeredMesh.IsErr()) {
        return false;
    }
    auto registeredMaterial = harness.assets.RegisterAsset(
        ids.materialId, "/scene/material",
        duct::resource::Traits<duct::resource::MaterialResource>::GetTypeHash());
    EXPECT_TRUE(registeredMaterial.IsOk()) << registeredMaterial.GetError().Message();
    return registeredMaterial.IsOk();
}

[[nodiscard]] auto AddMeshRenderer(duct::scene::World& sceneWorld, duct::ecs::World& world,
                                   duct::core::AssetId meshId, duct::core::AssetId materialId)
    -> bool {
    auto created = sceneWorld.CreateEntity();
    EXPECT_TRUE(created.IsOk()) << created.GetError().Message();
    if (created.IsErr()) {
        return false;
    }
    auto renderer = world.AddComponent<duct::scene::MeshRenderer>(created.Unwrap());
    EXPECT_TRUE(renderer.IsOk()) << renderer.GetError().Message();
    if (renderer.IsErr()) {
        return false;
    }
    renderer.Unwrap().get().meshRef.assetId = meshId;
    if (!materialId.IsNull()) {
        duct::resource::Ref<duct::resource::MaterialResource> material;
        material.assetId = materialId;
        renderer.Unwrap().get().materials.push_back(material);
    }
    return true;
}

[[nodiscard]] auto
InitializeResourceController(ControllerHarness& harness,
                             duct::editor::test_support::BoxResourceHarness& resources)
    -> duct::editor::DocumentController {
    duct::editor::DocumentController controller;
    auto initialized = controller.Initialize(duct::editor::DocumentControllerDesc{
        .documents = &harness.documents,
        .editContext = &harness.editContext,
        .serializer = &harness.serializer,
        .binding = &harness.binding,
        .projectSession = &harness.projectSession,
        .sceneEdit = &*harness.sceneEdit,
        .resources = &resources.resources,
        .assets = &resources.assets,
    });
    EXPECT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    return controller;
}

[[nodiscard]] auto SaveFixtureSceneFile(duct::scene::Serializer& serializer,
                                        const std::filesystem::path& path, std::size_t entityCount)
    -> duct::Result<void> {
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    for (std::size_t i = 0; i < entityCount; ++i) {
        auto entity = sceneWorld.CreateEntity();
        if (entity.IsErr()) {
            return duct::Result<void>::Err(std::move(entity).TakeError());
        }
    }

    auto bytes = serializer.Save(sceneWorld);
    if (bytes.IsErr()) {
        return duct::Result<void>::Err(std::move(bytes).TakeError());
    }
    const auto& payload = bytes.Unwrap();
    return duct::editor::WriteBinaryFileAtomic(path, std::span<const std::byte>{payload});
}

void AppendU32Le(std::vector<std::byte>& data, std::uint32_t value) {
    data.push_back(static_cast<std::byte>(value & 0xFFU));
    data.push_back(static_cast<std::byte>((value >> 8U) & 0xFFU));
    data.push_back(static_cast<std::byte>((value >> 16U) & 0xFFU));
    data.push_back(static_cast<std::byte>((value >> 24U) & 0xFFU));
}

void AppendU64Le(std::vector<std::byte>& data, std::uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8) {
        data.push_back(static_cast<std::byte>((value >> shift) & 0xFFULL));
    }
}

void AppendSceneEntityIdLe(std::vector<std::byte>& data, duct::core::SceneEntityId id) {
    AppendU64Le(data, id.hi);
    AppendU64Le(data, id.lo);
}

// Appends one unknown component record to a v7 scene file, preserving every
// existing byte and computing the payload CRC.
void AppendUnknownRecord(std::vector<std::byte>& data, duct::core::SceneEntityId entity,
                         std::uint64_t typeHash, std::uint32_t schemaVersion,
                         const std::vector<std::byte>& payload) {
    const auto entityCount =
        static_cast<std::uint32_t>(data[8]) | (static_cast<std::uint32_t>(data[9]) << 8) |
        (static_cast<std::uint32_t>(data[10]) << 16) | (static_cast<std::uint32_t>(data[11]) << 24);
    constexpr std::size_t kSceneHeaderBytes = 28;
    std::size_t offset = kSceneHeaderBytes + static_cast<std::size_t>(entityCount) * 16;
    const auto metadataSize = static_cast<std::uint32_t>(data[offset]) |
                              (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
                              (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
                              (static_cast<std::uint32_t>(data[offset + 3]) << 24);
    const std::size_t recordCountPos = offset + 4 + metadataSize;

    std::vector<std::byte> result;
    result.insert(result.end(), data.begin(),
                  data.begin() + static_cast<std::ptrdiff_t>(recordCountPos));
    const auto recordCount = static_cast<std::uint32_t>(data[recordCountPos]) |
                             (static_cast<std::uint32_t>(data[recordCountPos + 1]) << 8) |
                             (static_cast<std::uint32_t>(data[recordCountPos + 2]) << 16) |
                             (static_cast<std::uint32_t>(data[recordCountPos + 3]) << 24);
    AppendU32Le(result, recordCount + 1U);
    result.insert(result.end(), data.begin() + static_cast<std::ptrdiff_t>(recordCountPos + 4),
                  data.end());

    AppendSceneEntityIdLe(result, entity);
    AppendU64Le(result, typeHash);
    AppendU32Le(result, schemaVersion);
    AppendU32Le(result, static_cast<std::uint32_t>(payload.size()));
    AppendU32Le(result, duct::core::Crc32(std::span<const std::byte>{payload}));
    result.insert(result.end(), payload.begin(), payload.end());
    data = std::move(result);
}

// One-entity v7 scene with an appended unknown record; returns the entity id.
auto MakeUnknownRecordSceneBytes(duct::scene::Serializer& serializer,
                                 duct::core::SceneEntityId& outEntityId) -> std::vector<std::byte> {
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    auto entity = sceneWorld.CreateEntity().Unwrap();
    outEntityId = sceneWorld.GetSceneId(entity).value();

    auto saved = serializer.Save(sceneWorld);
    EXPECT_TRUE(saved.IsOk()) << saved.GetError().Message();
    auto data = saved.Unwrap();
    const std::vector<std::byte> payload{std::byte{0xAB}, std::byte{0xCD}, std::byte{0xEF}};
    AppendUnknownRecord(data, outEntityId, 0xDEADBEEFU, 3U, payload);
    return data;
}

} // namespace

TEST(EditorSceneDocumentController, UnsavedSaveReturnsSaveAsRequired) {
    ControllerHarness harness;
    const auto handle = harness.RegisterUnsaved();
    ASSERT_TRUE(handle.IsValid());
    auto controller = harness.Controller();

    auto saved = controller.SaveActiveScene();

    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap(), duct::editor::SaveSceneDocumentStatus::SaveAsRequired);
    EXPECT_TRUE(harness.binding.scenePath.empty());
    EXPECT_TRUE(harness.binding.requiresInitialSave);
}

TEST(EditorSceneDocumentController, SaveAsCancelKeepsUnsavedDocument) {
    ControllerHarness harness;
    const auto handle = harness.RegisterUnsaved();
    const auto originalId = harness.documents.GetActiveDocument()->Id();
    auto controller = harness.Controller();

    auto saved = controller.SaveActiveSceneAs(std::nullopt);

    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap(), duct::editor::SaveSceneDocumentStatus::Cancelled);
    EXPECT_EQ(harness.documents.ActiveDocument(), handle);
    ASSERT_NE(harness.documents.GetActiveDocument(), nullptr);
    EXPECT_EQ(harness.documents.GetActiveDocument()->Id(), originalId);
    EXPECT_TRUE(harness.documents.GetActiveDocument()->IsDirty());
    EXPECT_TRUE(harness.binding.scenePath.empty());
}

TEST(EditorSceneDocumentController, SaveAsInsideProjectRekeysDocumentAndBinding) {
    auto temp = duct::tests::TempDir::Create("editor_scene_doc_controller_save_as").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto target = contentRoot / "Scenes" / "Saved.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto handle = harness.RegisterUnsaved();
    const auto oldId = harness.documents.GetActiveDocument()->Id();
    auto controller = harness.Controller();

    auto saved = controller.SaveActiveSceneAs(target);

    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap(), duct::editor::SaveSceneDocumentStatus::Saved);
    EXPECT_TRUE(harness.documents.Find(oldId).IsErr());
    ASSERT_EQ(harness.documents.ActiveDocument(), handle);
    auto* active = harness.documents.GetActiveDocument();
    ASSERT_NE(active, nullptr);
    EXPECT_EQ(active->Id().projectRelativeSourcePath, "Scenes/Saved.ductscene");
    EXPECT_FALSE(active->IsDirty());
    EXPECT_EQ(harness.binding.scenePath, std::filesystem::weakly_canonical(target));
    EXPECT_TRUE(harness.binding.loadedFromDisk);
    EXPECT_FALSE(harness.binding.requiresInitialSave);
}

TEST(EditorSceneDocumentController, OpenSceneRejectsDirtyActiveDocument) {
    auto temp = duct::tests::TempDir::Create("editor_scene_doc_controller_dirty_open").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto target = contentRoot / "Scenes" / "Opened.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto handle = harness.RegisterUnsaved();
    ASSERT_TRUE(handle.IsValid());
    ASSERT_TRUE(SaveFixtureSceneFile(harness.serializer, target, 1).IsOk());
    auto controller = harness.Controller();

    auto opened = controller.OpenScene(target);

    ASSERT_TRUE(opened.IsErr());
    EXPECT_EQ(opened.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(harness.world.GetEntityCount(), 0U);
    EXPECT_TRUE(harness.documents.GetActiveDocument()->IsDirty());
}

TEST(EditorSceneDocumentController, OpenSceneReplaceDirtyPolicyCommitsSelectedScene) {
    auto temp =
        duct::tests::TempDir::Create("editor_scene_doc_controller_replace_dirty_open").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto target = contentRoot / "Scenes" / "Opened.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto handle = harness.RegisterUnsaved();
    ASSERT_TRUE(handle.IsValid());
    ASSERT_TRUE(SaveFixtureSceneFile(harness.serializer, target, 2).IsOk());
    ASSERT_TRUE(harness.sceneWorld
                    .SetLightmaps(std::make_shared<duct::scene::LightmapSet>(
                        duct::scene::LightmapSet{.atlas = {1, 1}}))
                    .IsOk());
    auto controller = harness.Controller();

    auto opened = controller.OpenScene(target, duct::editor::OpenSceneDirtyPolicy::ReplaceDirty);

    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_EQ(opened.Unwrap().status, duct::editor::OpenSceneDocumentStatus::Opened);
    EXPECT_EQ(harness.world.GetEntityCount(), 2U);
    EXPECT_EQ(harness.sceneWorld.GetLightmaps(), nullptr);
    auto* active = harness.documents.GetActiveDocument();
    ASSERT_NE(active, nullptr);
    EXPECT_EQ(active->Id().projectRelativeSourcePath, "Scenes/Opened.ductscene");
    EXPECT_FALSE(active->IsDirty());
    EXPECT_FALSE(harness.editContext.selection.HasSelection());
    EXPECT_EQ(harness.binding.scenePath, std::filesystem::weakly_canonical(target));
}

TEST(EditorSceneDocumentController, OpenSceneInvalidFileKeepsWorldAndDocument) {
    auto temp = duct::tests::TempDir::Create("editor_scene_doc_controller_invalid_open").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto currentPath = contentRoot / "Scenes" / "Current.ductscene";
    const auto invalidPath = contentRoot / "Scenes" / "Invalid.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    ASSERT_TRUE(harness.sceneWorld.CreateEntity().IsOk());
    const auto handle = harness.RegisterProjectScene(currentPath, "Scenes/Current.ductscene");
    ASSERT_TRUE(handle.IsValid());
    const auto originalId = harness.documents.GetActiveDocument()->Id();
    const std::vector<std::byte> invalidBytes{std::byte{'b'}, std::byte{'a'}, std::byte{'d'}};
    ASSERT_TRUE(
        duct::editor::WriteBinaryFileAtomic(invalidPath, std::span<const std::byte>{invalidBytes})
            .IsOk());
    auto controller = harness.Controller();

    auto opened = controller.OpenScene(invalidPath);

    ASSERT_TRUE(opened.IsErr());
    EXPECT_EQ(harness.world.GetEntityCount(), 1U);
    ASSERT_NE(harness.documents.GetActiveDocument(), nullptr);
    EXPECT_EQ(harness.documents.GetActiveDocument()->Id(), originalId);
    EXPECT_EQ(harness.binding.scenePath, currentPath);
}

TEST(EditorSceneDocumentController, OpenSceneLoadsIntoTempWorldThenReplacesDocument) {
    auto temp = duct::tests::TempDir::Create("editor_scene_doc_controller_open").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto currentPath = contentRoot / "Scenes" / "Current.ductscene";
    const auto target = contentRoot / "Scenes" / "Opened.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto handle = harness.RegisterProjectScene(currentPath, "Scenes/Current.ductscene");
    ASSERT_TRUE(handle.IsValid());
    ASSERT_TRUE(SaveFixtureSceneFile(harness.serializer, target, 2).IsOk());
    auto controller = harness.Controller();

    auto opened = controller.OpenScene(target);

    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_EQ(opened.Unwrap().status, duct::editor::OpenSceneDocumentStatus::Opened);
    EXPECT_EQ(harness.world.GetEntityCount(), 2U);
    EXPECT_FALSE(harness.editContext.selection.HasSelection());
    auto* active = harness.documents.GetActiveDocument();
    ASSERT_NE(active, nullptr);
    EXPECT_EQ(active->Id().projectRelativeSourcePath, "Scenes/Opened.ductscene");
    EXPECT_FALSE(active->IsDirty());
    EXPECT_EQ(harness.binding.scenePath, std::filesystem::weakly_canonical(target));
    EXPECT_TRUE(harness.binding.loadedFromDisk);
    EXPECT_FALSE(harness.binding.requiresInitialSave);
}

TEST(EditorSceneDocumentController, OpenSceneClearsSelectionVisibilityAndLocksThroughCoordinator) {
    auto temp = duct::tests::TempDir::Create("editor_scene_doc_controller_open_selection").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto currentPath = contentRoot / "Scenes" / "Current.ductscene";
    const auto target = contentRoot / "Scenes" / "Opened.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto handle = harness.RegisterProjectScene(currentPath, "Scenes/Current.ductscene");
    ASSERT_TRUE(handle.IsValid());
    auto created = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    harness.editContext.selection.SelectSingle(created.Unwrap());
    ASSERT_TRUE(
        harness.sceneEdit->SetEntityLocked(*harness.sceneWorld.GetSceneId(created.Unwrap()), true)
            .IsOk());
    const auto hidden = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(hidden.IsOk());
    ASSERT_TRUE(
        harness.sceneEdit->SetEntityVisible(*harness.sceneWorld.GetSceneId(hidden.Unwrap()), false)
            .IsOk());
    ASSERT_EQ(harness.sceneEdit->HiddenSceneIds().size(), 1U);
    ASSERT_EQ(harness.sceneEdit->LockedSceneIds().size(), 1U);
    const auto generation = harness.sceneEdit->SelectionGeneration();
    ASSERT_TRUE(SaveFixtureSceneFile(harness.serializer, target, 1).IsOk());
    auto controller = harness.Controller();

    auto opened = controller.OpenScene(target);

    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_FALSE(harness.editContext.selection.HasSelection());
    EXPECT_EQ(harness.sceneEdit->SelectionGeneration(), generation + 1U);
    EXPECT_TRUE(harness.sceneEdit->HiddenSceneIds().empty());
    EXPECT_TRUE(harness.sceneEdit->LockedSceneIds().empty());
}

TEST(EditorDocumentController, UnsavedDocumentScanIncludesInactiveDocuments) {
    auto temp = duct::tests::TempDir::Create("editor_document_controller_inactive_dirty").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto currentPath = contentRoot / "Scenes" / "Current.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto active = harness.RegisterProjectScene(currentPath, "Scenes/Current.ductscene");
    ASSERT_TRUE(active.IsValid());

    auto inactiveDirtyDoc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::Unsaved("Scratch.ductscene"), harness.sceneWorld,
        harness.serializer, harness.commandStack, harness.ProjectContentRoot(), 9001, true);
    ASSERT_TRUE(inactiveDirtyDoc.IsOk()) << inactiveDirtyDoc.GetError().Message();
    auto inactiveHandle = harness.documents.Register(std::move(inactiveDirtyDoc).Unwrap());
    ASSERT_TRUE(inactiveHandle.IsOk()) << inactiveHandle.GetError().Message();
    harness.documents.SetActiveDocument(active);

    duct::editor::DocumentController controller;
    auto initialized = controller.Initialize(duct::editor::DocumentControllerDesc{
        .documents = &harness.documents,
        .editContext = &harness.editContext,
        .serializer = &harness.serializer,
        .binding = &harness.binding,
        .projectSession = &harness.projectSession,
        .sceneEdit = &*harness.sceneEdit,
        .resources = &harness.resources,
        .assets = &harness.assets,
    });
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();

    EXPECT_TRUE(controller.HasUnsavedDocument());
    EXPECT_FALSE(controller.CanSaveSceneNow());
}

TEST(EditorDocumentController, SyncBindingFromActiveDocumentNoopsWithoutScene) {
    auto temp = duct::tests::TempDir::Create("editor_document_controller_sync_noop").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto stale = contentRoot / "Scenes" / "Stale.ductscene";
    harness.binding = duct::editor::SceneBinding{.scenePath = stale};

    duct::editor::DocumentController controller;
    auto initialized = controller.Initialize(duct::editor::DocumentControllerDesc{
        .documents = &harness.documents,
        .editContext = &harness.editContext,
        .serializer = &harness.serializer,
        .binding = &harness.binding,
        .projectSession = &harness.projectSession,
        .sceneEdit = &*harness.sceneEdit,
        .resources = &harness.resources,
        .assets = &harness.assets,
    });
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    ASSERT_TRUE(controller.SyncBindingFromActiveDocument(&harness.sceneWorld).IsOk());
    EXPECT_EQ(harness.binding.scenePath, stale);
}

TEST(EditorSceneDocumentController, OpenSceneCarriesUnknownComponentLoadReport) {
    auto temp = duct::tests::TempDir::Create("editor_scene_doc_controller_unknown_open").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto target = contentRoot / "Scenes" / "Opened.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto handle = harness.RegisterUnsaved(false);
    ASSERT_TRUE(handle.IsValid());

    duct::core::SceneEntityId entityId{};
    auto bytes = MakeUnknownRecordSceneBytes(harness.serializer, entityId);
    ASSERT_TRUE(
        duct::editor::WriteBinaryFileAtomic(target, std::span<const std::byte>{bytes}).IsOk());
    auto controller = harness.Controller();

    auto opened = controller.OpenScene(target);

    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    auto result = std::move(opened).Unwrap();
    EXPECT_EQ(result.status, duct::editor::OpenSceneDocumentStatus::Opened);
    EXPECT_TRUE(result.report.HasUnknownComponents());
    ASSERT_EQ(result.report.unknownComponents.size(), 1u);
    EXPECT_EQ(result.report.unknownComponents[0].typeHash, 0xDEADBEEFU);
    EXPECT_EQ(result.report.unknownComponents[0].schemaVersion, 3u);
    EXPECT_EQ(result.report.unknownComponents[0].count, 1u);
    ASSERT_EQ(result.report.unknownComponents[0].entities.size(), 1u);
    EXPECT_EQ(result.report.unknownComponents[0].entities[0], entityId);
    // The opaque payload is live in the new world's store.
    EXPECT_TRUE(harness.sceneWorld.HasUnknownComponents(entityId));
}

TEST(EditorSceneDocumentController, OpenSceneFailureKeepsPreviousUnknownStore) {
    auto temp =
        duct::tests::TempDir::Create("editor_scene_doc_controller_rollback_unknown").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto currentPath = contentRoot / "Scenes" / "Current.ductscene";
    const auto invalidPath = contentRoot / "Scenes" / "Invalid.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);

    duct::core::SceneEntityId entityId{};
    auto bytes = MakeUnknownRecordSceneBytes(harness.serializer, entityId);
    auto loaded = harness.serializer.Load(harness.sceneWorld, bytes);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_TRUE(loaded.Unwrap().HasUnknownComponents());
    EXPECT_TRUE(harness.sceneWorld.HasUnknownComponents(entityId));

    const auto handle = harness.RegisterProjectScene(currentPath, "Scenes/Current.ductscene");
    ASSERT_TRUE(handle.IsValid());
    const std::vector<std::byte> invalidBytes{std::byte{'b'}, std::byte{'a'}, std::byte{'d'}};
    ASSERT_TRUE(
        duct::editor::WriteBinaryFileAtomic(invalidPath, std::span<const std::byte>{invalidBytes})
            .IsOk());
    auto controller = harness.Controller();

    auto opened = controller.OpenScene(invalidPath);

    ASSERT_TRUE(opened.IsErr());
    // Old world and its unknown store are fully restored.
    EXPECT_EQ(harness.world.GetEntityCount(), 1u);
    EXPECT_TRUE(harness.sceneWorld.HasUnknownComponents(entityId));
    auto records = harness.sceneWorld.GetUnknownComponents(entityId);
    ASSERT_EQ(records.size(), 1u);
    EXPECT_EQ(records[0].typeHash, 0xDEADBEEFU);
    EXPECT_EQ(records[0].payload,
              (std::vector<std::byte>{std::byte{0xAB}, std::byte{0xCD}, std::byte{0xEF}}));
}

TEST(EditorSceneDocumentController, OpenSceneSwitchDoesNotLeakPreviousUnknownStore) {
    auto temp = duct::tests::TempDir::Create("editor_scene_doc_controller_switch_unknown").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto currentPath = contentRoot / "Scenes" / "Current.ductscene";
    const auto target = contentRoot / "Scenes" / "Opened.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);

    duct::core::SceneEntityId entityId{};
    auto bytes = MakeUnknownRecordSceneBytes(harness.serializer, entityId);
    auto loaded = harness.serializer.Load(harness.sceneWorld, bytes);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_TRUE(harness.sceneWorld.HasUnknownComponents(entityId));

    const auto handle = harness.RegisterProjectScene(currentPath, "Scenes/Current.ductscene");
    ASSERT_TRUE(handle.IsValid());
    ASSERT_TRUE(SaveFixtureSceneFile(harness.serializer, target, 2).IsOk());
    auto controller = harness.Controller();

    auto opened = controller.OpenScene(target);

    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_EQ(opened.Unwrap().status, duct::editor::OpenSceneDocumentStatus::Opened);
    EXPECT_EQ(harness.world.GetEntityCount(), 2u);
    // The old scene's opaque records do not leak into the new world.
    EXPECT_FALSE(harness.sceneWorld.HasUnknownComponents(entityId));
    EXPECT_TRUE(harness.sceneWorld.GetUnknownComponents(entityId).empty());
}

struct QuitControl final : duct::app::IApplicationControl {
    auto GetFrameTiming() const noexcept -> std::optional<duct::app::FrameTiming> override {
        return std::nullopt;
    }
    auto GetCpuScopeTiming() const noexcept
        -> std::optional<duct::app::CpuScopeFrameTiming> override {
        return std::nullopt;
    }
    void SetCpuScopeRecordingEnabled(bool) noexcept override {}
    auto GetGpuFrameTiming() const noexcept -> const duct::app::GpuFrameTiming& override {
        static const duct::app::GpuFrameTiming kUnavailable;
        return kUnavailable;
    }

    void RequestQuit() override { quit = true; }
    auto RequestPlaySession(duct::app::PlaySessionAction) -> duct::Result<void> override {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidState,
                                       "Document test does not own a Play session",
                                       duct::ErrorSubsystem::Application);
    }
    auto TakePlaySessionError() -> std::optional<duct::Error> override { return std::nullopt; }
    void ReleaseGameInput() noexcept override {}
    bool quit = false;
};

TEST(EditorSceneDocumentController, SaveAsFailureKeepsSourceIdentityAndBinding) {
    auto temp = duct::tests::TempDir::Create("editor_scene_doc_controller_save_as_fail").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto target = contentRoot / "Scenes" / "Saved.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto handle = harness.RegisterUnsaved();
    const auto originalId = harness.documents.GetActiveDocument()->Id();
    auto writer = duct::asset_database::WriteSession::Begin(temp.Subpath("Project"));
    ASSERT_TRUE(writer.IsOk());
    auto controller = harness.Controller();

    auto saved = controller.SaveActiveSceneAs(target);

    EXPECT_TRUE(saved.IsErr());
    EXPECT_EQ(harness.documents.ActiveDocument(), handle);
    EXPECT_EQ(harness.documents.GetActiveDocument()->Id(), originalId);
    EXPECT_EQ(harness.documents.GetActiveDocument()->SourcePath(), std::nullopt);
    EXPECT_TRUE(harness.documents.GetActiveDocument()->IsDirty());
    EXPECT_TRUE(harness.binding.scenePath.empty());
    EXPECT_TRUE(harness.binding.requiresInitialSave);
    EXPECT_FALSE(std::filesystem::exists(target));
    EXPECT_FALSE(std::filesystem::exists(duct::asset_database::SourceMetaPathFor(target)));
}

TEST(EditorSceneDocumentController, BusyWriterDoesNotReturnSaved) {
    auto temp = duct::tests::TempDir::Create("editor_scene_doc_controller_busy_save").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto path = contentRoot / "Scenes" / "Main.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Scenes/Main.ductscene"),
        harness.sceneWorld, harness.serializer, harness.commandStack, contentRoot, 0, true,
        temp.Subpath("Project"));
    ASSERT_TRUE(doc.IsOk());
    auto handle = harness.documents.Register(std::move(doc).Unwrap());
    ASSERT_TRUE(handle.IsOk());
    harness.documents.SetActiveDocument(handle.Unwrap());
    harness.binding.requiresInitialSave = true;
    auto writer = duct::asset_database::WriteSession::Begin(temp.Subpath("Project"));
    ASSERT_TRUE(writer.IsOk());
    auto controller = harness.Controller();

    auto saved = controller.SaveActiveScene();
    EXPECT_TRUE(saved.IsErr());
    EXPECT_TRUE(harness.documents.GetActiveDocument()->IsDirty());
    EXPECT_TRUE(harness.binding.requiresInitialSave);
    EXPECT_FALSE(std::filesystem::exists(path));
}

TEST(EditorSceneDocumentController, DirectSaveAndSaveActiveSceneCommitIdentityTogether) {
    auto temp = duct::tests::TempDir::Create("editor_scene_doc_controller_save_contract").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto path = contentRoot / "Scenes" / "Main.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Scenes/Main.ductscene"),
        harness.sceneWorld, harness.serializer, harness.commandStack, contentRoot, 0, true,
        temp.Subpath("Project"));
    ASSERT_TRUE(doc.IsOk());
    auto handle = harness.documents.Register(std::move(doc).Unwrap());
    ASSERT_TRUE(handle.IsOk());
    harness.documents.SetActiveDocument(handle.Unwrap());
    auto* sceneDocument =
        dynamic_cast<duct::editor::SceneDocument*>(harness.documents.GetActiveDocument());
    ASSERT_NE(sceneDocument, nullptr);
    auto controller = harness.Controller();

    auto saved = controller.SaveActiveScene();
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap(), duct::editor::SaveSceneDocumentStatus::Saved);
    auto metadata = duct::asset_database::LoadSourceMeta(path);
    ASSERT_TRUE(metadata.IsOk()) << metadata.GetError().Message();
    EXPECT_EQ(sceneDocument->Source().sourceAssetId, metadata.Unwrap().assetId);
    EXPECT_FALSE(sceneDocument->IsDirty());
    EXPECT_EQ(harness.binding.scenePath, std::filesystem::weakly_canonical(path));

    auto again = sceneDocument->Save();
    ASSERT_TRUE(again.IsOk()) << again.GetError().Message();
    auto againMeta = duct::asset_database::LoadSourceMeta(path);
    ASSERT_TRUE(againMeta.IsOk());
    EXPECT_EQ(againMeta.Unwrap().assetId, metadata.Unwrap().assetId);
    EXPECT_EQ(sceneDocument->Source().sourceAssetId, metadata.Unwrap().assetId);
}

TEST(EditorDocumentController, SaveAndCloseQuitsOnlyAfterCommittedSave) {
    auto temp = duct::tests::TempDir::Create("editor_doc_controller_close_save").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto path = contentRoot / "Scenes" / "Main.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Scenes/Main.ductscene"),
        harness.sceneWorld, harness.serializer, harness.commandStack, contentRoot, 0, true,
        temp.Subpath("Project"));
    ASSERT_TRUE(doc.IsOk());
    auto handle = harness.documents.Register(std::move(doc).Unwrap());
    ASSERT_TRUE(handle.IsOk());
    harness.documents.SetActiveDocument(handle.Unwrap());
    harness.binding.requiresInitialSave = true;

    duct::editor::DocumentController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::DocumentControllerDesc{
                        .documents = &harness.documents,
                        .editContext = &harness.editContext,
                        .serializer = &harness.serializer,
                        .binding = &harness.binding,
                        .projectSession = &harness.projectSession,
                        .sceneEdit = &*harness.sceneEdit,
                        .resources = &harness.resources,
                        .assets = &harness.assets,
                    })
                    .IsOk());
    auto requested = controller.RequestClose(duct::editor::CloseRequestSource::PlatformClose);
    EXPECT_EQ(requested, duct::app::CloseDecision::Defer);

    QuitControl quit;
    duct::app::EngineContext engine{.applicationControl = &quit, .sceneWorld = &harness.sceneWorld};
    auto closed =
        controller.CompletePendingClose(engine, duct::editor::PendingCloseAction::SaveAndClose);
    ASSERT_TRUE(closed.IsOk()) << closed.GetError().Message();
    EXPECT_TRUE(quit.quit);
    EXPECT_FALSE(controller.PendingClose().has_value());
    EXPECT_FALSE(harness.documents.GetActiveDocument()->IsDirty());
    auto metadata = duct::asset_database::LoadSourceMeta(path);
    ASSERT_TRUE(metadata.IsOk());
    EXPECT_FALSE(metadata.Unwrap().assetId.IsNull());
}

TEST(EditorSceneDocumentController, SaveCancelsActiveGizmoAndWritesPreDragValue) {
    auto temp =
        duct::tests::TempDir::Create("editor_scene_doc_controller_save_cancels_gizmo").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto path = contentRoot / "Scenes" / "Main.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    auto created = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    const auto entity = created.Unwrap();
    const auto id = *harness.sceneWorld.GetSceneId(entity);
    const auto before = ReadTransform(harness.sceneWorld, entity);
    ASSERT_FLOAT_EQ(before.position.x, 0.0F);

    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Scenes/Main.ductscene"),
        harness.sceneWorld, harness.serializer, harness.commandStack, contentRoot, 0, true,
        temp.Subpath("Project"));
    ASSERT_TRUE(doc.IsOk()) << doc.GetError().Message();
    auto handle = harness.documents.Register(std::move(doc).Unwrap());
    ASSERT_TRUE(handle.IsOk()) << handle.GetError().Message();
    harness.documents.SetActiveDocument(handle.Unwrap());
    harness.BindActiveDocument();

    ASSERT_TRUE(harness.sceneEdit->RequestSelection({.targets = {id}}).IsOk());
    duct::scene::Transform preview = before;
    preview.position.x = 7.0F;
    ASSERT_TRUE(
        harness.sceneEdit->ObserveGizmo(MakeGizmoObservation(id, before, preview, true, true))
            .IsOk());
    ASSERT_FLOAT_EQ(ReadTransform(harness.sceneWorld, entity).position.x, 7.0F);

    auto saved = harness.Controller().SaveActiveScene();
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap(), duct::editor::SaveSceneDocumentStatus::Saved);
    EXPECT_FALSE(harness.sceneEdit->HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(harness.sceneWorld, entity).position.x, 0.0F);
    EXPECT_FLOAT_EQ(LoadSavedPositionX(harness.serializer, path, id), 0.0F);
}

TEST(EditorSceneDocumentController, SaveAsCancelsActiveGizmo) {
    auto temp =
        duct::tests::TempDir::Create("editor_scene_doc_controller_save_as_cancels_gizmo").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto target = contentRoot / "Scenes" / "Saved.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    auto created = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    const auto entity = created.Unwrap();
    const auto id = *harness.sceneWorld.GetSceneId(entity);
    const auto before = ReadTransform(harness.sceneWorld, entity);
    const auto handle = harness.RegisterUnsaved();
    ASSERT_TRUE(handle.IsValid());

    ASSERT_TRUE(harness.sceneEdit->RequestSelection({.targets = {id}}).IsOk());
    duct::scene::Transform preview = before;
    preview.position.x = 7.0F;
    ASSERT_TRUE(
        harness.sceneEdit->ObserveGizmo(MakeGizmoObservation(id, before, preview, true, true))
            .IsOk());

    auto saved = harness.Controller().SaveActiveSceneAs(target);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap(), duct::editor::SaveSceneDocumentStatus::Saved);
    EXPECT_FALSE(harness.sceneEdit->HasActiveInteraction());
    EXPECT_FLOAT_EQ(LoadSavedPositionX(harness.serializer, target, id), 0.0F);
}

TEST(EditorSceneDocumentController, SaveAbortsWhenCancelFails) {
    auto temp =
        duct::tests::TempDir::Create("editor_scene_doc_controller_save_cancel_fails").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto path = contentRoot / "Scenes" / "Main.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    auto created = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    const auto entity = created.Unwrap();
    const auto id = *harness.sceneWorld.GetSceneId(entity);
    const auto before = ReadTransform(harness.sceneWorld, entity);

    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Scenes/Main.ductscene"),
        harness.sceneWorld, harness.serializer, harness.commandStack, contentRoot, 0, true,
        temp.Subpath("Project"));
    ASSERT_TRUE(doc.IsOk()) << doc.GetError().Message();
    auto handle = harness.documents.Register(std::move(doc).Unwrap());
    ASSERT_TRUE(handle.IsOk()) << handle.GetError().Message();
    harness.documents.SetActiveDocument(handle.Unwrap());
    harness.BindActiveDocument();

    ASSERT_TRUE(harness.sceneEdit->RequestSelection({.targets = {id}}).IsOk());
    duct::scene::Transform preview = before;
    preview.position.x = 7.0F;
    ASSERT_TRUE(
        harness.sceneEdit->ObserveGizmo(MakeGizmoObservation(id, before, preview, true, true))
            .IsOk());
    ASSERT_TRUE(harness.sceneWorld.DestroyEntity(entity).IsOk());

    auto saved = harness.Controller().SaveActiveScene();
    EXPECT_TRUE(saved.IsErr());
    EXPECT_FALSE(std::filesystem::exists(path));
    EXPECT_FALSE(harness.sceneEdit->HasActiveInteraction());
}

TEST(EditorDocumentController, SaveAndCloseCancelsActiveGizmo) {
    auto temp =
        duct::tests::TempDir::Create("editor_doc_controller_close_save_cancels_gizmo").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto path = contentRoot / "Scenes" / "Main.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    auto created = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    const auto entity = created.Unwrap();
    const auto id = *harness.sceneWorld.GetSceneId(entity);
    const auto before = ReadTransform(harness.sceneWorld, entity);

    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Scenes/Main.ductscene"),
        harness.sceneWorld, harness.serializer, harness.commandStack, contentRoot, 0, true,
        temp.Subpath("Project"));
    ASSERT_TRUE(doc.IsOk()) << doc.GetError().Message();
    auto handle = harness.documents.Register(std::move(doc).Unwrap());
    ASSERT_TRUE(handle.IsOk()) << handle.GetError().Message();
    harness.documents.SetActiveDocument(handle.Unwrap());
    harness.binding.requiresInitialSave = true;
    harness.BindActiveDocument();

    ASSERT_TRUE(harness.sceneEdit->RequestSelection({.targets = {id}}).IsOk());
    duct::scene::Transform preview = before;
    preview.position.x = 7.0F;
    ASSERT_TRUE(
        harness.sceneEdit->ObserveGizmo(MakeGizmoObservation(id, before, preview, true, true))
            .IsOk());

    duct::editor::DocumentController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::DocumentControllerDesc{
                        .documents = &harness.documents,
                        .editContext = &harness.editContext,
                        .serializer = &harness.serializer,
                        .binding = &harness.binding,
                        .projectSession = &harness.projectSession,
                        .sceneEdit = &*harness.sceneEdit,
                        .resources = &harness.resources,
                        .assets = &harness.assets,
                    })
                    .IsOk());
    auto requested = controller.RequestClose(duct::editor::CloseRequestSource::PlatformClose);
    EXPECT_EQ(requested, duct::app::CloseDecision::Defer);

    QuitControl quit;
    duct::app::EngineContext engine{.applicationControl = &quit, .sceneWorld = &harness.sceneWorld};
    auto closed =
        controller.CompletePendingClose(engine, duct::editor::PendingCloseAction::SaveAndClose);
    ASSERT_TRUE(closed.IsOk()) << closed.GetError().Message();
    EXPECT_TRUE(quit.quit);
    EXPECT_FLOAT_EQ(LoadSavedPositionX(harness.serializer, path, id), 0.0F);
}

TEST(EditorDocumentController, SaveAndCloseBusyWriterKeepsPendingClose) {
    auto temp = duct::tests::TempDir::Create("editor_doc_controller_close_busy").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto path = contentRoot / "Scenes" / "Main.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Scenes/Main.ductscene"),
        harness.sceneWorld, harness.serializer, harness.commandStack, contentRoot, 0, true,
        temp.Subpath("Project"));
    ASSERT_TRUE(doc.IsOk());
    auto handle = harness.documents.Register(std::move(doc).Unwrap());
    ASSERT_TRUE(handle.IsOk());
    harness.documents.SetActiveDocument(handle.Unwrap());
    harness.binding.requiresInitialSave = true;
    auto writer = duct::asset_database::WriteSession::Begin(temp.Subpath("Project"));
    ASSERT_TRUE(writer.IsOk());

    duct::editor::DocumentController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::DocumentControllerDesc{
                        .documents = &harness.documents,
                        .editContext = &harness.editContext,
                        .serializer = &harness.serializer,
                        .binding = &harness.binding,
                        .projectSession = &harness.projectSession,
                        .sceneEdit = &*harness.sceneEdit,
                        .resources = &harness.resources,
                        .assets = &harness.assets,
                    })
                    .IsOk());
    EXPECT_EQ(controller.RequestClose(duct::editor::CloseRequestSource::PlatformClose),
              duct::app::CloseDecision::Defer);

    QuitControl quit;
    duct::app::EngineContext engine{.applicationControl = &quit, .sceneWorld = &harness.sceneWorld};
    auto closed =
        controller.CompletePendingClose(engine, duct::editor::PendingCloseAction::SaveAndClose);
    EXPECT_TRUE(closed.IsErr());
    EXPECT_FALSE(quit.quit);
    ASSERT_TRUE(controller.PendingClose().has_value());
    EXPECT_FALSE(controller.PendingClose()->errorMessage.empty());
    EXPECT_TRUE(harness.documents.GetActiveDocument()->IsDirty());
    EXPECT_FALSE(std::filesystem::exists(path));
}

TEST(EditorDocumentController, OperatingSystemShutdownSavesSilentlyWithoutInteractiveClose) {
    auto temp = duct::tests::TempDir::Create("editor_doc_controller_os_shutdown_save").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto path = contentRoot / "Scenes" / "Main.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Scenes/Main.ductscene"),
        harness.sceneWorld, harness.serializer, harness.commandStack, contentRoot, 0, true,
        temp.Subpath("Project"));
    ASSERT_TRUE(doc.IsOk());
    auto handle = harness.documents.Register(std::move(doc).Unwrap());
    ASSERT_TRUE(handle.IsOk());
    harness.documents.SetActiveDocument(handle.Unwrap());
    harness.binding.requiresInitialSave = true;

    duct::editor::DocumentController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::DocumentControllerDesc{
                        .documents = &harness.documents,
                        .editContext = &harness.editContext,
                        .serializer = &harness.serializer,
                        .binding = &harness.binding,
                        .projectSession = &harness.projectSession,
                        .sceneEdit = &*harness.sceneEdit,
                        .resources = &harness.resources,
                        .assets = &harness.assets,
                    })
                    .IsOk());
    duct::app::EngineContext engine{.sceneWorld = &harness.sceneWorld};

    auto decision = controller.RequestOperatingSystemShutdown(engine);

    EXPECT_EQ(decision, duct::app::CloseDecision::Proceed);
    EXPECT_FALSE(controller.PendingClose().has_value())
        << "OS shutdown must never enter the interactive close workflow";
    EXPECT_FALSE(harness.documents.GetActiveDocument()->IsDirty());
    auto metadata = duct::asset_database::LoadSourceMeta(path);
    ASSERT_TRUE(metadata.IsOk());
    EXPECT_FALSE(metadata.Unwrap().assetId.IsNull());

    // Idempotent: a second shutdown request finds nothing left to save.
    EXPECT_EQ(controller.RequestOperatingSystemShutdown(engine), duct::app::CloseDecision::Proceed);
}

TEST(EditorDocumentController, OperatingSystemShutdownDiscardsUnsavableSceneWithoutPrompt) {
    auto temp = duct::tests::TempDir::Create("editor_doc_controller_os_shutdown_discard").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto handle = harness.RegisterUnsaved(true);
    ASSERT_TRUE(handle.IsValid());

    duct::editor::DocumentController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::DocumentControllerDesc{
                        .documents = &harness.documents,
                        .editContext = &harness.editContext,
                        .serializer = &harness.serializer,
                        .binding = &harness.binding,
                        .projectSession = &harness.projectSession,
                        .sceneEdit = &*harness.sceneEdit,
                        .resources = &harness.resources,
                        .assets = &harness.assets,
                    })
                    .IsOk());
    duct::app::EngineContext engine{.sceneWorld = &harness.sceneWorld};

    auto decision = controller.RequestOperatingSystemShutdown(engine);

    // The unsaved doc has no path: no silent save is possible, so the shutdown discards the
    // changes instead of blocking on a Save-As dialog the OS will not wait for.
    EXPECT_EQ(decision, duct::app::CloseDecision::Proceed);
    EXPECT_FALSE(controller.PendingClose().has_value());
    EXPECT_TRUE(harness.documents.GetActiveDocument()->IsDirty());
}

TEST(EditorDocumentController, OperatingSystemShutdownSaveFailureStillProceeds) {
    auto temp = duct::tests::TempDir::Create("editor_doc_controller_os_shutdown_fail").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto path = contentRoot / "Scenes" / "Main.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Scenes/Main.ductscene"),
        harness.sceneWorld, harness.serializer, harness.commandStack, contentRoot, 0, true,
        temp.Subpath("Project"));
    ASSERT_TRUE(doc.IsOk());
    auto handle = harness.documents.Register(std::move(doc).Unwrap());
    ASSERT_TRUE(handle.IsOk());
    harness.documents.SetActiveDocument(handle.Unwrap());
    harness.binding.requiresInitialSave = true;
    auto writer = duct::asset_database::WriteSession::Begin(temp.Subpath("Project"));
    ASSERT_TRUE(writer.IsOk());

    duct::editor::DocumentController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::DocumentControllerDesc{
                        .documents = &harness.documents,
                        .editContext = &harness.editContext,
                        .serializer = &harness.serializer,
                        .binding = &harness.binding,
                        .projectSession = &harness.projectSession,
                        .sceneEdit = &*harness.sceneEdit,
                        .resources = &harness.resources,
                        .assets = &harness.assets,
                    })
                    .IsOk());
    duct::app::EngineContext engine{.sceneWorld = &harness.sceneWorld};

    auto decision = controller.RequestOperatingSystemShutdown(engine);

    // A failed silent save must not block shutdown; the process exits and loses the edits.
    EXPECT_EQ(decision, duct::app::CloseDecision::Proceed);
    EXPECT_FALSE(controller.PendingClose().has_value());
    EXPECT_TRUE(harness.documents.GetActiveDocument()->IsDirty());
    EXPECT_FALSE(std::filesystem::exists(path));
}

TEST(EditorSceneDocumentController, RepeatedSceneReplacementKeepsOneDocumentAndReleasesEntities) {
    auto temp = duct::tests::TempDir::Create("editor_scene_replacement_lifetime").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto populatedPath = contentRoot / "Scenes" / "Populated.ductscene";
    const auto emptyPath = contentRoot / "Scenes" / "Empty.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto handle = harness.RegisterProjectScene(emptyPath, "Scenes/Empty.ductscene");
    ASSERT_TRUE(handle.IsValid());
    ASSERT_TRUE(SaveFixtureSceneFile(harness.serializer, populatedPath, 1000).IsOk());
    ASSERT_TRUE(SaveFixtureSceneFile(harness.serializer, emptyPath, 0).IsOk());
    auto controller = harness.Controller();

#if defined(DUCT_PLATFORM_WINDOWS) && defined(_DEBUG)
    std::array<std::size_t, 6> liveBytes{};
    std::array<std::size_t, 6> liveBlocks{};
#endif
    for (int cycle = 0; cycle < 56; ++cycle) {
        {
            auto opened = controller.OpenScene(populatedPath);
            ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
            ASSERT_EQ(harness.world.GetEntityCount(), 1000U);
            ASSERT_EQ(harness.documents.DocumentCount(), 1U);
        }
        {
            auto opened = controller.OpenScene(emptyPath);
            ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
        }
        ASSERT_EQ(harness.world.GetEntityCount(), 0U);
        ASSERT_EQ(harness.documents.DocumentCount(), 1U);
        ASSERT_EQ(harness.documents.GetActiveDocument()->Id().projectRelativeSourcePath,
                  "Scenes/Empty.ductscene");
#if defined(DUCT_PLATFORM_WINDOWS) && defined(_DEBUG)
        if (cycle >= 5 && (cycle - 5) % 10 == 0) {
            _CrtMemState state{};
            _CrtMemCheckpoint(&state);
            const auto index = static_cast<std::size_t>((cycle - 5) / 10);
            liveBytes[index] = state.lSizes[_NORMAL_BLOCK];
            liveBlocks[index] = state.lCounts[_NORMAL_BLOCK];
        }
#endif
    }
#if defined(DUCT_PLATFORM_WINDOWS) && defined(_DEBUG)
    // Diagnostic snapshots are taken at the same empty-scene boundary after warmup.
    // Process-wide allocator measurements are evidence, not a universal leak assertion.
    for (std::size_t index = 0; index < liveBytes.size(); ++index) {
        RecordProperty("live_bytes_after_" + std::to_string(index * 10),
                       std::to_string(liveBytes[index]));
        RecordProperty("live_blocks_after_" + std::to_string(index * 10),
                       std::to_string(liveBlocks[index]));
    }
#endif
}

TEST(EditorDocumentController, AcquireSceneResourcesLoadsMeshMaterialAndTextures) {
    duct::editor::test_support::BoxResourceHarness box;
    ASSERT_TRUE(box.Initialize().IsOk());
    ControllerHarness harness;
    const SceneResourceIds ids;
    ASSERT_TRUE(RegisterSceneResources(box, ids, true));
    ASSERT_TRUE(AddMeshRenderer(harness.sceneWorld, harness.world, ids.meshId, ids.materialId));
    const auto before = box.resources.GetHeldRefCountTotal();
    auto controller = InitializeResourceController(harness, box);

    controller.AcquireSceneResources(harness.sceneWorld);

    duct::resource::Ref<duct::resource::MeshResource> meshRef;
    meshRef.assetId = ids.meshId;
    duct::resource::Ref<duct::resource::MaterialResource> loadedMaterial;
    loadedMaterial.assetId = ids.materialId;
    duct::resource::Ref<duct::resource::TextureResource> textureRef;
    textureRef.assetId = ids.textureId;
    EXPECT_TRUE(
        duct::scene_renderer::FindLoadedResourceRef(meshRef, box.assets, box.resources).IsOk());
    EXPECT_TRUE(
        duct::scene_renderer::FindLoadedResourceRef(loadedMaterial, box.assets, box.resources)
            .IsOk());
    EXPECT_TRUE(
        duct::scene_renderer::FindLoadedResourceRef(textureRef, box.assets, box.resources).IsOk());
    EXPECT_EQ(box.resources.GetHeldRefCountTotal(), before + 3);
}

TEST(EditorDocumentController, AcquireSceneResourcesKeepsEnvironmentUntilSceneReplacement) {
    using namespace duct;
    editor::test_support::BoxResourceHarness box;
    ASSERT_TRUE(box.Initialize().IsOk());
    ControllerHarness harness;
    const auto entity = harness.sceneWorld.CreateEntity().Unwrap();
    auto& environment =
        harness.world.AddComponent<scene::EnvironmentComponent>(entity).Unwrap().get();
    environment.environment.assetId = scene_renderer::kDefaultEnvironmentAssetId;
    ASSERT_TRUE(
        box.resources
            .FindLoaded<resource::EnvironmentResource>(scene_renderer::kDefaultEnvironmentVfsPath)
            .IsErr());
    const auto before = box.resources.GetHeldRefCountTotal();
    auto controller = InitializeResourceController(harness, box);

    controller.AcquireSceneResources(harness.sceneWorld);
    auto loaded =
        scene_renderer::FindLoadedResourceRef(environment.environment, box.assets, box.resources);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    const auto handle = loaded.Unwrap();
    EXPECT_EQ(box.resources.GetHeldRefCountTotal(), before + 1);
    controller.AcquireSceneResources(harness.sceneWorld);
    EXPECT_TRUE(box.resources.IsValid(handle));
    EXPECT_EQ(box.resources.GetHeldRefCountTotal(), before + 1);

    ecs::World emptyWorld;
    scene::World emptyScene(emptyWorld);
    controller.AcquireSceneResources(emptyScene);
    EXPECT_FALSE(box.resources.IsValid(handle));
    EXPECT_EQ(box.resources.GetHeldRefCountTotal(), before);
}

TEST(EditorDocumentController, AcquireSceneResourcesSkipsMissingAssetWithoutFailing) {
    duct::editor::test_support::BoxResourceHarness box;
    ASSERT_TRUE(box.Initialize().IsOk());
    ControllerHarness harness;
    const SceneResourceIds ids;
    ASSERT_TRUE(RegisterSceneResources(box, ids, true));
    ASSERT_TRUE(AddMeshRenderer(harness.sceneWorld, harness.world, ids.meshId, ids.materialId));
    ASSERT_TRUE(AddMeshRenderer(harness.sceneWorld, harness.world,
                                duct::core::AssetId{0x9999000000000009ULL, 9}, {}));
    auto controller = InitializeResourceController(harness, box);

    controller.AcquireSceneResources(harness.sceneWorld);
    duct::resource::Ref<duct::resource::MeshResource> meshRef;
    meshRef.assetId = ids.meshId;
    EXPECT_TRUE(
        duct::scene_renderer::FindLoadedResourceRef(meshRef, box.assets, box.resources).IsOk());
    duct::resource::Ref<duct::resource::TextureResource> textureRef;
    textureRef.assetId = ids.textureId;
    EXPECT_TRUE(
        duct::scene_renderer::FindLoadedResourceRef(textureRef, box.assets, box.resources).IsOk());
}

TEST(EditorDocumentController, ReplacingSceneReleasesOnlyPreviousSceneResources) {
    duct::editor::test_support::BoxResourceHarness box;
    ASSERT_TRUE(box.Initialize().IsOk());
    ControllerHarness harness;
    const SceneResourceIds ids;
    ASSERT_TRUE(RegisterSceneResources(box, ids, false));
    auto boxLoaded = duct::resource::LoadResourceNow<duct::resource::MeshResource>(
        box.resources, box.assets,
        duct::resource::LoadRequest::For<duct::resource::MeshResource>(
            duct::scene_renderer::kEditorBoxMeshAssetId));
    ASSERT_TRUE(boxLoaded.IsOk()) << boxLoaded.GetError().Message();
    const auto boxHandle = boxLoaded.Unwrap();
    ASSERT_TRUE(AddMeshRenderer(harness.sceneWorld, harness.world, ids.meshId, {}));
    const auto before = box.resources.GetHeldRefCountTotal();
    auto controller = InitializeResourceController(harness, box);
    controller.AcquireSceneResources(harness.sceneWorld);

    duct::ecs::World emptyWorld;
    duct::scene::World emptyScene{emptyWorld};
    controller.AcquireSceneResources(emptyScene);
    EXPECT_EQ(box.resources.GetHeldRefCountTotal(), before);
    EXPECT_TRUE(box.resources.IsValid(boxHandle));
}

TEST(EditorDocumentController, SharedResourceSurvivesSceneReplacement) {
    duct::editor::test_support::BoxResourceHarness box;
    ASSERT_TRUE(box.Initialize().IsOk());
    ControllerHarness harness;
    const SceneResourceIds ids;
    ASSERT_TRUE(RegisterSceneResources(box, ids, false));
    ASSERT_TRUE(AddMeshRenderer(harness.sceneWorld, harness.world, ids.meshId, {}));
    auto controller = InitializeResourceController(harness, box);
    controller.AcquireSceneResources(harness.sceneWorld);
    duct::resource::Ref<duct::resource::MeshResource> meshRef;
    meshRef.assetId = ids.meshId;
    auto loaded = duct::scene_renderer::FindLoadedResourceRef(meshRef, box.assets, box.resources);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    const auto meshHandle = loaded.Unwrap();
    EXPECT_TRUE(box.resources.IsValid(meshHandle));

    duct::ecs::World otherWorld;
    duct::scene::World otherScene{otherWorld};
    ASSERT_TRUE(AddMeshRenderer(otherScene, otherWorld, ids.meshId, {}));
    controller.AcquireSceneResources(otherScene);
    EXPECT_TRUE(box.resources.IsValid(meshHandle));
}

TEST(EditorSceneDocumentController, Schema1IrradianceUpgradesOnlyInMemoryUntilSaveAs) {
    struct Case {
        const char* file;
        int volumes;
    };
    for (const auto& c : {Case{"scalar-schema1.ductscene", 1}, Case{"axis-schema1.ductscene", 2}}) {
        SCOPED_TRACE(c.file);
        const auto fixture = std::filesystem::path(DUCT_IRRADIANCE_SCENE_FIXTURE_DIR) / c.file;
        auto original = duct::editor::ReadBinaryFile(fixture);
        ASSERT_TRUE(original.IsOk()) << duct::FormatError(original.GetError());
        duct::core::TypeRegistry runtimeTypes;
        duct::scene::Serializer runtimeSerializer(runtimeTypes);
        duct::ecs::World runtimeWorld;
        duct::scene::World runtimeScene(runtimeWorld);
        auto runtime = runtimeSerializer.Load(runtimeScene, original.Unwrap());
        ASSERT_TRUE(runtime.IsOk()) << duct::FormatError(runtime.GetError());
        EXPECT_EQ(runtime.Unwrap().migratedIrradianceVolumes, 0);
        EXPECT_TRUE(runtime.Unwrap().HasUnknownComponents());
        EXPECT_FALSE(runtimeWorld.HasEntitiesWith<const duct::scene::IrradianceVolume>());
        auto references = duct::editor::InspectSceneAssetReferences(original.Unwrap());
        ASSERT_TRUE(references.IsOk()) << duct::FormatError(references.GetError());
        auto temp = duct::tests::TempDir::Create("irradiance_scene_migration").Unwrap();
        const auto project = temp.Subpath("Project");
        const auto content = project / "Content";
        const auto source = content / "Scenes/Source.ductscene";
        const auto target = content / "Scenes/Saved.ductscene";
        ASSERT_TRUE(duct::editor::WriteBinaryFileAtomic(source, original.Unwrap()).IsOk());
        ControllerHarness harness;
        harness.SetProject(project, content);
        harness.projectSession.project->defaultScene = "Scenes/Source.ductscene";
        duct::io::VFS startupVfs;
        ASSERT_TRUE(startupVfs.Mount({"/project", content}).IsOk());
        duct::ecs::World startupWorld;
        duct::scene::World startupScene(startupWorld);
        duct::app::EngineContext engine;
        engine.project = &*harness.projectSession.project;
        engine.vfs = &startupVfs;
        engine.sceneWorld = &startupScene;
        duct::editor::SceneBinding binding;
        auto startup = duct::editor::OpenProjectDefaultScene(engine, harness.serializer, binding);
        ASSERT_TRUE(startup.IsOk()) << duct::FormatError(startup.GetError());
        EXPECT_EQ(startup.Unwrap().migratedIrradianceVolumes, c.volumes);
        EXPECT_FALSE(startup.Unwrap().HasUnknownComponents());
        (void)harness.RegisterUnsaved(false);
        auto controller = harness.Controller();
        auto opened = controller.OpenScene(source);
        ASSERT_TRUE(opened.IsOk()) << duct::FormatError(opened.GetError());
        EXPECT_FALSE(opened.Unwrap().report.HasUnknownComponents());
        EXPECT_EQ(opened.Unwrap().report.migratedIrradianceVolumes, c.volumes);
        EXPECT_TRUE(harness.documents.GetActiveDocument()->IsDirty());
        int count = 0;
        harness.world.ForEachEntityWith<const duct::scene::IrradianceVolume>(
            [&](auto, const auto& volume) {
                ++count;
                EXPECT_FALSE(volume.irradiance.IsNull());
                EXPECT_NE(std::find(references.Unwrap().begin(), references.Unwrap().end(),
                                    volume.irradiance.assetId),
                          references.Unwrap().end());
                EXPECT_TRUE(volume.irradiance.GetCachedHandle().IsNull());
                EXPECT_FLOAT_EQ(volume.spacingScale.x, 1);
                if (c.volumes == 1) {
                    EXPECT_FLOAT_EQ(volume.spacing, 2.007999897003174F);
                    EXPECT_EQ(
                        volume.irradiance.assetId,
                        duct::core::ParseAssetId("e3d15dd3-e875-4226-bd79-241c7967964d").Unwrap());
                    EXPECT_FLOAT_EQ(volume.spacingScale.y, 1);
                    EXPECT_FLOAT_EQ(volume.spacingScale.z, 1);
                } else if (volume.spacing == .5F) {
                    EXPECT_FLOAT_EQ(volume.spacingScale.y, 1);
                    EXPECT_FLOAT_EQ(volume.spacingScale.z, .5F);
                    EXPECT_EQ(
                        volume.irradiance.assetId,
                        (duct::core::AssetId{9874216497438869670ULL, 13269365098359156688ULL}));
                } else {
                    EXPECT_FLOAT_EQ(volume.spacing, 2);
                    EXPECT_FLOAT_EQ(volume.spacingScale.y, 1);
                    EXPECT_FLOAT_EQ(volume.spacingScale.z, 1);
                }
            });
        EXPECT_EQ(count, c.volumes);
        auto saved = controller.SaveActiveSceneAs(target);
        ASSERT_TRUE(saved.IsOk()) << duct::FormatError(saved.GetError());
        EXPECT_EQ(saved.Unwrap(), duct::editor::SaveSceneDocumentStatus::Saved);
        EXPECT_EQ(duct::editor::ReadBinaryFile(source).Unwrap(), original.Unwrap());
        EXPECT_EQ(duct::editor::ReadBinaryFile(fixture).Unwrap(), original.Unwrap());
        auto expected = harness.serializer.Save(harness.sceneWorld).Unwrap();
        auto savedBytes = duct::editor::ReadBinaryFile(target).Unwrap();
        EXPECT_EQ(savedBytes, expected);
        duct::ecs::World reloadedWorld;
        duct::scene::World reloaded(reloadedWorld);
        auto loaded = harness.serializer.Load(reloaded, savedBytes);
        ASSERT_TRUE(loaded.IsOk()) << duct::FormatError(loaded.GetError());
        EXPECT_FALSE(loaded.Unwrap().HasUnknownComponents());
        harness.world
            .ForEachEntityWith<const duct::scene::SceneId, const duct::scene::IrradianceVolume>(
                [&](auto, const auto& id, const auto& before) {
                    auto entity = reloaded.FindBySceneId(id.value);
                    ASSERT_TRUE(entity);
                    const auto* after =
                        reloadedWorld.TryGetComponent<duct::scene::IrradianceVolume>(*entity);
                    ASSERT_NE(after, nullptr);
                    EXPECT_EQ(after->irradiance.assetId, before.irradiance.assetId);
                    EXPECT_FLOAT_EQ(after->spacing, before.spacing);
                    EXPECT_FLOAT_EQ(after->spacingScale.x, before.spacingScale.x);
                    EXPECT_FLOAT_EQ(after->spacingScale.y, before.spacingScale.y);
                    EXPECT_FLOAT_EQ(after->spacingScale.z, before.spacingScale.z);
                });
    }
}
