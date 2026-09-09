#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace duct::ui_runtime {

struct IconUvRect {
    float u0 = 0.0F;
    float v0 = 0.0F;
    float u1 = 0.0F;
    float v1 = 0.0F;
};

struct IconAtlasDesc {
    UiTextureHandle texture{};
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct IconPixelRect {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct IconManifestEntry {
    ui_theme::EditorIconRole role = ui_theme::EditorIconRole::DuctLogo;
    std::uint32_t atlasIndex = 0;
    IconPixelRect rect{};
    float scale = 1.0F;
};

struct IconManifestDesc {
    const IconManifestEntry* entries = nullptr;
    std::size_t entryCount = 0;
    std::size_t atlasCount = 0;
};

struct IconDesc {
    UiTextureHandle texture{};
    IconUvRect uv{};
    std::uint32_t pixelWidth = 0;
    std::uint32_t pixelHeight = 0;
};

[[nodiscard]] auto ValidateIconManifest(std::span<const IconAtlasDesc> atlases,
                                        const IconManifestDesc& manifest) -> Result<void>;

class IconRegistry {
  public:
    IconRegistry() = default;

    [[nodiscard]] auto ApplyAtlas(const IconAtlasDesc& atlas, const IconManifestDesc& manifest)
        -> Result<void>;
    [[nodiscard]] auto ApplyAtlases(std::span<const IconAtlasDesc> atlases,
                                    const IconManifestDesc& manifest) -> Result<void>;
    [[nodiscard]] auto IsInitialized() const noexcept -> bool;
    [[nodiscard]] auto AtlasInfo(std::size_t atlasIndex = 0) const -> Result<IconAtlasDesc>;
    [[nodiscard]] auto Icon(ui_theme::EditorIconRole role) const -> Result<IconDesc>;
    [[nodiscard]] auto Icon(ui_theme::EditorIconRole role, float rasterScale) const
        -> Result<IconDesc>;

  private:
    struct IconVariantDesc {
        float scale = 1.0F;
        IconDesc icon{};
    };

    bool hasValue_ = false;
    std::vector<IconAtlasDesc> atlases_{};
    std::array<std::vector<IconVariantDesc>, ui_theme::kEditorIconRoleCount> iconVariants_{};
};

} // namespace duct::ui_runtime
