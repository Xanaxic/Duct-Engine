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

enum class ToolbarKind : std::uint8_t {
    AssetBrowser,
    Console,
    OutputLog,
    Global,
    Context,
    ContextSegmentedGroup,
};

enum class ToolbarItemKind : std::uint8_t {
    GlobalFileCommand,
    GlobalHistoryCommand,
    GlobalDebugSession,
    ContextObjectMode,
    ContextText,
    ContextLeadingIconText,
    ContextToggleIcon,
};

enum class ToolbarItemIconTone : std::uint8_t {
    Default,
    Muted,
};

struct ToolbarDesc {
    dgui::Id id{};
    dgui::Rect rect{};
    ToolbarKind kind = ToolbarKind::AssetBrowser;
    ui_runtime::UiLayoutScale scale;
};

struct ToolbarResult {};

struct ToolbarItemDesc {
    dgui::Id id{};
    dgui::Rect rect{};
    ToolbarItemKind kind = ToolbarItemKind::GlobalFileCommand;
    ui_theme::EditorIconRole iconRole = ui_theme::EditorIconRole::DuctLogo;
    ToolbarItemIconTone iconTone = ToolbarItemIconTone::Default;
    std::string_view label{};
    bool selected = false;
    bool disabled = false;
    ui_runtime::UiLayoutScale scale;
};

struct ToolbarItemResult {
    dgui::InteractionResult interaction{};
    dgui::ButtonInteractionState interactionState = dgui::ButtonInteractionState::Idle;
    bool clicked = false;
};

/// Draws one catalog Toolbar chrome region. Asset, Console/Output, Global, and Context retain
/// their registered regional pixels; action semantics and product layout remain in the caller.
[[nodiscard]] auto Toolbar(const dgui::Context& context, dgui::Canvas& canvas,
                               const ToolbarDesc& desc) -> Result<ToolbarResult>;

/// Draws one standard toolbar item with the registered Global or Context regional pixels. Product
/// state remains with the caller; this recipe only owns canvas interaction and chrome.
[[nodiscard]] auto ToolbarItem(const dgui::Context& context, dgui::Canvas& canvas,
                                   const ToolbarItemDesc& desc)
    -> Result<ToolbarItemResult>;

} // namespace duct::editor_widgets
