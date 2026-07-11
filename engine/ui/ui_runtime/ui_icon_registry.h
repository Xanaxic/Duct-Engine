#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace duct::ui_runtime {

struct UiIconUvRect {
    float u0 = 0.0F;
    float v0 = 0.0F;
    float u1 = 0.0F;
    float v1 = 0.0F;
};

struct UiIconAtlasDesc {
    UiTextureHandle texture{};
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct UiIconPixelRect {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct UiIconManifestEntry {
    ui_theme::EditorIconRole role = ui_theme::EditorIconRole::DuctLogo;
    std::uint32_t atlasIndex = 0;
    UiIconPixelRect rect{};
    float scale = 1.0F;
};

struct UiIconManifestDesc {
    const UiIconManifestEntry* entries = nullptr;
    std::size_t entryCount = 0;
    std::size_t atlasCount = 0;
};

struct UiIconDesc {
    UiTextureHandle texture{};
    UiIconUvRect uv{};
    std::uint32_t pixelWidth = 0;
    std::uint32_t pixelHeight = 0;
};

[[nodiscard]] auto ValidateIconManifest(std::span<const UiIconAtlasDesc> atlases,
                                        const UiIconManifestDesc& manifest) -> Result<void>;

class UiIconRegistry {
  public:
    UiIconRegistry() = default;

    [[nodiscard]] auto ApplyAtlas(const UiIconAtlasDesc& atlas, const UiIconManifestDesc& manifest)
        -> Result<void>;
    [[nodiscard]] auto ApplyAtlases(std::span<const UiIconAtlasDesc> atlases,
                                    const UiIconManifestDesc& manifest) -> Result<void>;
    [[nodiscard]] auto IsInitialized() const noexcept -> bool;
    [[nodiscard]] auto AtlasInfo(std::size_t atlasIndex = 0) const -> Result<UiIconAtlasDesc>;
    [[nodiscard]] auto Icon(ui_theme::EditorIconRole role) const -> Result<UiIconDesc>;
    [[nodiscard]] auto Icon(ui_theme::EditorIconRole role, float framebufferScale) const
        -> Result<UiIconDesc>;

  private:
    struct UiIconVariantDesc {
        float scale = 1.0F;
        UiIconDesc icon{};
    };

    bool hasValue_ = false;
    std::vector<UiIconAtlasDesc> atlases_{};
    std::array<std::vector<UiIconVariantDesc>, ui_theme::kEditorIconRoleCount> iconVariants_{};
};

} // namespace duct::ui_runtime
