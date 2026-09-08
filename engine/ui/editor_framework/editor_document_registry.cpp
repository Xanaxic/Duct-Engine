#include "editor_document_registry.h"

#include "engine/core/error/error_code.h"

#include <unordered_map>
#include <vector>

namespace duct::editor_framework {

namespace {

[[nodiscard]] auto NextInstanceHandle() noexcept -> std::uint64_t {
    static std::uint64_t counter = 0;
    return ++counter;
}

/// Canonical equality key for DocumentId used as an unordered_map key.
/// Must respect the exactly-one-persistent invariant:
///   persistent-A: (type, asset)
///   persistent-B: (type, projectRelativeSourcePath)
///   persistent-C: (type, externalSourcePath)
///   transient-D:  (type, transientHandle)
struct DocumentIdKey {
    DocumentType type{};
    core::AssetId asset = core::AssetId::Null(); // used for form A
    std::string path;                            // used for form B
    std::string externalPath;                    // used for form C
    std::uint64_t transientHandle = 0;           // used for form D

    bool operator==(const DocumentIdKey& rhs) const noexcept {
        if (type != rhs.type) {
            return false;
        }
        if (!asset.IsNull() || !rhs.asset.IsNull()) {
            // At least one side is in form A
            return asset == rhs.asset;
        }
        if (!path.empty() || !rhs.path.empty()) {
            // Form B
            return path == rhs.path;
        }
        if (!externalPath.empty() || !rhs.externalPath.empty()) {
            // Form C
            return externalPath == rhs.externalPath;
        }
        // Form D
        return transientHandle == rhs.transientHandle;
    }
};

struct DocumentIdKeyHash {
    std::size_t operator()(const DocumentIdKey& k) const noexcept {
        std::size_t h = std::hash<int>{}(static_cast<int>(k.type));
        if (!k.asset.IsNull()) {
            core::AssetIdHash ah;
            h ^= ah(k.asset) + 0x9e3779b9ULL + (h << 6U) + (h >> 2U);
        } else if (!k.path.empty()) {
            h ^= std::hash<std::string>{}(k.path) + 0x9e3779b9ULL + (h << 6U) + (h >> 2U);
        } else if (!k.externalPath.empty()) {
            h ^= std::hash<std::string>{}(k.externalPath) + 0x9e3779b9ULL + (h << 6U) + (h >> 2U);
        } else {
            h ^= std::hash<std::uint64_t>{}(k.transientHandle) + 0x9e3779b9ULL + (h << 6U) +
                 (h >> 2U);
        }
        return h;
    }
};

[[nodiscard]] auto MakeKey(const DocumentId& id) -> DocumentIdKey {
    DocumentIdKey key;
    key.type = id.type;
    if (!id.asset.IsNull()) {
        key.asset = id.asset; // form A
    } else if (!id.projectRelativeSourcePath.empty()) {
        key.path = id.projectRelativeSourcePath; // form B
    } else if (!id.externalSourcePath.empty()) {
        key.externalPath = id.externalSourcePath; // form C
    } else {
        key.transientHandle = id.transientHandle; // form D
    }
    return key;
}

} // namespace

struct DocumentRegistry::Impl {
    struct Entry {
        std::unique_ptr<IDocument> document;
        DocumentInstanceId handle;
    };

    std::vector<Entry> entries;
    std::unordered_map<DocumentIdKey, std::size_t, DocumentIdKeyHash> indexByKey;
    std::unordered_map<std::uint64_t, std::size_t> indexByHandle;
    DocumentInstanceId activeDocument{};
};

DocumentRegistry::DocumentRegistry() : impl_(std::make_unique<Impl>()) {}
DocumentRegistry::~DocumentRegistry() = default;
DocumentRegistry::DocumentRegistry(DocumentRegistry&&) noexcept = default;
auto DocumentRegistry::operator=(DocumentRegistry&&) noexcept
    -> DocumentRegistry& = default;

auto DocumentRegistry::Register(std::unique_ptr<IDocument> doc)
    -> Result<DocumentInstanceId> {
    if (!doc) {
        return Result<DocumentInstanceId>::Err(
            ErrorCode::InvalidData, "EditorDocumentRegistry::Register: null document",
            duct::ErrorSubsystem::Editor);
    }

    const auto& id = doc->Id();
    if (auto valid = id.Validate(); valid.IsErr()) {
        return duct::PropagateError(std::move(valid).TakeError(),
                                    "EditorDocumentRegistry::Register: invalid document id");
    }

    auto key = MakeKey(id);
    if (impl_->indexByKey.count(key) != 0) {
        return Result<DocumentInstanceId>::Err(
            ErrorCode::InvalidData,
            "EditorDocumentRegistry::Register: duplicate EditorDocumentId (same identity "
            "already registered)",
            duct::ErrorSubsystem::Editor);
    }

    DocumentInstanceId handle{NextInstanceHandle()};
    const std::size_t idx = impl_->entries.size();
    impl_->entries.push_back(Impl::Entry{std::move(doc), handle});
    impl_->indexByKey.emplace(std::move(key), idx);
    impl_->indexByHandle.emplace(handle.value, idx);
    return Result<DocumentInstanceId>::Ok(handle);
}

auto DocumentRegistry::RefreshDocumentIdentity(DocumentInstanceId id,
                                                     const DocumentId& previousId)
    -> Result<void> {
    if (!id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentRegistry::RefreshDocumentIdentity: invalid handle",
                                 duct::ErrorSubsystem::Editor);
    }
    auto handleIt = impl_->indexByHandle.find(id.value);
    if (handleIt == impl_->indexByHandle.end()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorDocumentRegistry::RefreshDocumentIdentity: handle not found",
            duct::ErrorSubsystem::Editor);
    }
    if (auto valid = previousId.Validate(); valid.IsErr()) {
        return duct::PropagateError(
            std::move(valid).TakeError(),
            "EditorDocumentRegistry::RefreshDocumentIdentity: invalid previous id");
    }

    const std::size_t idx = handleIt->second;
    auto oldKey = MakeKey(previousId);
    auto oldIt = impl_->indexByKey.find(oldKey);
    if (oldIt == impl_->indexByKey.end() || oldIt->second != idx) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorDocumentRegistry::RefreshDocumentIdentity: previous id does not match handle",
            duct::ErrorSubsystem::Editor);
    }

    const auto& newId = impl_->entries[idx].document->Id();
    if (auto valid = newId.Validate(); valid.IsErr()) {
        return duct::PropagateError(
            std::move(valid).TakeError(),
            "EditorDocumentRegistry::RefreshDocumentIdentity: invalid new id");
    }
    auto newKey = MakeKey(newId);
    auto duplicate = impl_->indexByKey.find(newKey);
    if (duplicate != impl_->indexByKey.end() && duplicate->second != idx) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorDocumentRegistry::RefreshDocumentIdentity: duplicate new EditorDocumentId",
            duct::ErrorSubsystem::Editor);
    }

    if (!(oldKey == newKey)) {
        impl_->indexByKey.erase(oldIt);
        impl_->indexByKey.emplace(std::move(newKey), idx);
    }
    return Result<void>::Ok();
}

auto DocumentRegistry::CanReplaceDocument(DocumentInstanceId id,
                                                const IDocument& doc) const -> Result<void> {
    if (!id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentRegistry::CanReplaceDocument: invalid handle",
                                 duct::ErrorSubsystem::Editor);
    }
    auto handleIt = impl_->indexByHandle.find(id.value);
    if (handleIt == impl_->indexByHandle.end()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentRegistry::CanReplaceDocument: handle not found",
                                 duct::ErrorSubsystem::Editor);
    }

    const auto& newId = doc.Id();
    if (auto valid = newId.Validate(); valid.IsErr()) {
        return duct::PropagateError(
            std::move(valid).TakeError(),
            "EditorDocumentRegistry::CanReplaceDocument: invalid document id");
    }

    const std::size_t idx = handleIt->second;
    auto newKey = MakeKey(newId);
    auto duplicate = impl_->indexByKey.find(newKey);
    if (duplicate != impl_->indexByKey.end() && duplicate->second != idx) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorDocumentRegistry::CanReplaceDocument: duplicate EditorDocumentId",
            duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto DocumentRegistry::ReplaceDocument(DocumentInstanceId id,
                                             std::unique_ptr<IDocument> doc) -> Result<void> {
    if (!doc) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentRegistry::ReplaceDocument: null document",
                                 duct::ErrorSubsystem::Editor);
    }
    auto canReplace = CanReplaceDocument(id, *doc);
    if (canReplace.IsErr()) {
        return duct::PropagateError(std::move(canReplace).TakeError(),
                                    "EditorDocumentRegistry::ReplaceDocument");
    }

    const auto handleIt = impl_->indexByHandle.find(id.value);
    const std::size_t idx = handleIt->second;
    auto newKey = MakeKey(doc->Id());

    auto oldKey = MakeKey(impl_->entries[idx].document->Id());
    impl_->indexByKey.erase(oldKey);
    impl_->entries[idx].document = std::move(doc);
    impl_->indexByKey.emplace(std::move(newKey), idx);
    return Result<void>::Ok();
}

auto DocumentRegistry::Unregister(DocumentInstanceId id) -> Result<void> {
    if (!id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentRegistry::Unregister: invalid handle",
                                 duct::ErrorSubsystem::Editor);
    }
    auto handleIt = impl_->indexByHandle.find(id.value);
    if (handleIt == impl_->indexByHandle.end()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentRegistry::Unregister: handle not found",
                                 duct::ErrorSubsystem::Editor);
    }

    const std::size_t idx = handleIt->second;
    const std::size_t lastIdx = impl_->entries.size() - 1U;
    impl_->indexByKey.erase(MakeKey(impl_->entries[idx].document->Id()));
    impl_->indexByHandle.erase(handleIt);

    if (idx != lastIdx) {
        impl_->entries[idx] = std::move(impl_->entries[lastIdx]);
        impl_->indexByHandle[impl_->entries[idx].handle.value] = idx;
        impl_->indexByKey[MakeKey(impl_->entries[idx].document->Id())] = idx;
    }
    impl_->entries.pop_back();

    if (impl_->activeDocument == id) {
        impl_->activeDocument = DocumentInstanceId{};
    }
    return Result<void>::Ok();
}

auto DocumentRegistry::Find(const DocumentId& id) const
    -> Result<DocumentInstanceId> {
    auto key = MakeKey(id);
    auto it = impl_->indexByKey.find(key);
    if (it == impl_->indexByKey.end()) {
        return Result<DocumentInstanceId>::Err(
            ErrorCode::InvalidData, "EditorDocumentRegistry::Find: document not found",
            duct::ErrorSubsystem::Editor);
    }
    return Result<DocumentInstanceId>::Ok(impl_->entries[it->second].handle);
}

auto DocumentRegistry::Get(DocumentInstanceId id) const -> Result<IDocument*> {
    if (!id.IsValid()) {
        return Result<IDocument*>::Err(ErrorCode::InvalidData,
                                             "EditorDocumentRegistry::Get: invalid handle",
                                             duct::ErrorSubsystem::Editor);
    }
    auto it = impl_->indexByHandle.find(id.value);
    if (it == impl_->indexByHandle.end()) {
        return Result<IDocument*>::Err(ErrorCode::InvalidData,
                                             "EditorDocumentRegistry::Get: handle not found",
                                             duct::ErrorSubsystem::Editor);
    }
    return Result<IDocument*>::Ok(impl_->entries[it->second].document.get());
}

auto DocumentRegistry::DocumentHandles() const -> std::vector<DocumentInstanceId> {
    std::vector<DocumentInstanceId> handles;
    handles.reserve(impl_->entries.size());
    for (const auto& entry : impl_->entries) {
        handles.push_back(entry.handle);
    }
    return handles;
}

auto DocumentRegistry::DocumentCount() const noexcept -> std::size_t {
    return impl_->entries.size();
}

auto DocumentRegistry::ActiveDocument() const noexcept -> DocumentInstanceId {
    return impl_->activeDocument;
}

void DocumentRegistry::SetActiveDocument(DocumentInstanceId id) noexcept {
    impl_->activeDocument = id;
}

auto DocumentRegistry::GetActiveDocument() const noexcept -> IDocument* {
    if (!impl_->activeDocument.IsValid()) {
        return nullptr;
    }
    auto it = impl_->indexByHandle.find(impl_->activeDocument.value);
    if (it == impl_->indexByHandle.end()) {
        return nullptr;
    }
    return impl_->entries[it->second].document.get();
}

} // namespace duct::editor_framework
