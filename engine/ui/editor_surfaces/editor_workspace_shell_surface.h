#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"

#include <cstdint>
#include <optional>
#include <span>

namespace duct::editor {

enum class EditorWorkspaceShellDividerOrientation : std::uint8_t {
    Horizontal,
    Vertical,
};

struct EditorWorkspaceShellDivider {
    EditorWorkspaceShellDividerOrientation orientation =
        EditorWorkspaceShellDividerOrientation::Horizontal;
    float position = 0.0F;
    float start = 0.0F;
    float end = 0.0F;
};

struct EditorWorkspaceShellLayout {
    dgui::DguiRect workspaceBackground{};
    std::optional<dgui::DguiRect> sceneRightStack{};
    std::span<const EditorWorkspaceShellDivider> structuralDividers{};
    float sceneRightStackRounding = 0.0F;
};

struct EditorWorkspaceShellStyle {
    dgui::DguiColor canvas = 0;
};

struct EditorWorkspaceShellDesc {
    EditorWorkspaceShellLayout layout{};
    EditorWorkspaceShellStyle style{};
};

[[nodiscard]] auto ValidateEditorWorkspaceShell(const EditorWorkspaceShellDesc& desc)
    -> Result<void>;
[[nodiscard]] auto DrawEditorWorkspaceShellBackgrounds(dgui::DguiCanvas& canvas,
                                                       const EditorWorkspaceShellDesc& desc)
    -> Result<void>;
[[nodiscard]] auto DrawEditorWorkspaceShellDividers(dgui::DguiCanvas& foregroundCanvas,
                                                    const EditorWorkspaceShellDesc& desc)
    -> Result<void>;

} // namespace duct::editor
