#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/imgui_theme/imgui_theme.h"

#include <filesystem>
#include <span>
#include <string>
#include <vector>

struct ImFont;
struct ImGuiContext;

namespace duct::imgui_backend {

struct ImGuiFontAssetDesc {
    std::string family;
    std::string style;
    std::filesystem::path path;
    float sizePx = 13.0F;
};

struct ImGuiFontRegistryEntry {
    std::string family;
    std::string style;
    float sizePx = 13.0F;
    ImFont* font = nullptr;
};

class ImGuiFontRegistry final : public imgui_theme::IEditorFontResolver {
  public:
    [[nodiscard]] auto AddFontAssets(ImGuiContext* ctx, std::span<const ImGuiFontAssetDesc> fonts)
        -> Result<void>;
    [[nodiscard]] auto ResolveFont(const imgui_theme::EditorFontSpec& spec)
        -> Result<imgui_theme::EditorFontBinding> override;

    void Clear() noexcept;

  private:
    std::vector<ImGuiFontRegistryEntry> entries_;
};

} // namespace duct::imgui_backend
