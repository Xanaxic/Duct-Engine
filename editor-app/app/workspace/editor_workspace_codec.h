#pragma once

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

[[nodiscard]] auto Encode(const AcceptedState& state, const FrozenPaneRegistry& paneRegistry)
    -> Result<std::string>;

[[nodiscard]] auto Decode(std::string_view json, const CodecContext& context)
    -> Result<AcceptedState>;

[[nodiscard]] auto SaveAtomic(const AcceptedState& state, const std::filesystem::path& path,
                              const FrozenPaneRegistry& paneRegistry) -> Result<void>;

[[nodiscard]] auto Load(const std::filesystem::path& path, const CodecContext& context)
    -> Result<AcceptedState>;

} // namespace duct::editor::workspace
