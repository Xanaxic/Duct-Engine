#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_id.h"

#include <cstdint>
#include <optional>

namespace duct::editor {

enum class EditorWorkspaceEmptyAction : std::uint8_t {
    RestoreScene,
    RestoreAll,
};

struct EditorWorkspaceEmptySurfaceMetrics {
    float outerInset = 24.0F;
    float messageWidth = 360.0F;
    float messageHeight = 32.0F;
    float buttonWidth = 132.0F;
    float buttonHeight = 30.0F;
    float buttonGap = 8.0F;
    float contentGap = 12.0F;
};

struct EditorWorkspaceEmptySurfaceDesc {
    dgui::DguiId id{};
    dgui::DguiRect rect{};
    dgui::DguiInputState input{};
    EditorWorkspaceEmptySurfaceMetrics metrics{};
    bool restoreSceneAvailable = true;
    bool restoreAllAvailable = true;
    bool workspaceDragActive = false;
    bool interactionEnabled = true;
    ui_runtime::UiLayoutScale scale;
};

struct EditorWorkspaceEmptySurfaceLayout {
    dgui::DguiRect dropTargetRect{};
    dgui::DguiRect messageRect{};
    dgui::DguiRect restoreSceneRect{};
    dgui::DguiRect restoreAllRect{};
};

struct EditorWorkspaceEmptySurfaceResult {
    EditorWorkspaceEmptySurfaceLayout layout{};
    std::optional<EditorWorkspaceEmptyAction> action{};
    bool workspaceDropAccepted = false;
};

[[nodiscard]] auto
BuildEditorWorkspaceEmptySurfaceLayout(const EditorWorkspaceEmptySurfaceDesc& desc)
    -> Result<EditorWorkspaceEmptySurfaceLayout>;

[[nodiscard]] auto DrawEditorWorkspaceEmptySurface(const dgui::DguiContext& context,
                                                   dgui::DguiCanvas& canvas,
                                                   const EditorWorkspaceEmptySurfaceDesc& desc)
    -> Result<EditorWorkspaceEmptySurfaceResult>;

} // namespace duct::editor
