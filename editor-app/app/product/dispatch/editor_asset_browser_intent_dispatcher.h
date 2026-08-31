#pragma once

#include "editor-app/app/product/projection/editor_asset_browser_projector.h"

#include <span>

namespace duct::editor {

[[nodiscard]] auto
DispatchEditorAssetBrowserIntents(EditorAssetBrowserProductState& state,
                                  const EditorAssetBrowserProjection& projection,
                                  std::span<const EditorAssetBrowserIntent> intents,
                                  EditorAssetBrowserCapabilities capabilities) -> Result<void>;

} // namespace duct::editor
