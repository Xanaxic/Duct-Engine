#pragma once

#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"

#include "engine/core/error/error.h"
#include "engine/core/error/result.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace duct::core {
class TypeRegistry;
}
namespace duct::scene {
class World;
}

namespace duct::editor {

inline constexpr std::string_view kAssetBrowserCatalogRefreshFailed =
    "operation completed, catalog refresh failed";
[[nodiscard]] auto ContentRelativeFolderPath(std::string_view folderId)
    -> Result<std::filesystem::path>;
[[nodiscard]] auto FormatCatalogRefreshFailed(const AssetOperationReceipt& receipt) -> std::string;

inline constexpr std::string_view kAssetBrowserPreparingFolderDeletion =
    "Preparing folder deletion...";
inline constexpr std::string_view kAssetBrowserApplyingAssetOperation =
    "Applying asset operation...";

enum class AssetPathDialogPhase : std::uint8_t {
    Ready,
    Preparing,
    Executing,
    Failed,
    CatalogRefreshFailed,
    Completed,
};

struct AssetPathDialogStatus {
    AssetPathDialogPhase phase = AssetPathDialogPhase::Ready;
    std::string listing{};
    std::string error{};
    std::string status{};
    bool canCommit = true;
    bool refreshOnly = false;
    std::uint64_t sessionEpoch = 0;
    std::uint64_t operationId = 0;
    std::uint64_t previewRequestId = 0;
};

struct FolderTrashConfirmation {
    std::string folderId{};
    AssetPathDialogStatus dialog{};
};

[[nodiscard]] auto FormatFolderTrashConfirmation(const FolderTrashPreview& preview) -> std::string;

[[nodiscard]] auto PrepareFolderTrashConfirmation(ProjectAssets& assets, std::string_view folderId,
                                                  const scene::World& scene,
                                                  core::TypeRegistry& types,
                                                  const std::filesystem::path& activeSceneSource)
    -> Result<FolderTrashConfirmation>;

[[nodiscard]] auto PublishFolderTrashPreview(AssetPathDialogStatus& dialog,
                                             const std::optional<FolderTrashPreviewResult>& preview)
    -> bool;

void ApplyAssetOperationReceipt(AssetPathDialogStatus& dialog, const AssetOperationReceipt& receipt,
                                std::string_view diagnostic);

void ApplyAssetOperationFailure(AssetPathDialogStatus& dialog, const Error& error);

[[nodiscard]] auto AssetPathDialogBusy(const AssetPathDialogStatus& dialog) noexcept -> bool;

[[nodiscard]] auto AssetPathDialogPrimaryLabel(asset_browser::Action action,
                                               const AssetPathDialogStatus& dialog)
    -> std::string_view;

} // namespace duct::editor
