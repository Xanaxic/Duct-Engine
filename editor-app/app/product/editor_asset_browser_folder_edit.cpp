#include "editor_asset_browser_folder_edit.h"
#include "editor_project_assets.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/scene/scene_world.h"

#include <algorithm>
#include <map>
#include <ranges>
#include <string>

namespace duct::editor {

auto FolderNameIsLegal(std::string_view name) noexcept -> bool {
    return !name.empty() && name != "." && name != ".." &&
           name.find_first_of("/\\") == std::string_view::npos;
}

auto NextNewFolderLabel(std::span<const std::string_view> siblingLabels) -> std::string {
    const auto taken = [&](std::string_view name) {
        return std::ranges::any_of(siblingLabels,
                                   [&](std::string_view sibling) { return sibling == name; });
    };
    if (!taken(kEditorAssetBrowserNewFolderLabel)) {
        return std::string(kEditorAssetBrowserNewFolderLabel);
    }
    for (int ordinal = 2;; ++ordinal) {
        std::string candidate =
            std::string(kEditorAssetBrowserNewFolderLabel) + " (" + std::to_string(ordinal) + ")";
        if (!taken(candidate)) {
            return candidate;
        }
    }
}

auto MakeContentFolderStableId(std::string_view parentFolderId, std::string_view name) -> std::string {
    if (parentFolderId == kEditorProjectContentRootId) {
        return std::string(parentFolderId) + std::string(name);
    }
    return std::string(parentFolderId) + "/" + std::string(name);
}

auto ContentRelativeFolderPath(std::string_view folderId) -> Result<std::filesystem::path> {
    if (!folderId.starts_with(kEditorProjectContentRootId)) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  "Folder is outside Content",
                                                  ErrorSubsystem::Editor);
    }
    return io::PathFromUtf8(folderId.substr(kEditorProjectContentRootId.size()));
}

auto SiblingFolderLabels(const EditorAssetBrowserCatalog& catalog, std::string_view parentFolderId)
    -> std::vector<std::string_view> {
    std::size_t parentIndex = kEditorAssetBrowserNoFolder;
    const auto& folders = catalog.Folders();
    for (std::size_t index = 0; index < folders.size(); ++index) {
        if (folders[index].stableId == parentFolderId) {
            parentIndex = index;
            break;
        }
    }
    std::vector<std::string_view> labels;
    if (parentIndex == kEditorAssetBrowserNoFolder) {
        return labels;
    }
    for (const auto& folder : folders) {
        if (folder.parentIndex == parentIndex) {
            labels.push_back(folder.label);
        }
    }
    return labels;
}

auto CatalogHasFolder(const EditorAssetBrowserCatalog& catalog, std::string_view folderId) noexcept
    -> bool {
    return std::ranges::any_of(catalog.Folders(),
                               [&](const auto& folder) { return folder.stableId == folderId; });
}

auto FolderLabel(const EditorAssetBrowserCatalog& catalog, std::string_view folderId)
    -> Result<std::string_view> {
    const auto found = std::ranges::find(catalog.Folders(), folderId,
                                         &EditorProjectContentFolder::stableId);
    if (found == catalog.Folders().end()) {
        return Result<std::string_view>::Err(ErrorCode::FileNotFound,
                                             "Folder is not in the catalog",
                                             ErrorSubsystem::Editor);
    }
    return Result<std::string_view>::Ok(found->label);
}

auto FormatFolderTrashConfirmation(const EditorFolderTrashPreview& preview) -> std::string {
    std::string text = "Delete folder \"" + preview.folderName + "\"?\n";
    text += std::to_string(preview.entries.size());
    text += preview.entries.size() == 1 ? " entry" : " entries";
    std::map<std::string, std::vector<std::string>> byType;
    for (const auto& entry : preview.entries) {
        byType[entry.typeName].push_back(entry.sourcePath);
    }
    for (const auto& [type, paths] : byType) {
        text += "\n\n";
        text += type;
        for (const auto& path : paths) {
            text += "\n  ";
            text += path;
        }
    }
    return text;
}

auto PrepareFolderTrashConfirmation(EditorProjectAssets& assets, std::string_view folderId,
                                    const scene::SceneWorld& scene, core::TypeRegistry& types,
                                    const std::filesystem::path& activeSceneSource)
    -> Result<EditorFolderTrashConfirmation> {
    DUCT_TRY_ASSIGN(auto relative, ContentRelativeFolderPath(folderId));
    EditorFolderTrashConfirmation confirmation;
    confirmation.folderId = std::string(folderId);
    auto preview = assets.PreviewTrashFolder(relative, scene, types, activeSceneSource);
    if (preview.IsErr()) {
        confirmation.error = std::string(preview.GetError().Message());
        confirmation.listing = confirmation.error;
        confirmation.canCommit = false;
        return Result<EditorFolderTrashConfirmation>::Ok(std::move(confirmation));
    }
    confirmation.listing = FormatFolderTrashConfirmation(preview.Unwrap());
    confirmation.canCommit = true;
    return Result<EditorFolderTrashConfirmation>::Ok(std::move(confirmation));
}

} // namespace duct::editor
