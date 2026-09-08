#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_id.h"

#include <cstdint>
#include <optional>

namespace duct::editor {

enum class WorkspaceEmptyAction : std::uint8_t {
    RestoreScene,
    RestoreAll,
};

struct WorkspaceEmptySurfaceMetrics {
    float outerInset = 24.0F;
    float messageWidth = 360.0F;
    float messageHeight = 32.0F;
    float buttonWidth = 132.0F;
    float buttonHeight = 30.0F;
    float buttonGap = 8.0F;
    float contentGap = 12.0F;
};

struct WorkspaceEmptySurfaceDesc {
    dgui::Id id{};
    dgui::Rect rect{};
    dgui::InputState input{};
    WorkspaceEmptySurfaceMetrics metrics{};
    bool restoreSceneAvailable = true;
    bool restoreAllAvailable = true;
    bool workspaceDragActive = false;
    bool interactionEnabled = true;
    ui_runtime::UiLayoutScale scale;
};

struct WorkspaceEmptySurfaceLayout {
    dgui::Rect dropTargetRect{};
    dgui::Rect messageRect{};
    dgui::Rect restoreSceneRect{};
    dgui::Rect restoreAllRect{};
};

struct WorkspaceEmptySurfaceResult {
    WorkspaceEmptySurfaceLayout layout{};
    std::optional<WorkspaceEmptyAction> action{};
    bool workspaceDropAccepted = false;
};

[[nodiscard]] auto
BuildWorkspaceEmptySurfaceLayout(const WorkspaceEmptySurfaceDesc& desc)
    -> Result<WorkspaceEmptySurfaceLayout>;

[[nodiscard]] auto DrawWorkspaceEmptySurface(const dgui::Context& context,
                                                   dgui::Canvas& canvas,
                                                   const WorkspaceEmptySurfaceDesc& desc)
    -> Result<WorkspaceEmptySurfaceResult>;

} // namespace duct::editor
