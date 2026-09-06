#pragma once

#include "editor-app/app/product/projection/editor_asset_browser_projector.h"

#include "engine/core/error/result.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace duct::platform {
class Window;
}

namespace duct::editor {

class EditorProjectAssets;

enum class EditorAssetBrowserCompositionKind : std::uint8_t {
    CreateFolder,
    BeginFolderRename,
    SetFolderRenameDraft,
    CommitFolderRename,
    CancelFolderRename,
    TrashFolder,
    OpenAssetPathForm,
};

struct EditorAssetBrowserCompositionAction {
    EditorAssetBrowserCompositionKind kind = EditorAssetBrowserCompositionKind::CreateFolder;
    EditorAssetBrowserAction action = EditorAssetBrowserAction::Rename;
    std::string folderId{};
    std::string name{};
};

struct EditorAssetBrowserDispatchResult {
    std::vector<EditorAssetBrowserCompositionAction> composition;
};

[[nodiscard]] auto DispatchEditorAssetBrowserIntents(
    EditorAssetBrowserProductState& state, const EditorAssetBrowserProjection& projection,
    std::span<const EditorAssetBrowserIntent> intents, EditorAssetBrowserCapabilities capabilities,
    EditorProjectAssets* projectAssets = nullptr, platform::Window* dialogOwner = nullptr,
    EditorAssetBrowserDispatchResult* dispatched = nullptr) -> Result<void>;

} // namespace duct::editor
