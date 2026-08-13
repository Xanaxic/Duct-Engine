#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace duct::editor_widgets {

struct DuctToolRailTooltipDesc {
    std::string_view shortcut{};
    std::string_view hint{};
};

struct DuctToolRailItemDesc {
    dgui::DguiId id{};
    ui_theme::EditorIconRole iconRole = ui_theme::EditorIconRole::DuctLogo;
    std::string_view label{};
    std::optional<DuctToolRailTooltipDesc> tooltip{};
    bool separatorBefore = false;
};

struct DuctToolRailAuxiliaryDesc {
    dgui::DguiId id{};
    ui_theme::EditorIconRole inactiveIconRole = ui_theme::EditorIconRole::DuctLogo;
    ui_theme::EditorIconRole activeIconRole = ui_theme::EditorIconRole::DuctLogo;
    bool active = false;
};

struct DuctToolRailMetrics {
    float topInset = 4.0F;
    float sideInset = 2.0F;
    float buttonSize = 29.0F;
    float itemPitch = 31.0F;
    float separatorPositionOffset = 2.0F;
    float separatorAdvance = 7.0F;
    float dividerStartInset = 5.0F;
    float dividerEndInset = 6.0F;
    float iconInset = 5.5F;
    float iconSize = 18.0F;
    float selectedStripeWidth = 2.0F;
    float panelRounding = 4.0F;
    float itemRounding = 1.0F;
    float auxiliaryBottomInset = 4.0F;
    float auxiliaryIconInset = 5.0F;
    float auxiliaryIconSize = 19.0F;
    float auxiliaryPressedRounding = 2.0F;
    float auxiliaryHoverRounding = 1.5F;
    float tooltipOffset = 7.0F;
    float tooltipWidth = 174.0F;
    float tooltipHeight = 43.0F;
    float tooltipRounding = 2.0F;
    float tooltipTextInset = 9.0F;
    float tooltipLabelTop = 6.0F;
    float tooltipShortcutTop = 7.0F;
    float tooltipHintTop = 23.0F;
    float bodyFontSize = 11.0F;
    float annotationFontSize = 10.0F;
};

struct DuctToolRailStyle {
    ui_theme::UiFontBinding bodyFont{};
    ui_theme::UiFontBinding annotationFont{};
    dgui::DguiColor surface = 0;
    dgui::DguiColor selectedSurface = 0;
    dgui::DguiColor hoverSurface = 0;
    dgui::DguiColor pressedSurface = 0;
    dgui::DguiColor pressedBorder = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor primaryText = 0;
    dgui::DguiColor secondaryText = 0;
    dgui::DguiColor mutedText = 0;
    dgui::DguiColor tooltipSurface = 0;
    dgui::DguiColor tooltipBorder = 0;
    dgui::DguiColor tooltipShortcut = 0;
};

struct DuctToolRailDesc {
    dgui::DguiId id{};
    dgui::DguiRect rect{};
    std::span<const DuctToolRailItemDesc> items{};
    // Empty means every item is enabled. A non-empty mask must match items.
    std::span<const bool> itemEnabled{};
    std::size_t selectedIndex = 0;
    std::optional<DuctToolRailAuxiliaryDesc> auxiliary{};
    bool interactionEnabled = true;
    float scrollOffset = 0.0F;
    float scale = 1.0F;
    DuctToolRailMetrics metrics{};
    DuctToolRailStyle style{};
};

enum class DuctToolRailLayoutMode : std::uint8_t {
    Full,
    Scrollable,
    Empty,
};

struct DuctToolRailLayout {
    DuctToolRailLayoutMode mode = DuctToolRailLayoutMode::Empty;
    dgui::DguiRect mainContentRect{};
    std::vector<dgui::DguiRect> itemRects{};
    std::vector<float> separatorPositions{};
    std::optional<dgui::DguiRect> auxiliaryRect{};
    float scrollOffset = 0.0F;
    float maximumScrollOffset = 0.0F;
};

struct DuctToolRailResult {
    std::optional<std::size_t> activatedIndex{};
    std::optional<std::size_t> hoveredIndex{};
    bool auxiliaryPressed = false;
    float nextScrollOffset = 0.0F;
};

[[nodiscard]] auto BuildDuctToolRailLayout(const DuctToolRailDesc& desc)
    -> Result<DuctToolRailLayout>;

[[nodiscard]] auto DuctToolRail(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                dgui::DguiCanvas& foregroundCanvas, const DuctToolRailDesc& desc)
    -> Result<DuctToolRailResult>;

} // namespace duct::editor_widgets
