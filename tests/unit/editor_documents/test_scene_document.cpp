// Tests for SceneDocument v0: dirty/save state, Document boundary enforcement.

#include "engine/ui/editor_documents/scene_document.h"

#include "engine/core/error/error_code.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/scene_unknown_component_store.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document_id.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_document_types.h"

// SceneSerializer requires a TypeRegistry; we borrow from EditorReflectionContext.
#include "engine/ui/editor_framework/editor_reflection_context.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

namespace {

using namespace duct::editor_documents;
using namespace duct::editor_framework;

// Fixture that owns World + SceneWorld + SceneSerializer + EditorCommandStack.
class SceneDocumentTest : public ::testing::Test {
protected:
    void SetUp() override {
        world_ = std::make_unique<duct::ecs::World>();
        sceneWorld_ = std::make_unique<duct::scene::SceneWorld>(*world_);
        auto reflResult = EditorReflectionContext::Create();
        ASSERT_TRUE(reflResult.IsOk()) << reflResult.GetError().Message();
        reflection_ = std::make_unique<EditorReflectionContext>(std::move(reflResult).Unwrap());
        serializer_ =
            std::make_unique<duct::scene::SceneSerializer>(reflection_->Types());
    }

    duct::ecs::World& World() { return *world_; }
    duct::scene::SceneWorld& SceneWorld() { return *sceneWorld_; }
    const duct::scene::SceneSerializer& Serializer() { return *serializer_; }
    EditorCommandStack& CommandStack() { return commandStack_; }

private:
    std::unique_ptr<duct::ecs::World> world_;
    std::unique_ptr<duct::scene::SceneWorld> sceneWorld_;
    std::unique_ptr<EditorReflectionContext> reflection_;
    std::unique_ptr<duct::scene::SceneSerializer> serializer_;
    EditorCommandStack commandStack_{};
};

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------

TEST_F(SceneDocumentTest, CreateWithValidPathSucceeds) {
    auto result = SceneDocument::Create("Scenes/Main.ductscene", {}, SceneWorld(), Serializer(),
                                        CommandStack());
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_NE(result.Unwrap(), nullptr);
}

TEST_F(SceneDocumentTest, CreateWithAbsolutePathFails) {
    auto result = SceneDocument::Create("/absolute/path/Main.ductscene", {}, SceneWorld(),
                                        Serializer(), CommandStack());
    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST_F(SceneDocumentTest, CreateWithDotDotPathFails) {
    auto result = SceneDocument::Create("../BadPath/Main.ductscene", {}, SceneWorld(), Serializer(),
                                        CommandStack());
    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

// ---------------------------------------------------------------------------
// Identity
// ---------------------------------------------------------------------------

TEST_F(SceneDocumentTest, IdIsPathFormB) {
    auto doc = SceneDocument::Create("Scenes/Main.ductscene", {}, SceneWorld(), Serializer(),
                                     CommandStack())
                   .Unwrap();
    const auto& id = doc->Id();
    EXPECT_EQ(id.type, EditorDocumentType::Scene);
    EXPECT_TRUE(id.asset.IsNull());
    EXPECT_EQ(id.projectRelativeSourcePath, "Scenes/Main.ductscene");
    EXPECT_EQ(id.transientHandle, 0ULL);
    EXPECT_TRUE(id.IsPersistent());
}

TEST_F(SceneDocumentTest, DisplayNameIsFilename) {
    auto doc = SceneDocument::Create("Scenes/Main.ductscene", {}, SceneWorld(), Serializer(),
                                     CommandStack())
                   .Unwrap();
    EXPECT_EQ(doc->DisplayName(), "Main.ductscene");
}

TEST_F(SceneDocumentTest, DisplayNameForFlatPath) {
    auto doc = SceneDocument::Create("Main.ductscene", {}, SceneWorld(), Serializer(),
                                     CommandStack())
                   .Unwrap();
    EXPECT_EQ(doc->DisplayName(), "Main.ductscene");
}

// ---------------------------------------------------------------------------
// Dirty state
// ---------------------------------------------------------------------------

TEST_F(SceneDocumentTest, RequiresInitialSaveIsDirty) {
    auto doc = SceneDocument::Create("Scenes/Main.ductscene", {}, SceneWorld(), Serializer(),
                                     CommandStack(), /*requiresInitialSave=*/true)
                   .Unwrap();
    EXPECT_TRUE(doc->IsDirty());
}

TEST_F(SceneDocumentTest, FreshDocumentWithNoRequireSaveIsNotDirty) {
    auto doc = SceneDocument::Create("Scenes/Main.ductscene", {}, SceneWorld(), Serializer(),
                                     CommandStack(), /*requiresInitialSave=*/false)
                   .Unwrap();
    EXPECT_FALSE(doc->IsDirty());
}

// ---------------------------------------------------------------------------
// Save without a path fails explicitly (no silent fallback)
// ---------------------------------------------------------------------------

TEST_F(SceneDocumentTest, SaveWithNoPathFails) {
    // Provide empty absoluteSavePath — save must fail explicitly.
    auto doc = SceneDocument::Create("Scenes/Main.ductscene", {}, SceneWorld(), Serializer(),
                                     CommandStack())
                   .Unwrap();
    auto result = doc->Save();
    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST_F(SceneDocumentTest, SaveWithPathSucceedsAndClearsDirty) {
    // Use a temp directory that definitely exists.
    const auto tmpDir = std::filesystem::temp_directory_path();
    const auto savePath = tmpDir / "duct_test_scene_document.ductscene";

    auto doc =
        SceneDocument::Create("Scenes/Main.ductscene", savePath, SceneWorld(), Serializer(),
                              CommandStack(), /*requiresInitialSave=*/true)
            .Unwrap();
    EXPECT_TRUE(doc->IsDirty());

    auto result = doc->Save();
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(doc->IsDirty());
    EXPECT_TRUE(std::filesystem::exists(savePath));

    // Cleanup
    std::filesystem::remove(savePath);
}

TEST_F(SceneDocumentTest, SaveWritesUnknownComponentsBack) {
    auto entity = SceneWorld().CreateEntity().Unwrap();
    const auto id = SceneWorld().GetSceneId(entity);
    ASSERT_TRUE(id.has_value());

    auto storeResult = World().GetSingleton<duct::scene::SceneUnknownComponentStore>();
    ASSERT_TRUE(storeResult.IsOk());
    const std::vector<std::byte> payload{std::byte{0x01}, std::byte{0x02}, std::byte{0xFF}};
    storeResult.Unwrap().get().byEntity[id.value()].push_back(duct::scene::UnknownComponentRecord{
        .typeHash = 0xDEADBEEFU,
        .schemaVersion = 3U,
        .payload = payload,
    });

    const auto tmpDir = std::filesystem::temp_directory_path();
    const auto savePath = tmpDir / "duct_test_scene_document_unknown.ductscene";
    auto doc = SceneDocument::Create("Scenes/Main.ductscene", savePath, SceneWorld(), Serializer(),
                                     CommandStack(), /*requiresInitialSave=*/true)
                   .Unwrap();
    ASSERT_TRUE(doc->Save().IsOk()) << "SceneDocument must write the unknown store via Save";

    std::ifstream file(savePath, std::ios::binary | std::ios::ate);
    ASSERT_TRUE(file.is_open());
    const auto size = file.tellg();
    ASSERT_GT(size, std::streampos{0});
    file.seekg(0, std::ios::beg);
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    file.read(reinterpret_cast<char*>(bytes.data()), size);
    ASSERT_TRUE(file.good());
    file.close();
    std::filesystem::remove(savePath);

    duct::ecs::World loadedWorld;
    duct::scene::SceneWorld loadedScene(loadedWorld);
    auto loaded = Serializer().Load(loadedScene, bytes);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    ASSERT_TRUE(loaded.Unwrap().HasUnknownComponents());
    auto records = loadedScene.GetUnknownComponents(id.value());
    ASSERT_EQ(records.size(), 1u);
    EXPECT_EQ(records[0].typeHash, 0xDEADBEEFU);
    EXPECT_EQ(records[0].schemaVersion, 3u);
    EXPECT_EQ(records[0].payload, payload);
}

// ---------------------------------------------------------------------------
// Registry integration
// ---------------------------------------------------------------------------

TEST_F(SceneDocumentTest, CanRegisterInRegistry) {
    auto doc = SceneDocument::Create("Scenes/Main.ductscene", {}, SceneWorld(), Serializer(),
                                     CommandStack())
                   .Unwrap();
    const auto expectedId = doc->Id();

    EditorDocumentRegistry reg;
    auto handle = reg.Register(std::move(doc));
    ASSERT_TRUE(handle.IsOk()) << handle.GetError().Message();

    reg.SetActiveDocument(handle.Unwrap());
    EXPECT_NE(reg.GetActiveDocument(), nullptr);
    EXPECT_EQ(reg.GetActiveDocument()->Id(), expectedId);
}

TEST_F(SceneDocumentTest, DuplicateRegistrationFails) {
    auto path = "Scenes/Main.ductscene";
    auto doc1 = SceneDocument::Create(path, {}, SceneWorld(), Serializer(), CommandStack())
                    .Unwrap();
    auto doc2 = SceneDocument::Create(path, {}, SceneWorld(), Serializer(), CommandStack())
                    .Unwrap();

    EditorDocumentRegistry reg;
    ASSERT_TRUE(reg.Register(std::move(doc1)).IsOk());
    auto second = reg.Register(std::move(doc2));
    EXPECT_TRUE(second.IsErr());
    EXPECT_EQ(second.GetError().Code(), duct::ErrorCode::InvalidData);
}

} // namespace
