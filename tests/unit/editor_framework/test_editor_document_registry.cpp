// Tests for EditorDocumentId identity invariant (§3.0)
// and EditorDocumentRegistry register/find/active.

#include "engine/ui/editor_framework/editor_command_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_document_id.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_document_types.h"

#include "engine/core/error/error_code.h"
#include "engine/core/identity/asset_id.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string_view>
#include <vector>

namespace {

using namespace duct::editor_framework;

// ---------------------------------------------------------------------------
// Minimal mock IEditorDocument for registry tests
// ---------------------------------------------------------------------------

class MockDocument final : public IEditorDocument {
  public:
    explicit MockDocument(EditorDocumentId id, bool requiresSave = false)
        : id_(std::move(id)), dirty_(requiresSave) {}

    void SetId(EditorDocumentId id) { id_ = std::move(id); }

    auto Id() const noexcept -> EditorDocumentId override { return id_; }
    auto Type() const noexcept -> EditorDocumentType override { return id_.type; }
    auto DisplayName() const noexcept -> std::string_view override { return "Mock"; }
    auto SourcePath() const noexcept -> std::optional<std::filesystem::path> override {
        return std::nullopt;
    }
    auto Save() -> duct::Result<void> override {
        dirty_ = false;
        return duct::Result<void>::Ok();
    }
    auto IsDirty() const noexcept -> bool override { return dirty_; }
    auto CommandStack() noexcept -> EditorCommandStack& override { return stack_; }
    auto CommandContext() noexcept -> IEditorCommandContext& override { return ctx_; }

  private:
    class NullContext final : public IEditorCommandContext {
      public:
        auto DocumentType() const noexcept -> EditorDocumentType override {
            return EditorDocumentType::Scene;
        }
    };

    EditorDocumentId id_;
    bool dirty_ = false;
    EditorCommandStack stack_{};
    NullContext ctx_{};
};

// ---------------------------------------------------------------------------
// EditorDocumentId — identity invariant tests
// ---------------------------------------------------------------------------

TEST(EditorDocumentId, PersistentPathFormIsValid) {
    auto id =
        EditorDocumentId::FromRelativePath(EditorDocumentType::Scene, "Scenes/Main.ductscene");
    EXPECT_TRUE(id.IsPersistent());
    EXPECT_FALSE(id.IsTransient());
    EXPECT_TRUE(id.IsValid());
    EXPECT_TRUE(id.Validate().IsOk());
}

TEST(EditorDocumentId, PersistentAssetFormIsValid) {
    auto assetId = duct::core::GenerateAssetIdV4();
    auto id = EditorDocumentId::FromAsset(EditorDocumentType::Scene, assetId);
    EXPECT_TRUE(id.IsPersistent());
    EXPECT_FALSE(id.IsTransient());
    EXPECT_TRUE(id.IsValid());
    EXPECT_TRUE(id.Validate().IsOk());
}

TEST(EditorDocumentId, TransientFormIsValid) {
    auto id = EditorDocumentId::FromTransient(EditorDocumentType::Scene, 42ULL);
    EXPECT_FALSE(id.IsPersistent());
    EXPECT_TRUE(id.IsTransient());
    EXPECT_TRUE(id.IsValid());
    EXPECT_TRUE(id.Validate().IsOk());
}

TEST(EditorDocumentId, ExternalPathFormIsValid) {
    const auto path =
        std::filesystem::absolute("External/Main.ductscene").lexically_normal().string();
    auto id = EditorDocumentId::FromExternalPath(EditorDocumentType::Scene, path);
    EXPECT_TRUE(id.IsPersistent());
    EXPECT_FALSE(id.IsTransient());
    EXPECT_TRUE(id.IsValid());
    EXPECT_EQ(id.externalSourcePath, path);
    EXPECT_TRUE(id.Validate().IsOk());
}

TEST(EditorDocumentId, ExternalPathRequiresAbsolutePath) {
    auto id =
        EditorDocumentId::FromExternalPath(EditorDocumentType::Scene, "External/Main.ductscene");

    auto result = id.Validate();

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(EditorDocumentId, EmptyIdentityIsInvalid) {
    EditorDocumentId id;
    EXPECT_FALSE(id.IsPersistent());
    EXPECT_FALSE(id.IsTransient());
    EXPECT_FALSE(id.IsValid());

    auto result = id.Validate();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorDocumentId, ZeroTransientHandleIsRejected) {
    auto id = EditorDocumentId::FromTransient(EditorDocumentType::Scene, 0);
    EXPECT_FALSE(id.IsValid());

    auto result = id.Validate();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorDocumentId, AmbiguousIdentityIsRejected) {
    // asset AND path both set — must be rejected.
    EditorDocumentId ambiguous;
    ambiguous.type = EditorDocumentType::Scene;
    ambiguous.asset = duct::core::GenerateAssetIdV4();
    ambiguous.projectRelativeSourcePath = "Scenes/Main.ductscene";
    ambiguous.externalSourcePath = std::filesystem::absolute("External/Main.ductscene").string();

    auto result = ambiguous.Validate();
    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorDocumentId, AbsolutePathIsRejected) {
    auto result = EditorDocumentId::ValidateRelativePath("/absolute/path/Main.ductscene");
    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(EditorDocumentId, WindowsDriveAbsolutePathIsRejected) {
    auto result = EditorDocumentId::ValidateRelativePath("C:\\Scenes\\Main.ductscene");
    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(EditorDocumentId, DotDotSegmentIsRejected) {
    auto result = EditorDocumentId::ValidateRelativePath("Scenes/../Other/Main.ductscene");
    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(EditorDocumentId, LeadingDotDotIsRejected) {
    auto result = EditorDocumentId::ValidateRelativePath("../Main.ductscene");
    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(EditorDocumentId, TrailingDotDotIsRejected) {
    auto result = EditorDocumentId::ValidateRelativePath("Scenes/..");
    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(EditorDocumentId, ValidRelativePathAccepted) {
    EXPECT_TRUE(EditorDocumentId::ValidateRelativePath("Scenes/Main.ductscene").IsOk());
    EXPECT_TRUE(EditorDocumentId::ValidateRelativePath("Main.ductscene").IsOk());
    EXPECT_TRUE(EditorDocumentId::ValidateRelativePath("Levels/Sub/Scene.ductscene").IsOk());
}

TEST(EditorDocumentId, EqualityUsesAllFields) {
    auto id1 = EditorDocumentId::FromRelativePath(EditorDocumentType::Scene, "Scenes/A.ductscene");
    auto id2 = EditorDocumentId::FromRelativePath(EditorDocumentType::Scene, "Scenes/A.ductscene");
    auto id3 = EditorDocumentId::FromRelativePath(EditorDocumentType::Scene, "Scenes/B.ductscene");
    EXPECT_EQ(id1, id2);
    EXPECT_NE(id1, id3);
}

TEST(EditorDocumentId, DifferentTypesAreNotEqual) {
    auto id1 = EditorDocumentId::FromRelativePath(EditorDocumentType::Scene, "A.ductscene");
    auto id2 = EditorDocumentId::FromRelativePath(EditorDocumentType::Material, "A.ductscene");
    EXPECT_NE(id1, id2);
}

// ---------------------------------------------------------------------------
// EditorDocumentRegistry — register / find / active
// ---------------------------------------------------------------------------

TEST(EditorDocumentRegistry, RegisterAndFindByIdSucceeds) {
    EditorDocumentRegistry reg;
    auto id =
        EditorDocumentId::FromRelativePath(EditorDocumentType::Scene, "Scenes/Main.ductscene");
    auto result = reg.Register(std::make_unique<MockDocument>(id));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(result.Unwrap().IsValid());

    auto found = reg.Find(id);
    ASSERT_TRUE(found.IsOk()) << found.GetError().Message();
    EXPECT_EQ(found.Unwrap(), result.Unwrap());
}

TEST(EditorDocumentRegistry, RegisterAndFindByExternalPathSucceeds) {
    EditorDocumentRegistry reg;
    const auto path =
        std::filesystem::absolute("External/Main.ductscene").lexically_normal().string();
    auto id = EditorDocumentId::FromExternalPath(EditorDocumentType::Scene, path);
    auto result = reg.Register(std::make_unique<MockDocument>(id));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();

    auto found = reg.Find(id);
    ASSERT_TRUE(found.IsOk()) << found.GetError().Message();
    EXPECT_EQ(found.Unwrap(), result.Unwrap());
}

TEST(EditorDocumentRegistry, DuplicateIdReturnsErr) {
    EditorDocumentRegistry reg;
    auto id =
        EditorDocumentId::FromRelativePath(EditorDocumentType::Scene, "Scenes/Main.ductscene");
    ASSERT_TRUE(reg.Register(std::make_unique<MockDocument>(id)).IsOk());

    // Registering again with same id must fail.
    auto second = reg.Register(std::make_unique<MockDocument>(id));
    EXPECT_TRUE(second.IsErr());
    EXPECT_EQ(second.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorDocumentRegistry, FindUnknownIdReturnsErr) {
    EditorDocumentRegistry reg;
    auto id =
        EditorDocumentId::FromRelativePath(EditorDocumentType::Scene, "Scenes/NoExist.ductscene");
    auto result = reg.Find(id);
    EXPECT_TRUE(result.IsErr());
}

TEST(EditorDocumentRegistry, GetByHandleReturnsDocument) {
    EditorDocumentRegistry reg;
    auto id =
        EditorDocumentId::FromRelativePath(EditorDocumentType::Scene, "Scenes/Main.ductscene");
    auto handle = reg.Register(std::make_unique<MockDocument>(id)).Unwrap();

    auto doc = reg.Get(handle);
    ASSERT_TRUE(doc.IsOk()) << doc.GetError().Message();
    EXPECT_NE(doc.Unwrap(), nullptr);
    EXPECT_EQ(doc.Unwrap()->Id(), id);
}

TEST(EditorDocumentRegistry, GetWithInvalidHandleReturnsErr) {
    EditorDocumentRegistry reg;
    EditorDocumentInstanceId bad{42};
    auto result = reg.Get(bad);
    EXPECT_TRUE(result.IsErr());
}

TEST(EditorDocumentRegistry, ActiveDocumentStartsInvalid) {
    EditorDocumentRegistry reg;
    EXPECT_FALSE(reg.ActiveDocument().IsValid());
    EXPECT_EQ(reg.GetActiveDocument(), nullptr);
}

TEST(EditorDocumentRegistry, SetAndGetActiveDocument) {
    EditorDocumentRegistry reg;
    auto id =
        EditorDocumentId::FromRelativePath(EditorDocumentType::Scene, "Scenes/Active.ductscene");
    auto handle = reg.Register(std::make_unique<MockDocument>(id)).Unwrap();

    reg.SetActiveDocument(handle);
    EXPECT_EQ(reg.ActiveDocument(), handle);
    EXPECT_NE(reg.GetActiveDocument(), nullptr);
    EXPECT_EQ(reg.GetActiveDocument()->Id(), id);
}

TEST(EditorDocumentRegistry, RefreshDocumentIdentityRekeysExistingHandle) {
    EditorDocumentRegistry reg;
    auto oldId = EditorDocumentId::FromTransient(EditorDocumentType::Scene, 42);
    auto doc = std::make_unique<MockDocument>(oldId);
    auto* rawDoc = doc.get();
    auto handle = reg.Register(std::move(doc)).Unwrap();
    reg.SetActiveDocument(handle);

    auto newId =
        EditorDocumentId::FromRelativePath(EditorDocumentType::Scene, "Scenes/Saved.ductscene");
    rawDoc->SetId(newId);

    auto refreshed = reg.RefreshDocumentIdentity(handle, oldId);

    ASSERT_TRUE(refreshed.IsOk()) << refreshed.GetError().Message();
    EXPECT_TRUE(reg.Find(oldId).IsErr());
    ASSERT_TRUE(reg.Find(newId).IsOk());
    EXPECT_EQ(reg.Find(newId).Unwrap(), handle);
    EXPECT_EQ(reg.ActiveDocument(), handle);
}

TEST(EditorDocumentRegistry, RefreshDocumentIdentityRejectsDuplicateNewIdentity) {
    EditorDocumentRegistry reg;
    auto oldId = EditorDocumentId::FromTransient(EditorDocumentType::Scene, 101);
    auto duplicateId =
        EditorDocumentId::FromRelativePath(EditorDocumentType::Scene, "Scenes/Duplicate.ductscene");

    auto doc = std::make_unique<MockDocument>(oldId);
    auto* rawDoc = doc.get();
    auto handle = reg.Register(std::move(doc)).Unwrap();
    ASSERT_TRUE(reg.Register(std::make_unique<MockDocument>(duplicateId)).IsOk());

    rawDoc->SetId(duplicateId);

    auto refreshed = reg.RefreshDocumentIdentity(handle, oldId);

    ASSERT_TRUE(refreshed.IsErr());
    EXPECT_EQ(refreshed.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorDocumentRegistry, ReplaceDocumentKeepsHandleAndActiveState) {
    EditorDocumentRegistry reg;
    auto oldId = EditorDocumentId::FromTransient(EditorDocumentType::Scene, 202);
    auto handle = reg.Register(std::make_unique<MockDocument>(oldId)).Unwrap();
    reg.SetActiveDocument(handle);
    auto newId =
        EditorDocumentId::FromRelativePath(EditorDocumentType::Scene, "Scenes/Open.ductscene");

    auto replaced = reg.ReplaceDocument(handle, std::make_unique<MockDocument>(newId));

    ASSERT_TRUE(replaced.IsOk()) << replaced.GetError().Message();
    EXPECT_TRUE(reg.Find(oldId).IsErr());
    ASSERT_TRUE(reg.Find(newId).IsOk());
    EXPECT_EQ(reg.Find(newId).Unwrap(), handle);
    EXPECT_EQ(reg.ActiveDocument(), handle);
    ASSERT_NE(reg.GetActiveDocument(), nullptr);
    EXPECT_EQ(reg.GetActiveDocument()->Id(), newId);
}

TEST(EditorDocumentRegistry, CanReplaceDocumentRejectsDuplicateWithoutMutating) {
    EditorDocumentRegistry reg;
    auto oldId = EditorDocumentId::FromTransient(EditorDocumentType::Scene, 212);
    auto duplicateId = EditorDocumentId::FromRelativePath(EditorDocumentType::Scene,
                                                          "Scenes/PreflightDuplicate.ductscene");
    auto handle = reg.Register(std::make_unique<MockDocument>(oldId)).Unwrap();
    ASSERT_TRUE(reg.Register(std::make_unique<MockDocument>(duplicateId)).IsOk());
    MockDocument candidate{duplicateId};

    auto canReplace = reg.CanReplaceDocument(handle, candidate);

    ASSERT_TRUE(canReplace.IsErr());
    EXPECT_EQ(canReplace.GetError().Code(), duct::ErrorCode::InvalidData);
    ASSERT_TRUE(reg.Find(oldId).IsOk());
    EXPECT_EQ(reg.Find(oldId).Unwrap(), handle);
}

TEST(EditorDocumentRegistry, ReplaceDocumentRejectsDuplicateNewIdentity) {
    EditorDocumentRegistry reg;
    auto oldId = EditorDocumentId::FromTransient(EditorDocumentType::Scene, 303);
    auto duplicateId = EditorDocumentId::FromRelativePath(EditorDocumentType::Scene,
                                                          "Scenes/DuplicateOpen.ductscene");
    auto handle = reg.Register(std::make_unique<MockDocument>(oldId)).Unwrap();
    ASSERT_TRUE(reg.Register(std::make_unique<MockDocument>(duplicateId)).IsOk());

    auto replaced = reg.ReplaceDocument(handle, std::make_unique<MockDocument>(duplicateId));

    ASSERT_TRUE(replaced.IsErr());
    EXPECT_EQ(replaced.GetError().Code(), duct::ErrorCode::InvalidData);
    ASSERT_TRUE(reg.Find(oldId).IsOk());
    EXPECT_EQ(reg.Find(oldId).Unwrap(), handle);
}

TEST(EditorDocumentRegistry, RegisterNullDocumentReturnsErr) {
    EditorDocumentRegistry reg;
    auto result = reg.Register(nullptr);
    EXPECT_TRUE(result.IsErr());
}

TEST(EditorDocumentRegistry, RegisterEmptyIdentityReturnsErr) {
    EditorDocumentRegistry reg;
    auto result = reg.Register(std::make_unique<MockDocument>(EditorDocumentId{}));
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorDocumentRegistry, DifferentDocumentTypesCanHaveSamePath) {
    EditorDocumentRegistry reg;
    const std::string path = "Assets/Item.duct";
    auto id1 = EditorDocumentId::FromRelativePath(EditorDocumentType::Scene, path);
    auto id2 = EditorDocumentId::FromRelativePath(EditorDocumentType::Material, path);
    ASSERT_TRUE(reg.Register(std::make_unique<MockDocument>(id1)).IsOk());
    ASSERT_TRUE(reg.Register(std::make_unique<MockDocument>(id2)).IsOk());
}

TEST(EditorDocumentRegistry, DocumentHandlesSnapshotListsRegisteredDocuments) {
    EditorDocumentRegistry reg;
    auto id1 = EditorDocumentId::FromRelativePath(EditorDocumentType::Scene, "Scenes/A.ductscene");
    auto id2 = EditorDocumentId::FromRelativePath(EditorDocumentType::Scene, "Scenes/B.ductscene");
    auto first = reg.Register(std::make_unique<MockDocument>(id1)).Unwrap();
    auto second = reg.Register(std::make_unique<MockDocument>(id2)).Unwrap();

    const auto handles = reg.DocumentHandles();

    EXPECT_EQ(reg.DocumentCount(), 2U);
    ASSERT_EQ(handles.size(), 2U);
    EXPECT_EQ(handles[0], first);
    EXPECT_EQ(handles[1], second);
}

TEST(EditorDocumentRegistry, UnregisterNonActiveDocumentRemovesIdentityAndKeepsOtherHandles) {
    EditorDocumentRegistry reg;
    auto id1 = EditorDocumentId::FromRelativePath(EditorDocumentType::Scene, "Scenes/A.ductscene");
    auto id2 = EditorDocumentId::FromRelativePath(EditorDocumentType::Scene, "Scenes/B.ductscene");
    auto first = reg.Register(std::make_unique<MockDocument>(id1)).Unwrap();
    auto second = reg.Register(std::make_unique<MockDocument>(id2)).Unwrap();
    reg.SetActiveDocument(second);

    auto removed = reg.Unregister(first);

    ASSERT_TRUE(removed.IsOk()) << removed.GetError().Message();
    EXPECT_EQ(reg.DocumentCount(), 1U);
    EXPECT_TRUE(reg.Find(id1).IsErr());
    ASSERT_TRUE(reg.Find(id2).IsOk());
    EXPECT_EQ(reg.Find(id2).Unwrap(), second);
    ASSERT_TRUE(reg.Get(second).IsOk());
    EXPECT_EQ(reg.ActiveDocument(), second);
}

TEST(EditorDocumentRegistry, UnregisterActiveDocumentClearsActiveHandle) {
    EditorDocumentRegistry reg;
    auto id = EditorDocumentId::FromRelativePath(EditorDocumentType::Scene,
                                                 "Scenes/ActiveRemove.ductscene");
    auto handle = reg.Register(std::make_unique<MockDocument>(id)).Unwrap();
    reg.SetActiveDocument(handle);

    auto removed = reg.Unregister(handle);

    ASSERT_TRUE(removed.IsOk()) << removed.GetError().Message();
    EXPECT_EQ(reg.DocumentCount(), 0U);
    EXPECT_FALSE(reg.ActiveDocument().IsValid());
    EXPECT_EQ(reg.GetActiveDocument(), nullptr);
    EXPECT_TRUE(reg.Find(id).IsErr());
}

} // namespace
