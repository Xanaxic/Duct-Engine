#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"

#include <array>
#include <cstdint>

namespace duct::ui_runtime {

struct UiIconUvRect {
    float u0 = 0.0F;
    float v0 = 0.0F;
    float u1 = 0.0F;
    float v1 = 0.0F;
};

struct UiIconAtlasDesc {
    std::uint64_t textureId = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct UiIconDesc {
    std::uint64_t textureId = 0;
    UiIconUvRect uv{};
    std::uint32_t pixelWidth = 0;
    std::uint32_t pixelHeight = 0;
};

class UiIconRegistry {
  public:
    UiIconRegistry() = default;

    [[nodiscard]] auto ApplyAtlas(const UiIconAtlasDesc& atlas) -> Result<void>;
    [[nodiscard]] auto Icon(imgui_theme::EditorIconRole role) const -> Result<UiIconDesc>;

  private:
    bool hasValue_ = false;
    std::array<UiIconDesc, imgui_theme::kEditorIconRoleCount> icons_{};
};

} // namespace duct::ui_runtime
