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

enum class DuctButtonKind : std::uint8_t {
    ProjectManagerMain,
    ProjectManagerModalFooter,
    Dialog,
    AssetToolbar,
    ConsoleToolbar,
    WorkspaceEmpty,
    ModalClose,
};

enum class DuctButtonPresentation : std::uint8_t {
    Text,
    Icon,
    IconAndText,
};

enum class DuctButtonContentLayout : std::uint8_t {
    Centered,
    ActionColumns,
};

enum class DuctButtonAssetTreatment : std::uint8_t {
    Command,
    Navigation,
    Toggle,
};

enum class DuctButtonIconTone : std::uint8_t {
    Inherit,
    Accent,
};

struct DuctButtonDesc {
    dgui::DguiId id{};
    dgui::DguiRect rect{};
    DuctButtonKind kind = DuctButtonKind::Dialog;
    DuctActionSemantics semantics{};
    DuctButtonPresentation presentation = DuctButtonPresentation::Text;
    DuctButtonContentLayout contentLayout = DuctButtonContentLayout::Centered;
    DuctButtonAssetTreatment assetTreatment = DuctButtonAssetTreatment::Command;
    DuctButtonIconTone iconTone = DuctButtonIconTone::Inherit;
    std::string_view label{};
    ui_theme::EditorIconRole iconRole = ui_theme::EditorIconRole::DuctLogo;
    ui_theme::UiFontRole fontRole = ui_theme::UiFontRole::Ui;
    dgui::DguiColor marker = 0;
    bool selected = false;
    bool disabled = false;
    bool persistentSurface = false;
    ui_runtime::UiLayoutScale scale;
};

struct DuctButtonResult {
    dgui::DguiInteractionResult interaction{};
    dgui::DguiButtonInteractionState interactionState = dgui::DguiButtonInteractionState::Idle;
    bool clicked = false;
};

/// Draws one catalog action button. Regional pixels stay as registered: Project Manager main /
/// modal footer, dialog style sheet, Asset toolbar, Console/Output toolbar, Workspace Empty, and
/// modal header close. dgui::Button remains the ImGui-layout primitive, not this owner.
[[nodiscard]] auto DuctButton(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                              const DuctButtonDesc& desc) -> Result<DuctButtonResult>;

} // namespace duct::editor_widgets
