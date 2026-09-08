#pragma once

// CreateTool is the no-gizmo viewport placement tool. Viewport LMB placement is
// owned by SceneEditCoordinator::PlaceBox after overlay tick; this tool
// only participates in activation.

#include "engine/ui/editor_tools/editor_tool.h"

namespace duct::editor {

class CreateTool final : public ITool {
  public:
    CreateTool() = default;
    ~CreateTool() override = default;

    [[nodiscard]] auto Tick(const ToolFrameDesc& /*desc*/) -> Result<void> override {
        return Result<void>::Ok();
    }

    [[nodiscard]] auto Name() const noexcept -> std::string_view override { return "create"; }
};

} // namespace duct::editor
