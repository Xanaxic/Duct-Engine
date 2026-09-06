#pragma once

#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"

#include "engine/core/error/error.h"
#include "engine/core/error/result.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct::core {
class TypeRegistry;
}
namespace duct::scene {
class SceneWorld;
}

namespace duct::editor {

inline constexpr std::string_view kEditorAssetBrowserNewFolderLabel = "New Folder";
inline constexpr std::string_view kEditorAssetBrowserPreparingFolderDeletion =
    "Preparing folder deletion...";
inline constexpr std::string_view kEditorAssetBrowserApplyingAssetOperation =
    "Applying asset operation...";
inline constexpr std::string_view kEditorAssetBrowserCatalogRefreshFailed =
    "operation completed, catalog refresh failed";

enum class EditorAssetBrowserFolderEditKind : std::uint8_t {
    Created,
    Existing,
};

struct EditorAssetBrowserFolderEdit {
    std::string folderId{};
    std::string parentFolderId{};
    std::string previousName{};
    std::string draft{};
    EditorAssetBrowserFolderEditKind kind = EditorAssetBrowserFolderEditKind::Created;
    bool awaitingCatalog = false;
    bool focusRequested = false;
    std::uint64_t sessionEpoch = 0;
    std::uint64_t operationId = 0;
};

[[nodiscard]] auto NextNewFolderLabel(std::span<const std::string_view> siblingLabels) -> std::string;

[[nodiscard]] auto MakeContentFolderStableId(std::string_view parentFolderId, std::string_view name)
    -> std::string;

[[nodiscard]] auto ContentRelativeFolderPath(std::string_view folderId)
    -> Result<std::filesystem::path>;

[[nodiscard]] auto SiblingFolderLabels(const EditorAssetBrowserCatalog& catalog,
                                       std::string_view parentFolderId)
    -> std::vector<std::string_view>;

[[nodiscard]] auto CatalogHasFolder(const EditorAssetBrowserCatalog& catalog,
                                    std::string_view folderId) noexcept -> bool;

[[nodiscard]] auto FolderLabel(const EditorAssetBrowserCatalog& catalog, std::string_view folderId)
    -> Result<std::string_view>;

enum class EditorAssetPathDialogPhase : std::uint8_t {
    Ready,
    Preparing,
    Executing,
    Failed,
    CatalogRefreshFailed,
    Completed,
};

struct EditorAssetPathDialogStatus {
    EditorAssetPathDialogPhase phase = EditorAssetPathDialogPhase::Ready;
    std::string listing{};
    std::string error{};
    std::string status{};
    bool canCommit = true;
    bool refreshOnly = false;
    std::uint64_t sessionEpoch = 0;
    std::uint64_t operationId = 0;
    std::uint64_t previewRequestId = 0;
};

struct EditorFolderTrashConfirmation {
    std::string folderId{};
    EditorAssetPathDialogStatus dialog{};
};

[[nodiscard]] auto FormatFolderTrashConfirmation(const EditorFolderTrashPreview& preview)
    -> std::string;

[[nodiscard]] auto FormatCatalogRefreshFailed(const EditorAssetOperationReceipt& receipt)
    -> std::string;

[[nodiscard]] auto PrepareFolderTrashConfirmation(EditorProjectAssets& assets,
                                                  std::string_view folderId,
                                                  const scene::SceneWorld& scene,
                                                  core::TypeRegistry& types,
                                                  const std::filesystem::path& activeSceneSource)
    -> Result<EditorFolderTrashConfirmation>;

[[nodiscard]] auto PublishFolderTrashPreview(
    EditorAssetPathDialogStatus& dialog,
    const std::optional<EditorFolderTrashPreviewResult>& preview) -> bool;

void ApplyAssetOperationReceipt(EditorAssetPathDialogStatus& dialog,
                                const EditorAssetOperationReceipt& receipt,
                                std::string_view diagnostic);

void ApplyAssetOperationFailure(EditorAssetPathDialogStatus& dialog, const Error& error);

[[nodiscard]] auto AssetPathDialogBusy(const EditorAssetPathDialogStatus& dialog) noexcept -> bool;

[[nodiscard]] auto AssetPathDialogPrimaryLabel(EditorAssetBrowserAction action,
                                               const EditorAssetPathDialogStatus& dialog)
    -> std::string_view;

} // namespace duct::editor
