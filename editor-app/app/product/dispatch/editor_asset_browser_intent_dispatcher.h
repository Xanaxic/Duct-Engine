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

class ProjectAssets;

enum class AssetBrowserCompositionKind : std::uint8_t {
    CreateFolder,
    BeginRename,
    SetRenameDraft,
    CommitRename,
    CancelRename,
    TrashFolder,
    OpenAssetPathForm,
};

struct AssetBrowserCompositionAction {
    AssetBrowserCompositionKind kind = AssetBrowserCompositionKind::CreateFolder;
    asset_browser::Action action = asset_browser::Action::Move;
    asset_browser::RenamePresentation presentation = asset_browser::RenamePresentation::Content;
    std::string stableId{};
    std::string name{};
};

struct AssetBrowserDispatchResult {
    std::vector<AssetBrowserCompositionAction> composition;
};

[[nodiscard]] auto DispatchAssetBrowserIntents(
    AssetBrowserProductState& state, const AssetBrowserProjection& projection,
    std::span<const asset_browser::Intent> intents, asset_browser::Capabilities capabilities,
    ProjectAssets* projectAssets = nullptr, platform::Window* dialogOwner = nullptr,
    AssetBrowserDispatchResult* dispatched = nullptr) -> Result<void>;

} // namespace duct::editor
