#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_action.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>
#include <string_view>

namespace duct::editor_widgets {

enum class ButtonKind : std::uint8_t {
    ProjectManagerMain,
    ProjectManagerModalFooter,
    Dialog,
    AssetToolbar,
    ConsoleToolbar,
    WorkspaceEmpty,
    ModalClose,
};

enum class ButtonPresentation : std::uint8_t {
    Text,
    Icon,
    IconAndText,
};

enum class ButtonContentLayout : std::uint8_t {
    Centered,
    ActionColumns,
};

enum class ButtonAssetTreatment : std::uint8_t {
    Command,
    Navigation,
    Toggle,
};

enum class ButtonIconTone : std::uint8_t {
    Inherit,
    Accent,
    Muted,
};

enum class ButtonSurface : std::uint8_t {
    Flat,
    Raised,
    RaisedAccent,
};

struct ButtonDesc {
    dgui::Id id{};
    dgui::Rect rect{};
    ButtonKind kind = ButtonKind::Dialog;
    ActionSemantics semantics{};
    ButtonPresentation presentation = ButtonPresentation::Text;
    ButtonContentLayout contentLayout = ButtonContentLayout::Centered;
    ButtonAssetTreatment assetTreatment = ButtonAssetTreatment::Command;
    ButtonIconTone iconTone = ButtonIconTone::Inherit;
    std::string_view label{};
    ui_theme::EditorIconRole iconRole = ui_theme::EditorIconRole::DuctLogo;
    ui_theme::FontRole fontRole = ui_theme::FontRole::Ui;
    dgui::Color marker = 0;
    bool selected = false;
    bool disabled = false;
    bool persistentSurface = false;
    ButtonSurface surface = ButtonSurface::Flat;
    ui_runtime::LayoutScale scale;
};

struct ButtonResult {
    dgui::InteractionResult interaction{};
    dgui::ButtonInteractionState interactionState = dgui::ButtonInteractionState::Idle;
    bool clicked = false;
};

/// Draws one catalog action button. Regional pixels stay as registered: Project Manager main /
/// modal footer, dialog style sheet, Asset toolbar, Console/Output toolbar, Workspace Empty, and
/// modal header close. dgui::Button remains the ImGui-layout primitive, not this owner.
[[nodiscard]] auto Button(const dgui::Context& context, dgui::Canvas& canvas,
                          const ButtonDesc& desc) -> Result<ButtonResult>;

} // namespace duct::editor_widgets
