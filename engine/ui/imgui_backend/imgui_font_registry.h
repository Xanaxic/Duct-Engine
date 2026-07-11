#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/imgui_backend/imgui_font_assets.h"
#include "engine/ui/ui_theme/ui_theme.h"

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
    ImFont* font = nullptr;
};

class ImGuiFontRegistry final : public ui_theme::IUiFontResolver {
  public:
    [[nodiscard]] auto AddFontAssets(ImGuiContext* ctx, std::span<const UiFontAssetDesc> fonts)
        -> Result<void>;
    [[nodiscard]] auto ResolveFont(const ui_theme::UiFontSpec& spec)
        -> Result<ui_theme::UiFontBinding> override;

    void Clear() noexcept;

  private:
    std::vector<ImGuiFontRegistryEntry> entries_;
};

} // namespace duct::imgui_backend
