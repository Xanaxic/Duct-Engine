#pragma once

#include "editor-app/app/product/projection/editor_asset_browser_projector.h"

#include "engine/core/error/result.h"

#include <cstdint>
#include <filesystem>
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

class EditorProjectAssets;
struct EditorFolderTrashPreview;

inline constexpr std::string_view kEditorAssetBrowserNewFolderLabel = "New Folder";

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
    std::uint64_t submittedRevision = 0;
};

[[nodiscard]] auto FolderNameIsLegal(std::string_view name) noexcept -> bool;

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

struct EditorFolderTrashConfirmation {
    std::string folderId{};
    std::string listing{};
    std::string error{};
    bool canCommit = false;
};

[[nodiscard]] auto FormatFolderTrashConfirmation(const EditorFolderTrashPreview& preview)
    -> std::string;

[[nodiscard]] auto PrepareFolderTrashConfirmation(EditorProjectAssets& assets,
                                                  std::string_view folderId,
                                                  const scene::SceneWorld& scene,
                                                  core::TypeRegistry& types,
                                                  const std::filesystem::path& activeSceneSource)
    -> Result<EditorFolderTrashConfirmation>;

} // namespace duct::editor
