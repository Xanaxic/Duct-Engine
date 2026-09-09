#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/imgui_backend/imgui_font_assets.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

struct ImFont;
struct ImGuiContext;

namespace duct::imgui_backend {

struct ImGuiFontRegistryEntry {
    std::string family;
    std::string style;
    float sizePx = 13.0F;
    ui_theme::FontHandle handle{};
    ImFont* font = nullptr;
};

class ImGuiFontRegistry final : public ui_theme::IFontResolver {
  public:
    [[nodiscard]] auto AddFontAssets(ImGuiContext* ctx, std::span<const FontAssetDesc> fonts)
        -> Result<void>;
    [[nodiscard]] auto ResolveFont(const ui_theme::FontSpec& spec)
        -> Result<ui_theme::FontBinding> override;

    void Clear() noexcept;

  private:
    struct SlotState {
        std::uint32_t generation = 1;
        bool occupied = false;
    };

    [[nodiscard]] auto AcquireSlot() -> Result<ui_theme::FontHandle>;
    void ReleaseSlot(ui_theme::FontHandle handle) noexcept;

    std::vector<ImGuiFontRegistryEntry> entries_;
    std::vector<SlotState> slots_;
};

} // namespace duct::imgui_backend
