#pragma once

#include "engine/ui/editor_surfaces/editor_asset_browser_surface.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor::asset_browser {

struct Rect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

struct SourceTreeRow {
    bool folder = true;
    std::size_t index = 0;
    float depth = 0.0F;
};

struct DrawContext {
    dgui::Canvas& canvas;
    const dgui::Context& dguiContext;
    const Desc& desc;
    DrawResult result;
    ui_runtime::LayoutScale scale;
    std::optional<ContextMenuSession> menuRequest{};
    bool filterMenuRequested = false;
    bool filterMenuOpen = false;
    bool renameFieldDrawn = false;
    std::vector<SourceTreeRow> sourceTreeRows{};
    std::span<const std::size_t> contentFolders{};
    const ChildAssetIndex* childAssets = nullptr;
};

constexpr float kToolbarHeight = 29.0F;

constexpr float kScrollbarWidth = 11.0F;

constexpr std::string_view kFilterMenuPopupId = "editor.asset_browser.filter.popup";

constexpr std::string_view kAddMenuPopupId = "editor.asset_browser.add.popup";

constexpr std::string_view kAssetContextPopupId = "editor.asset_browser.asset_context_menu";

constexpr std::string_view kFolderContextPopupId = "editor.asset_browser.folder_context_menu";

constexpr std::string_view kContentContextPopupId = "editor.asset_browser.content_context_menu";

constexpr std::string_view kRenameFieldId = "editor.asset_browser.rename";

[[nodiscard]] inline auto Min(const Rect& rect) noexcept -> dgui::Vec2 {
    return {.x = rect.x, .y = rect.y};
}

[[nodiscard]] inline auto Max(const Rect& rect) noexcept -> dgui::Vec2 {
    return {.x = rect.x + rect.width, .y = rect.y + rect.height};
}

[[nodiscard]] inline auto ToRect(const dgui::Rect& rect) noexcept -> Rect {
    return {.x = rect.min.x, .y = rect.min.y, .width = rect.Width(), .height = rect.Height()};
}

[[nodiscard]] inline auto ToDguiRect(const Rect& rect) noexcept -> dgui::Rect {
    return {.min = Min(rect), .max = Max(rect)};
}

[[nodiscard]] inline auto Scaled(const DrawContext& context, float value) noexcept -> float {
    return value * context.scale.Value();
}

[[nodiscard]] inline auto Contains(const Rect& rect, dgui::Vec2 point) noexcept -> bool {
    return point.x >= rect.x && point.x < rect.x + rect.width && point.y >= rect.y &&
           point.y < rect.y + rect.height;
}

void RequestContextMenu(DrawContext& context, ContextMenuKind kind, RenamePresentation presentation,
                        std::string target);
[[nodiscard]] auto Fill(DrawContext& context, const Rect& rect, dgui::Color color,
                        float rounding = 0.0F) -> Result<void>;
[[nodiscard]] auto Stroke(DrawContext& context, const Rect& rect, dgui::Color color,
                          float rounding = 0.0F, float thickness = 1.0F) -> Result<void>;
[[nodiscard]] auto HorizontalLine(DrawContext& context, float x0, float x1, float y,
                                  dgui::Color color, float thickness = 1.0F) -> Result<void>;
[[nodiscard]] auto VerticalLine(DrawContext& context, float x, float y0, float y1,
                                dgui::Color color, float thickness = 1.0F) -> Result<void>;
[[nodiscard]] auto Measure(DrawContext& context, const ui_theme::FontBinding& font,
                           std::string_view text) -> Result<dgui::Vec2>;
[[nodiscard]] auto Text(DrawContext& context, const ui_theme::FontBinding& font,
                        dgui::Vec2 position, std::string_view text, dgui::Color color)
    -> Result<void>;
[[nodiscard]] auto TextVerticalCenter(DrawContext& context, const ui_theme::FontBinding& font,
                                      const Rect& rect, std::string_view text, dgui::Color color,
                                      float leftInset) -> Result<void>;
[[nodiscard]] auto Hit(DrawContext& context, std::string_view id, const Rect& rect,
                       bool disabled = false, bool allowOverlap = false)
    -> Result<dgui::InteractionResult>;
[[nodiscard]] auto Icon(DrawContext& context, ui_theme::EditorIconRole role, const Rect& rect,
                        dgui::Color tint) -> Result<void>;
[[nodiscard]] auto FolderAllowsContentCommands(const Model& model,
                                               std::string_view stableId) noexcept -> bool;
[[nodiscard]] auto CurrentFolderAllowsContentCommands(const Model& model) noexcept -> bool;
[[nodiscard]] auto CurrentFolderIndex(const Model& model) -> Result<std::size_t>;
[[nodiscard]] auto DrawAddMenu(DrawContext& context, const Rect& trigger, bool openRequested)
    -> Result<void>;
[[nodiscard]] auto DrawToolbar(DrawContext& context, const Rect& toolbar) -> Result<void>;
[[nodiscard]] auto FindChildAssetIndices(const ChildAssetIndex& children,
                                         std::string_view parentStableId)
    -> std::span<const std::size_t>;
[[nodiscard]] auto BuildSourceTreeRows(const Model& model,
                                       std::span<const std::size_t> visibleFolders,
                                       const ChildAssetIndex& childAssets)
    -> std::vector<SourceTreeRow>;
[[nodiscard]] auto DrawRowBackground(DrawContext& context, const Rect& row, bool selected,
                                     bool hovered, float rounding = 0.0F,
                                     float accentRounding = 0.0F) -> Result<void>;
[[nodiscard]] auto DrawSourceTree(DrawContext& context, const Rect& tree,
                                  std::span<const std::size_t> visibleAssets) -> Result<void>;
[[nodiscard]] auto DrawRenameField(DrawContext& context, const Rect& rect, std::string_view itemId,
                                   const ui_theme::FontBinding& font, bool ownsEditor)
    -> Result<void>;
[[nodiscard]] auto DrawFolderContextMenu(DrawContext& context) -> Result<void>;
[[nodiscard]] auto DrawContentContextMenu(DrawContext& context) -> Result<void>;
[[nodiscard]] auto DrawAssetContextMenu(DrawContext& context) -> Result<void>;
[[nodiscard]] auto IsUnfiltered(const Model& model) noexcept -> bool;
[[nodiscard]] auto DrawContent(DrawContext& context, const Rect& content,
                               std::span<const std::size_t> assets) -> Result<void>;
[[nodiscard]] auto DrawFilterMenu(DrawContext& parent, const Rect& toolbar) -> Result<void>;

} // namespace duct::editor::asset_browser
