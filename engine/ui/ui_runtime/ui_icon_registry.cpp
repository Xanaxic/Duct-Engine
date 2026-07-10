#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace duct::ui_runtime {

namespace {

[[nodiscard]] auto IsRoleInRange(imgui_theme::EditorIconRole role) noexcept -> bool {
    const auto index = static_cast<std::size_t>(role);
    return index < imgui_theme::kEditorIconRoleCount;
}

[[nodiscard]] auto RectFitsAtlas(const UiIconPixelRect& rect, const UiIconAtlasDesc& atlas) noexcept
    -> bool {
    return rect.width > 0 && rect.height > 0 && rect.x <= atlas.width && rect.y <= atlas.height &&
           rect.width <= atlas.width - rect.x && rect.height <= atlas.height - rect.y;
}

} // namespace

auto UiIconRegistry::ApplyAtlas(const UiIconAtlasDesc& atlas, const UiIconManifestDesc& manifest)
    -> Result<void> {
    const std::array<UiIconAtlasDesc, 1> atlases{atlas};
    return ApplyAtlases(atlases, manifest);
}

auto ValidateIconManifest(std::span<const UiIconAtlasDesc> atlases,
                          const UiIconManifestDesc& manifest) -> Result<void> {
    if (atlases.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UiIconRegistry requires at least one atlas");
    }
    if (manifest.entries == nullptr || manifest.entryCount == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UiIconRegistry requires a non-empty icon manifest");
    }
    if (manifest.entryCount < imgui_theme::kEditorIconRoleCount) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "UiIconRegistry manifest must contain at least one entry per EditorIconRole");
    }
    if (manifest.atlasCount != atlases.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UiIconRegistry manifest atlas count does not match atlases");
    }

    for (const UiIconAtlasDesc& atlas : atlases) {
        if (atlas.textureId == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiIconRegistry requires a non-zero atlas texture id");
        }
        if (atlas.width == 0 || atlas.height == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiIconRegistry requires a non-empty atlas size");
        }
    }

    std::array<std::vector<float>, imgui_theme::kEditorIconRoleCount> mappedScales{};

    for (std::size_t i = 0; i < manifest.entryCount; ++i) {
        const UiIconManifestEntry& entry = manifest.entries[i];
        if (!IsRoleInRange(entry.role)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiIconRegistry manifest contains out-of-range role");
        }

        const auto roleIndex = static_cast<std::size_t>(entry.role);
        if (!std::isfinite(entry.scale) || entry.scale <= 0.0F || entry.scale > 8.0F) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiIconRegistry manifest contains invalid variant scale");
        }
        const auto& scales = mappedScales[roleIndex];
        if (std::find(scales.begin(), scales.end(), entry.scale) != scales.end()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiIconRegistry manifest contains duplicate role scale");
        }
        if (entry.atlasIndex >= atlases.size()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiIconRegistry manifest atlas index out of range");
        }

        const UiIconAtlasDesc& atlas = atlases[entry.atlasIndex];
        if (!RectFitsAtlas(entry.rect, atlas)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiIconRegistry manifest rect exceeds atlas bounds");
        }

        mappedScales[roleIndex].push_back(entry.scale);
    }

    for (const auto& scales : mappedScales) {
        if (scales.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiIconRegistry manifest does not map every icon role");
        }
    }

    return Result<void>::Ok();
}

auto UiIconRegistry::ApplyAtlases(std::span<const UiIconAtlasDesc> atlases,
                                  const UiIconManifestDesc& manifest) -> Result<void> {
    auto validated = ValidateIconManifest(atlases, manifest);
    if (validated.IsErr()) {
        return validated;
    }

    std::array<std::vector<UiIconVariantDesc>, imgui_theme::kEditorIconRoleCount> mappedVariants{};
    for (std::size_t i = 0; i < manifest.entryCount; ++i) {
        const UiIconManifestEntry& entry = manifest.entries[i];
        const UiIconAtlasDesc& atlas = atlases[entry.atlasIndex];
        const float atlasWidth = static_cast<float>(atlas.width);
        const float atlasHeight = static_cast<float>(atlas.height);
        mappedVariants[static_cast<std::size_t>(entry.role)].push_back(UiIconVariantDesc{
            .scale = entry.scale,
            .icon =
                UiIconDesc{
                    .textureId = atlas.textureId,
                    .uv =
                        UiIconUvRect{
                            .u0 = static_cast<float>(entry.rect.x) / atlasWidth,
                            .v0 = static_cast<float>(entry.rect.y) / atlasHeight,
                            .u1 = static_cast<float>(entry.rect.x + entry.rect.width) / atlasWidth,
                            .v1 =
                                static_cast<float>(entry.rect.y + entry.rect.height) / atlasHeight,
                        },
                    .pixelWidth = entry.rect.width,
                    .pixelHeight = entry.rect.height,
                },
        });
    }

    for (auto& variants : mappedVariants) {
        std::sort(variants.begin(), variants.end(),
                  [](const UiIconVariantDesc& lhs, const UiIconVariantDesc& rhs) {
                      return lhs.scale < rhs.scale;
                  });
    }

    atlases_.assign(atlases.begin(), atlases.end());
    iconVariants_ = std::move(mappedVariants);
    hasValue_ = true;
    return Result<void>::Ok();
}

auto UiIconRegistry::IsInitialized() const noexcept -> bool {
    return hasValue_;
}

auto UiIconRegistry::AtlasInfo(std::size_t atlasIndex) const -> Result<UiIconAtlasDesc> {
    if (!hasValue_) {
        return Result<UiIconAtlasDesc>::Err(ErrorCode::InvalidData,
                                            "UiIconRegistry is not initialized");
    }
    if (atlasIndex >= atlases_.size()) {
        return Result<UiIconAtlasDesc>::Err(ErrorCode::InvalidData,
                                            "UiIconRegistry atlas index out of range");
    }
    return Result<UiIconAtlasDesc>::Ok(atlases_[atlasIndex]);
}

auto UiIconRegistry::Icon(imgui_theme::EditorIconRole role) const -> Result<UiIconDesc> {
    return Icon(role, 1.0F);
}

auto UiIconRegistry::Icon(imgui_theme::EditorIconRole role, float framebufferScale) const
    -> Result<UiIconDesc> {
    if (!hasValue_) {
        return Result<UiIconDesc>::Err(ErrorCode::InvalidData, "UiIconRegistry is empty");
    }
    if (!std::isfinite(framebufferScale) || framebufferScale <= 0.0F) {
        return Result<UiIconDesc>::Err(ErrorCode::InvalidData,
                                       "UiIconRegistry: framebuffer scale must be positive");
    }

    const auto index = static_cast<std::size_t>(role);
    if (index >= iconVariants_.size()) {
        return Result<UiIconDesc>::Err(ErrorCode::InvalidData,
                                       "UiIconRegistry: icon role out of range");
    }

    const auto& variants = iconVariants_[index];
    if (variants.empty()) {
        return Result<UiIconDesc>::Err(ErrorCode::InvalidData,
                                       "UiIconRegistry: icon role is unmapped");
    }

    const auto selected =
        std::lower_bound(variants.begin(), variants.end(), framebufferScale,
                         [](const UiIconVariantDesc& variant, float requestedScale) {
                             return variant.scale < requestedScale;
                         });
    const UiIconDesc icon =
        (selected != variants.end() ? selected : std::prev(variants.end()))->icon;
    if (icon.textureId == 0 || icon.pixelWidth == 0 || icon.pixelHeight == 0) {
        return Result<UiIconDesc>::Err(ErrorCode::InvalidData,
                                       "UiIconRegistry: icon role is unmapped");
    }

    return Result<UiIconDesc>::Ok(icon);
}

} // namespace duct::ui_runtime
