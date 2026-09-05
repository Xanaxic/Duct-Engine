#pragma once

#include "editor-app/app/product/projection/editor_asset_browser_projector.h"

#include <span>

namespace duct::platform {
class Window;
}

namespace duct::editor {

class EditorProjectAssets;

[[nodiscard]] auto DispatchEditorAssetBrowserIntents(
    EditorAssetBrowserProductState& state, const EditorAssetBrowserProjection& projection,
    std::span<const EditorAssetBrowserIntent> intents, EditorAssetBrowserCapabilities capabilities,
    EditorProjectAssets* projectAssets = nullptr, platform::Window* dialogOwner = nullptr)
    -> Result<void>;

} // namespace duct::editor
