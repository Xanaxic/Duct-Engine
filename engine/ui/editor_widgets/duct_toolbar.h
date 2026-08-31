#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <cstdint>
#include <string_view>

namespace duct::editor_widgets {

enum class DuctToolbarKind : std::uint8_t {
    AssetBrowser,
    Console,
    OutputLog,
    Global,
    Context,
    ContextSegmentedGroup,
};

enum class DuctToolbarItemKind : std::uint8_t {
    GlobalFileCommand,
    GlobalHistoryCommand,
    GlobalDebugSession,
    ContextObjectMode,
    ContextText,
    ContextLeadingIconText,
    ContextToggleIcon,
};

enum class DuctToolbarItemIconTone : std::uint8_t {
    Default,
    Muted,
};

struct DuctToolbarDesc {
    dgui::DguiId id{};
    dgui::DguiRect rect{};
    DuctToolbarKind kind = DuctToolbarKind::AssetBrowser;
    ui_runtime::UiLayoutScale scale;
};

struct DuctToolbarResult {};

struct DuctToolbarItemDesc {
    dgui::DguiId id{};
    dgui::DguiRect rect{};
    DuctToolbarItemKind kind = DuctToolbarItemKind::GlobalFileCommand;
    ui_theme::EditorIconRole iconRole = ui_theme::EditorIconRole::DuctLogo;
    DuctToolbarItemIconTone iconTone = DuctToolbarItemIconTone::Default;
    std::string_view label{};
    bool selected = false;
    bool disabled = false;
    ui_runtime::UiLayoutScale scale;
};

struct DuctToolbarItemResult {
    dgui::DguiInteractionResult interaction{};
    dgui::DguiButtonInteractionState interactionState = dgui::DguiButtonInteractionState::Idle;
    bool clicked = false;
};

/// Draws one catalog Toolbar chrome region. Asset, Console/Output, Global, and Context retain
/// their registered regional pixels; action semantics and product layout remain in the caller.
[[nodiscard]] auto DuctToolbar(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                               const DuctToolbarDesc& desc) -> Result<DuctToolbarResult>;

/// Draws one standard toolbar item with the registered Global or Context regional pixels. Product
/// state remains with the caller; this recipe only owns canvas interaction and chrome.
[[nodiscard]] auto DuctToolbarItem(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                   const DuctToolbarItemDesc& desc)
    -> Result<DuctToolbarItemResult>;

} // namespace duct::editor_widgets
