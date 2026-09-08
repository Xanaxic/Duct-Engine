// Tests for DocumentId identity invariant (§3.0)
// and DocumentRegistry register/find/active.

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
// Minimal mock IDocument for registry tests
// ---------------------------------------------------------------------------

class MockDocument final : public IDocument {
  public:
    explicit MockDocument(DocumentId id, bool requiresSave = false)
        : id_(std::move(id)), dirty_(requiresSave) {}

    void SetId(DocumentId id) { id_ = std::move(id); }

    auto Id() const noexcept -> DocumentId override { return id_; }
    auto Type() const noexcept -> DocumentType override { return id_.type; }
    auto DisplayName() const noexcept -> std::string_view override { return "Mock"; }
    auto SourcePath() const noexcept -> std::optional<std::filesystem::path> override {
        return std::nullopt;
    }
    auto Save() -> duct::Result<void> override {
        dirty_ = false;
        return duct::Result<void>::Ok();
    }
    auto IsDirty() const noexcept -> bool override { return dirty_; }
    auto CommandStack() noexcept -> ::duct::editor_framework::CommandStack& override { return stack_; }
    auto CommandContext() noexcept -> ICommandContext& override { return ctx_; }

  private:
    class NullContext final : public ICommandContext {
      public:
        auto DocumentType() const noexcept -> ::duct::editor_framework::DocumentType override {
            return DocumentType::Scene;
        }
    };

    DocumentId id_;
    bool dirty_ = false;
    ::duct::editor_framework::CommandStack stack_{};
    NullContext ctx_{};
};

// ---------------------------------------------------------------------------
// DocumentId — identity invariant tests
// ---------------------------------------------------------------------------

TEST(EditorDocumentId, PersistentPathFormIsValid) {
    auto id =
        DocumentId::FromRelativePath(DocumentType::Scene, "Scenes/Main.ductscene");
    EXPECT_TRUE(id.IsPersistent());
    EXPECT_FALSE(id.IsTransient());
    EXPECT_TRUE(id.IsValid());
    EXPECT_TRUE(id.Validate().IsOk());
}

TEST(EditorDocumentId, PersistentAssetFormIsValid) {
    auto assetId = duct::core::GenerateAssetIdV4();
    auto id = DocumentId::FromAsset(DocumentType::Scene, assetId);
    EXPECT_TRUE(id.IsPersistent());
    EXPECT_FALSE(id.IsTransient());
    EXPECT_TRUE(id.IsValid());
    EXPECT_TRUE(id.Validate().IsOk());
}

TEST(EditorDocumentId, TransientFormIsValid) {
    auto id = DocumentId::FromTransient(DocumentType::Scene, 42ULL);
    EXPECT_FALSE(id.IsPersistent());
    EXPECT_TRUE(id.IsTransient());
    EXPECT_TRUE(id.IsValid());
    EXPECT_TRUE(id.Validate().IsOk());
}

TEST(EditorDocumentId, ExternalPathFormIsValid) {
    const auto path =
        std::filesystem::absolute("External/Main.ductscene").lexically_normal().string();
    auto id = DocumentId::FromExternalPath(DocumentType::Scene, path);
    EXPECT_TRUE(id.IsPersistent());
    EXPECT_FALSE(id.IsTransient());
    EXPECT_TRUE(id.IsValid());
    EXPECT_EQ(id.externalSourcePath, path);
    EXPECT_TRUE(id.Validate().IsOk());
}

TEST(EditorDocumentId, ExternalPathRequiresAbsolutePath) {
    auto id =
        DocumentId::FromExternalPath(DocumentType::Scene, "External/Main.ductscene");

    auto result = id.Validate();

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(EditorDocumentId, EmptyIdentityIsInvalid) {
    DocumentId id;
    EXPECT_FALSE(id.IsPersistent());
    EXPECT_FALSE(id.IsTransient());
    EXPECT_FALSE(id.IsValid());

    auto result = id.Validate();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorDocumentId, ZeroTransientHandleIsRejected) {
    auto id = DocumentId::FromTransient(DocumentType::Scene, 0);
    EXPECT_FALSE(id.IsValid());

    auto result = id.Validate();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorDocumentId, AmbiguousIdentityIsRejected) {
    // asset AND path both set — must be rejected.
    DocumentId ambiguous;
    ambiguous.type = DocumentType::Scene;
    ambiguous.asset = duct::core::GenerateAssetIdV4();
    ambiguous.projectRelativeSourcePath = "Scenes/Main.ductscene";
    ambiguous.externalSourcePath = std::filesystem::absolute("External/Main.ductscene").string();

    auto result = ambiguous.Validate();
    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorDocumentId, AbsolutePathIsRejected) {
    auto result = DocumentId::ValidateRelativePath("/absolute/path/Main.ductscene");
    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(EditorDocumentId, WindowsDriveAbsolutePathIsRejected) {
    auto result = DocumentId::ValidateRelativePath("C:\\Scenes\\Main.ductscene");
    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(EditorDocumentId, DotDotSegmentIsRejected) {
    auto result = DocumentId::ValidateRelativePath("Scenes/../Other/Main.ductscene");
    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(EditorDocumentId, LeadingDotDotIsRejected) {
    auto result = DocumentId::ValidateRelativePath("../Main.ductscene");
    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(EditorDocumentId, TrailingDotDotIsRejected) {
    auto result = DocumentId::ValidateRelativePath("Scenes/..");
    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(EditorDocumentId, ValidRelativePathAccepted) {
    EXPECT_TRUE(DocumentId::ValidateRelativePath("Scenes/Main.ductscene").IsOk());
    EXPECT_TRUE(DocumentId::ValidateRelativePath("Main.ductscene").IsOk());
    EXPECT_TRUE(DocumentId::ValidateRelativePath("Levels/Sub/Scene.ductscene").IsOk());
}

TEST(EditorDocumentId, EqualityUsesAllFields) {
    auto id1 = DocumentId::FromRelativePath(DocumentType::Scene, "Scenes/A.ductscene");
    auto id2 = DocumentId::FromRelativePath(DocumentType::Scene, "Scenes/A.ductscene");
    auto id3 = DocumentId::FromRelativePath(DocumentType::Scene, "Scenes/B.ductscene");
    EXPECT_EQ(id1, id2);
    EXPECT_NE(id1, id3);
}

TEST(EditorDocumentId, DifferentTypesAreNotEqual) {
    auto id1 = DocumentId::FromRelativePath(DocumentType::Scene, "A.ductscene");
    auto id2 = DocumentId::FromRelativePath(DocumentType::Material, "A.ductscene");
    EXPECT_NE(id1, id2);
}

// ---------------------------------------------------------------------------
// DocumentRegistry — register / find / active
// ---------------------------------------------------------------------------

TEST(EditorDocumentRegistry, RegisterAndFindByIdSucceeds) {
    DocumentRegistry reg;
    auto id =
        DocumentId::FromRelativePath(DocumentType::Scene, "Scenes/Main.ductscene");
    auto result = reg.Register(std::make_unique<MockDocument>(id));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(result.Unwrap().IsValid());

    auto found = reg.Find(id);
    ASSERT_TRUE(found.IsOk()) << found.GetError().Message();
    EXPECT_EQ(found.Unwrap(), result.Unwrap());
}

TEST(EditorDocumentRegistry, RegisterAndFindByExternalPathSucceeds) {
    DocumentRegistry reg;
    const auto path =
        std::filesystem::absolute("External/Main.ductscene").lexically_normal().string();
    auto id = DocumentId::FromExternalPath(DocumentType::Scene, path);
    auto result = reg.Register(std::make_unique<MockDocument>(id));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();

    auto found = reg.Find(id);
    ASSERT_TRUE(found.IsOk()) << found.GetError().Message();
    EXPECT_EQ(found.Unwrap(), result.Unwrap());
}

TEST(EditorDocumentRegistry, DuplicateIdReturnsErr) {
    DocumentRegistry reg;
    auto id =
        DocumentId::FromRelativePath(DocumentType::Scene, "Scenes/Main.ductscene");
    ASSERT_TRUE(reg.Register(std::make_unique<MockDocument>(id)).IsOk());

    // Registering again with same id must fail.
    auto second = reg.Register(std::make_unique<MockDocument>(id));
    EXPECT_TRUE(second.IsErr());
    EXPECT_EQ(second.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorDocumentRegistry, FindUnknownIdReturnsErr) {
    DocumentRegistry reg;
    auto id =
        DocumentId::FromRelativePath(DocumentType::Scene, "Scenes/NoExist.ductscene");
    auto result = reg.Find(id);
    EXPECT_TRUE(result.IsErr());
}

TEST(EditorDocumentRegistry, GetByHandleReturnsDocument) {
    DocumentRegistry reg;
    auto id =
        DocumentId::FromRelativePath(DocumentType::Scene, "Scenes/Main.ductscene");
    auto handle = reg.Register(std::make_unique<MockDocument>(id)).Unwrap();

    auto doc = reg.Get(handle);
    ASSERT_TRUE(doc.IsOk()) << doc.GetError().Message();
    EXPECT_NE(doc.Unwrap(), nullptr);
    EXPECT_EQ(doc.Unwrap()->Id(), id);
}

TEST(EditorDocumentRegistry, GetWithInvalidHandleReturnsErr) {
    DocumentRegistry reg;
    DocumentInstanceId bad{42};
    auto result = reg.Get(bad);
    EXPECT_TRUE(result.IsErr());
}

TEST(EditorDocumentRegistry, ActiveDocumentStartsInvalid) {
    DocumentRegistry reg;
    EXPECT_FALSE(reg.ActiveDocument().IsValid());
    EXPECT_EQ(reg.GetActiveDocument(), nullptr);
}

TEST(EditorDocumentRegistry, SetAndGetActiveDocument) {
    DocumentRegistry reg;
    auto id =
        DocumentId::FromRelativePath(DocumentType::Scene, "Scenes/Active.ductscene");
    auto handle = reg.Register(std::make_unique<MockDocument>(id)).Unwrap();

    reg.SetActiveDocument(handle);
    EXPECT_EQ(reg.ActiveDocument(), handle);
    EXPECT_NE(reg.GetActiveDocument(), nullptr);
    EXPECT_EQ(reg.GetActiveDocument()->Id(), id);
}

TEST(EditorDocumentRegistry, RefreshDocumentIdentityRekeysExistingHandle) {
    DocumentRegistry reg;
    auto oldId = DocumentId::FromTransient(DocumentType::Scene, 42);
    auto doc = std::make_unique<MockDocument>(oldId);
    auto* rawDoc = doc.get();
    auto handle = reg.Register(std::move(doc)).Unwrap();
    reg.SetActiveDocument(handle);

    auto newId =
        DocumentId::FromRelativePath(DocumentType::Scene, "Scenes/Saved.ductscene");
    rawDoc->SetId(newId);

    auto refreshed = reg.RefreshDocumentIdentity(handle, oldId);

    ASSERT_TRUE(refreshed.IsOk()) << refreshed.GetError().Message();
    EXPECT_TRUE(reg.Find(oldId).IsErr());
    ASSERT_TRUE(reg.Find(newId).IsOk());
    EXPECT_EQ(reg.Find(newId).Unwrap(), handle);
    EXPECT_EQ(reg.ActiveDocument(), handle);
}

TEST(EditorDocumentRegistry, RefreshDocumentIdentityRejectsDuplicateNewIdentity) {
    DocumentRegistry reg;
    auto oldId = DocumentId::FromTransient(DocumentType::Scene, 101);
    auto duplicateId =
        DocumentId::FromRelativePath(DocumentType::Scene, "Scenes/Duplicate.ductscene");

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
    DocumentRegistry reg;
    auto oldId = DocumentId::FromTransient(DocumentType::Scene, 202);
    auto handle = reg.Register(std::make_unique<MockDocument>(oldId)).Unwrap();
    reg.SetActiveDocument(handle);
    auto newId =
        DocumentId::FromRelativePath(DocumentType::Scene, "Scenes/Open.ductscene");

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
    DocumentRegistry reg;
    auto oldId = DocumentId::FromTransient(DocumentType::Scene, 212);
    auto duplicateId = DocumentId::FromRelativePath(DocumentType::Scene,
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
    DocumentRegistry reg;
    auto oldId = DocumentId::FromTransient(DocumentType::Scene, 303);
    auto duplicateId = DocumentId::FromRelativePath(DocumentType::Scene,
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
    DocumentRegistry reg;
    auto result = reg.Register(nullptr);
    EXPECT_TRUE(result.IsErr());
}

TEST(EditorDocumentRegistry, RegisterEmptyIdentityReturnsErr) {
    DocumentRegistry reg;
    auto result = reg.Register(std::make_unique<MockDocument>(DocumentId{}));
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorDocumentRegistry, DifferentDocumentTypesCanHaveSamePath) {
    DocumentRegistry reg;
    const std::string path = "Assets/Item.duct";
    auto id1 = DocumentId::FromRelativePath(DocumentType::Scene, path);
    auto id2 = DocumentId::FromRelativePath(DocumentType::Material, path);
    ASSERT_TRUE(reg.Register(std::make_unique<MockDocument>(id1)).IsOk());
    ASSERT_TRUE(reg.Register(std::make_unique<MockDocument>(id2)).IsOk());
}

TEST(EditorDocumentRegistry, DocumentHandlesSnapshotListsRegisteredDocuments) {
    DocumentRegistry reg;
    auto id1 = DocumentId::FromRelativePath(DocumentType::Scene, "Scenes/A.ductscene");
    auto id2 = DocumentId::FromRelativePath(DocumentType::Scene, "Scenes/B.ductscene");
    auto first = reg.Register(std::make_unique<MockDocument>(id1)).Unwrap();
    auto second = reg.Register(std::make_unique<MockDocument>(id2)).Unwrap();

    const auto handles = reg.DocumentHandles();

    EXPECT_EQ(reg.DocumentCount(), 2U);
    ASSERT_EQ(handles.size(), 2U);
    EXPECT_EQ(handles[0], first);
    EXPECT_EQ(handles[1], second);
}

TEST(EditorDocumentRegistry, UnregisterNonActiveDocumentRemovesIdentityAndKeepsOtherHandles) {
    DocumentRegistry reg;
    auto id1 = DocumentId::FromRelativePath(DocumentType::Scene, "Scenes/A.ductscene");
    auto id2 = DocumentId::FromRelativePath(DocumentType::Scene, "Scenes/B.ductscene");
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
    DocumentRegistry reg;
    auto id = DocumentId::FromRelativePath(DocumentType::Scene,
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
