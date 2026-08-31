#include "editor-app/app/bootstrap/editor_project_paths.h"
#include "editor-app/app/render/editor_render_path.h"
#include "editor-app/app/workbench/document/editor_scene_binding.h"

#include "engine/application/engine_context.h"
#include "engine/camera/camera_component.h"
#include "engine/core/config/project_config.h"
#include "engine/core/hash/crc32.h"
#include "engine/core/io/vfs.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/light.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "tests/shared/temp_dir.h"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <span>
#include <type_traits>
#include <vector>

static_assert(
    std::is_base_of_v<duct::app::IRenderFramePhysicalizationPath, duct::editor::EditorRenderPath>);

namespace {

void WriteText(const std::filesystem::path& path, const char* content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::out | std::ios::trunc);
    stream << content;
}

void WriteBinaryFile(const std::filesystem::path& path, std::span<const std::byte> bytes) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
}

auto MakeProject(duct::tests::TempDir& temp) -> duct::config::Project {
    std::filesystem::create_directories(temp.Subpath("content/scenes"));
    WriteText(temp.Subpath("engine.toml"), "[rendering]\nmode = \"clear\"\n");
    const auto projectPath = temp.Subpath("sample.ductproj");
    WriteText(projectPath, "[project]\n"
                           "version = 1\n"
                           "id = \"be65dbd4-049a-4af6-8229-f344f0739e27\"\n"
                           "name = \"Sample\"\n"
                           "content_root = \"content\"\n"
                           "default_scene = \"scenes/editor_default.scene\"\n");
    return duct::config::LoadProject(projectPath).Unwrap();
}

auto MountProjectVfs(const duct::config::Project& project) -> duct::io::VFS {
    duct::io::VFS vfs;
    duct::io::MountDesc mount;
    mount.virtualRoot = "/project";
    mount.physicalRoot = project.contentRoot;
    EXPECT_TRUE(vfs.Mount(mount).IsOk());
    return vfs;
}

auto MakeOneEntitySceneBytes() -> std::vector<std::byte> {
    duct::core::TypeRegistry typeRegistry;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::SceneSerializer serializer(typeRegistry);

    auto entity = sceneWorld.CreateEntity().Unwrap();
    EXPECT_TRUE(sceneWorld.SetName(entity, "SavedRoot").IsOk());

    auto bytes = serializer.Save(sceneWorld);
    EXPECT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    return bytes.Unwrap();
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

// One-entity v6 scene with an appended unknown component record.
auto MakeOneEntitySceneBytesWithUnknownRecord() -> std::vector<std::byte> {
    duct::core::TypeRegistry typeRegistry;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::SceneSerializer serializer(typeRegistry);
    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto entityId = sceneWorld.GetSceneId(entity).value();

    auto saved = serializer.Save(sceneWorld);
    EXPECT_TRUE(saved.IsOk()) << saved.GetError().Message();
    auto data = saved.Unwrap();

    const std::size_t recordCountPos = 12 + 16 + 4 + 1; // header + id + size + flags byte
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

    const std::vector<std::byte> payload{std::byte{0x42}, std::byte{0x43}};
    AppendSceneEntityIdLe(result, entityId);
    AppendU64Le(result, 0xDEADBEEFU);
    AppendU32Le(result, 3U);
    AppendU32Le(result, static_cast<std::uint32_t>(payload.size()));
    AppendU32Le(result, duct::core::Crc32(std::span<const std::byte>{payload}));
    result.insert(result.end(), payload.begin(), payload.end());
    return result;
}

auto CountDirectionalLights(duct::ecs::World& world) -> std::size_t {
    std::size_t count = 0;
    world.ForEachEntityWith<const duct::scene::DirectionalLight>(
        [&count](duct::ecs::EntityHandle, const duct::scene::DirectionalLight&) { ++count; });
    return count;
}

auto CountEditorCameraEntities(duct::ecs::World& world) -> std::size_t {
    std::size_t count = 0;
    world.ForEachEntityWith<const duct::camera::CameraComponent>(
        [&count](duct::ecs::EntityHandle, const duct::camera::CameraComponent&) { ++count; });
    return count;
}

} // namespace

TEST(EditorSceneBinding, OpensExistingDefaultSceneWithoutEditorCameraEntity) {
    auto temp = duct::tests::TempDir::Create("editor_scene_binding_existing").Unwrap();
    auto project = MakeProject(temp);
    auto vfs = MountProjectVfs(project);
    auto existingBytes = MakeOneEntitySceneBytes();
    WriteBinaryFile(temp.Subpath("content/scenes/editor_default.scene"), existingBytes);

    duct::core::TypeRegistry typeRegistry;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::SceneSerializer serializer(typeRegistry);
    duct::editor::EditorSceneBinding binding;
    duct::app::EngineContext engine;
    engine.project = &project;
    engine.vfs = &vfs;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;

    auto result = duct::editor::OpenProjectDefaultScene(engine, serializer, binding);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(result.Unwrap().HasUnknownComponents());

    EXPECT_EQ(world.GetEntityCount(), 1u);
    EXPECT_EQ(sceneWorld.GetSceneEntityCount(), 1u);
    EXPECT_TRUE(binding.loadedFromDisk);
    EXPECT_FALSE(binding.requiresInitialSave);
    EXPECT_EQ(CountEditorCameraEntities(world), 0u);
}

TEST(EditorSceneBinding, OpensDefaultSceneWithUnknownComponentsAndReportsThem) {
    auto temp = duct::tests::TempDir::Create("editor_scene_binding_unknown").Unwrap();
    auto project = MakeProject(temp);
    auto vfs = MountProjectVfs(project);
    WriteBinaryFile(temp.Subpath("content/scenes/editor_default.scene"),
                    MakeOneEntitySceneBytesWithUnknownRecord());

    duct::core::TypeRegistry typeRegistry;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::SceneSerializer serializer(typeRegistry);
    duct::editor::EditorSceneBinding binding;
    duct::app::EngineContext engine;
    engine.project = &project;
    engine.vfs = &vfs;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;

    auto result = duct::editor::OpenProjectDefaultScene(engine, serializer, binding);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& report = result.Unwrap();
    ASSERT_TRUE(report.HasUnknownComponents());
    ASSERT_EQ(report.unknownComponents.size(), 1u);
    EXPECT_EQ(report.unknownComponents[0].typeHash, 0xDEADBEEFU);
    EXPECT_EQ(report.unknownComponents[0].schemaVersion, 3u);
    EXPECT_EQ(report.unknownComponents[0].count, 1u);

    EXPECT_TRUE(binding.loadedFromDisk);
    EXPECT_FALSE(binding.requiresInitialSave);
    // The scene still loads with its entity; unknowns ride in the store.
    EXPECT_EQ(world.GetEntityCount(), 1u);
    EXPECT_EQ(CountEditorCameraEntities(world), 0u);
}

TEST(EditorSceneBinding, MissingDefaultSceneCreatesEmptyInitialSaveDocument) {
    auto temp = duct::tests::TempDir::Create("editor_scene_binding_missing").Unwrap();
    auto project = MakeProject(temp);
    auto vfs = MountProjectVfs(project);

    duct::core::TypeRegistry typeRegistry;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::SceneSerializer serializer(typeRegistry);
    duct::editor::EditorSceneBinding binding;
    duct::app::EngineContext engine;
    engine.project = &project;
    engine.vfs = &vfs;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;

    auto result = duct::editor::OpenProjectDefaultScene(engine, serializer, binding);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();

    EXPECT_EQ(world.GetEntityCount(), 0u);
    EXPECT_EQ(sceneWorld.GetSceneEntityCount(), 0u);
    EXPECT_TRUE(sceneWorld.FindByName("Root").empty());
    EXPECT_EQ(CountDirectionalLights(world), 0u);
    EXPECT_FALSE(binding.loadedFromDisk);
    EXPECT_TRUE(binding.requiresInitialSave);
    EXPECT_TRUE(duct::editor::CanSaveEditorScene(engine, binding));

    auto savePath = duct::editor::ResolveEditorDefaultSceneSavePath(engine);
    ASSERT_TRUE(savePath.IsOk()) << savePath.GetError().Message();
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    WriteBinaryFile(savePath.Unwrap(), bytes.Unwrap());
    ASSERT_TRUE(std::filesystem::exists(savePath.Unwrap()));

    duct::ecs::World reloadedWorld;
    duct::scene::SceneWorld reloadedSceneWorld(reloadedWorld);
    auto reloadResult = serializer.Load(reloadedSceneWorld, bytes.Unwrap());
    ASSERT_TRUE(reloadResult.IsOk()) << reloadResult.GetError().Message();
    EXPECT_EQ(reloadedWorld.GetEntityCount(), 0u);
    EXPECT_EQ(CountEditorCameraEntities(reloadedWorld), 0u);
}

TEST(EditorSceneBinding, ExistingDefaultSceneLoadFailureDoesNotCreateReplacementScene) {
    auto temp = duct::tests::TempDir::Create("editor_scene_binding_bad_scene").Unwrap();
    auto project = MakeProject(temp);
    auto vfs = MountProjectVfs(project);
    WriteText(temp.Subpath("content/scenes/editor_default.scene"), "not a scene");

    duct::core::TypeRegistry typeRegistry;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::SceneSerializer serializer(typeRegistry);
    duct::editor::EditorSceneBinding binding;
    duct::app::EngineContext engine;
    engine.project = &project;
    engine.vfs = &vfs;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;

    auto result = duct::editor::OpenProjectDefaultScene(engine, serializer, binding);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(world.GetEntityCount(), 0u);
    EXPECT_FALSE(binding.requiresInitialSave);
}

TEST(EditorSceneBinding, NoProjectStartupKeepsTrueEmptySceneAndDisablesSave) {
    duct::core::TypeRegistry typeRegistry;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::SceneSerializer serializer(typeRegistry);
    duct::editor::EditorSceneBinding binding;
    duct::app::EngineContext engine;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;

    auto startupResult = duct::editor::OpenEditorStartupScene(engine, serializer, binding);
    ASSERT_TRUE(startupResult.IsOk()) << startupResult.GetError().Message();

    EXPECT_EQ(world.GetEntityCount(), 0u);
    EXPECT_EQ(sceneWorld.GetSceneEntityCount(), 0u);
    EXPECT_FALSE(binding.loadedFromDisk);
    EXPECT_FALSE(binding.requiresInitialSave);
    EXPECT_TRUE(binding.scenePath.empty());
    EXPECT_FALSE(duct::editor::CanSaveEditorScene(engine, binding));

    auto projectOnlyResult = duct::editor::OpenProjectDefaultScene(engine, serializer, binding);
    ASSERT_TRUE(projectOnlyResult.IsErr());
    EXPECT_EQ(projectOnlyResult.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(world.GetEntityCount(), 0u);
}
