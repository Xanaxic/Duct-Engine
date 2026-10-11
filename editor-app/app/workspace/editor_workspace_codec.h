#pragma once

#include "editor-app/app/workbench/viewport/editor_viewport_state.h"
#include "editor_workspace_accepted_state.h"
#include "editor_workspace_geometry.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace duct::editor::workspace {

struct CodecContext {
    const FrozenPaneRegistry& paneRegistry;
    LogicalRect workspaceRect;
    SizeContract viewportSizeContract;
    float splitterThickness = 0.0F;
    float paneTabHeight = 0.0F;
    ui_runtime::LayoutScale uiScale;
    SizeTier sizeTier = SizeTier::UsableMinimum;
};

// Combined only at the persistence boundary; the two live owners remain independent.
struct PersistenceState {
    AcceptedState acceptedState;
    ViewportWorkspaceState viewport;
};

[[nodiscard]] auto Encode(const PersistenceState& state, const FrozenPaneRegistry& paneRegistry)
    -> Result<std::string>;

[[nodiscard]] auto Decode(std::string_view json, const CodecContext& context)
    -> Result<PersistenceState>;

[[nodiscard]] auto SaveAtomic(const PersistenceState& state, const std::filesystem::path& path,
                              const FrozenPaneRegistry& paneRegistry) -> Result<void>;

[[nodiscard]] auto Load(const std::filesystem::path& path, const CodecContext& context)
    -> Result<PersistenceState>;

} // namespace duct::editor::workspace
