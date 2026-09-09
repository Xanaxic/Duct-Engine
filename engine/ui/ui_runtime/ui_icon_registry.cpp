#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace duct::ui_runtime {

namespace {

[[nodiscard]] auto IsRoleInRange(ui_theme::EditorIconRole role) noexcept -> bool {
    const auto index = static_cast<std::size_t>(role);
    return index < ui_theme::kEditorIconRoleCount;
}

[[nodiscard]] auto RectFitsAtlas(const IconPixelRect& rect, const IconAtlasDesc& atlas) noexcept
    -> bool {
    return rect.width > 0 && rect.height > 0 && rect.x <= atlas.width && rect.y <= atlas.height &&
           rect.width <= atlas.width - rect.x && rect.height <= atlas.height - rect.y;
}

} // namespace

auto IconRegistry::ApplyAtlas(const IconAtlasDesc& atlas, const IconManifestDesc& manifest)
    -> Result<void> {
    const std::array<IconAtlasDesc, 1> atlases{atlas};
    return ApplyAtlases(atlases, manifest);
}

auto ValidateIconManifest(std::span<const IconAtlasDesc> atlases,
                          const IconManifestDesc& manifest) -> Result<void> {
    if (atlases.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UiIconRegistry requires at least one atlas",
                                 duct::ErrorSubsystem::Editor);
    }
    if (manifest.entries == nullptr || manifest.entryCount == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UiIconRegistry requires a non-empty icon manifest",
                                 duct::ErrorSubsystem::Editor);
    }
    if (manifest.entryCount < ui_theme::kEditorIconRoleCount) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "UiIconRegistry manifest must contain at least one entry per EditorIconRole",
            duct::ErrorSubsystem::Editor);
    }
    if (manifest.atlasCount != atlases.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UiIconRegistry manifest atlas count does not match atlases",
                                 duct::ErrorSubsystem::Editor);
    }

    for (const IconAtlasDesc& atlas : atlases) {
        if (!atlas.texture.IsValid()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiIconRegistry requires a non-zero atlas texture id",
                                     duct::ErrorSubsystem::Editor);
        }
        if (atlas.width == 0 || atlas.height == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiIconRegistry requires a non-empty atlas size",
                                     duct::ErrorSubsystem::Editor);
        }
    }

    std::array<std::vector<float>, ui_theme::kEditorIconRoleCount> mappedScales{};

    for (std::size_t i = 0; i < manifest.entryCount; ++i) {
        const IconManifestEntry& entry = manifest.entries[i];
        if (!IsRoleInRange(entry.role)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiIconRegistry manifest contains out-of-range role",
                                     duct::ErrorSubsystem::Editor);
        }

        const auto roleIndex = static_cast<std::size_t>(entry.role);
        if (!std::isfinite(entry.scale) || entry.scale <= 0.0F || entry.scale > 8.0F) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiIconRegistry manifest contains invalid variant scale",
                                     duct::ErrorSubsystem::Editor);
        }
        const auto& scales = mappedScales[roleIndex];
        if (std::find(scales.begin(), scales.end(), entry.scale) != scales.end()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiIconRegistry manifest contains duplicate role scale",
                                     duct::ErrorSubsystem::Editor);
        }
        if (entry.atlasIndex >= atlases.size()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiIconRegistry manifest atlas index out of range",
                                     duct::ErrorSubsystem::Editor);
        }

        const IconAtlasDesc& atlas = atlases[entry.atlasIndex];
        if (!RectFitsAtlas(entry.rect, atlas)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiIconRegistry manifest rect exceeds atlas bounds",
                                     duct::ErrorSubsystem::Editor);
        }

        mappedScales[roleIndex].push_back(entry.scale);
    }

    for (const auto& scales : mappedScales) {
        if (scales.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiIconRegistry manifest does not map every icon role",
                                     duct::ErrorSubsystem::Editor);
        }
    }

    return Result<void>::Ok();
}

auto IconRegistry::ApplyAtlases(std::span<const IconAtlasDesc> atlases,
                                  const IconManifestDesc& manifest) -> Result<void> {
    auto validated = ValidateIconManifest(atlases, manifest);
    if (validated.IsErr()) {
        return validated;
    }

    std::array<std::vector<IconVariantDesc>, ui_theme::kEditorIconRoleCount> mappedVariants{};
    for (std::size_t i = 0; i < manifest.entryCount; ++i) {
        const IconManifestEntry& entry = manifest.entries[i];
        const IconAtlasDesc& atlas = atlases[entry.atlasIndex];
        const float atlasWidth = static_cast<float>(atlas.width);
        const float atlasHeight = static_cast<float>(atlas.height);
        mappedVariants[static_cast<std::size_t>(entry.role)].push_back(IconVariantDesc{
            .scale = entry.scale,
            .icon =
                IconDesc{
                    .texture = atlas.texture,
                    .uv =
                        IconUvRect{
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
                  [](const IconVariantDesc& lhs, const IconVariantDesc& rhs) {
                      return lhs.scale < rhs.scale;
                  });
    }

    atlases_.assign(atlases.begin(), atlases.end());
    iconVariants_ = std::move(mappedVariants);
    hasValue_ = true;
    return Result<void>::Ok();
}

auto IconRegistry::IsInitialized() const noexcept -> bool {
    return hasValue_;
}

auto IconRegistry::AtlasInfo(std::size_t atlasIndex) const -> Result<IconAtlasDesc> {
    if (!hasValue_) {
        return Result<IconAtlasDesc>::Err(ErrorCode::NotInitialized,
                                            "UiIconRegistry is not initialized",
                                            duct::ErrorSubsystem::Editor);
    }
    if (atlasIndex >= atlases_.size()) {
        return Result<IconAtlasDesc>::Err(ErrorCode::InvalidData,
                                            "UiIconRegistry atlas index out of range",
                                            duct::ErrorSubsystem::Editor);
    }
    return Result<IconAtlasDesc>::Ok(atlases_[atlasIndex]);
}

auto IconRegistry::Icon(ui_theme::EditorIconRole role) const -> Result<IconDesc> {
    return Icon(role, 1.0F);
}

auto IconRegistry::Icon(ui_theme::EditorIconRole role, float rasterScale) const
    -> Result<IconDesc> {
    if (!hasValue_) {
        return Result<IconDesc>::Err(ErrorCode::InvalidData, "UiIconRegistry is empty",
                                       duct::ErrorSubsystem::Editor);
    }
    if (!std::isfinite(rasterScale) || rasterScale <= 0.0F) {
        return Result<IconDesc>::Err(ErrorCode::InvalidData,
                                       "UiIconRegistry: raster scale must be positive",
                                       duct::ErrorSubsystem::Editor);
    }

    const auto index = static_cast<std::size_t>(role);
    if (index >= iconVariants_.size()) {
        return Result<IconDesc>::Err(ErrorCode::InvalidData,
                                       "UiIconRegistry: icon role out of range",
                                       duct::ErrorSubsystem::Editor);
    }

    const auto& variants = iconVariants_[index];
    if (variants.empty()) {
        return Result<IconDesc>::Err(ErrorCode::InvalidData,
                                       "UiIconRegistry: icon role is unmapped",
                                       duct::ErrorSubsystem::Editor);
    }

    const auto selected =
        std::lower_bound(variants.begin(), variants.end(), rasterScale,
                         [](const IconVariantDesc& variant, float requestedScale) {
                             return variant.scale < requestedScale;
                         });
    const IconDesc icon =
        (selected != variants.end() ? selected : std::prev(variants.end()))->icon;
    if (!icon.texture.IsValid() || icon.pixelWidth == 0 || icon.pixelHeight == 0) {
        return Result<IconDesc>::Err(ErrorCode::InvalidData,
                                       "UiIconRegistry: icon role is unmapped",
                                       duct::ErrorSubsystem::Editor);
    }

    return Result<IconDesc>::Ok(icon);
}

} // namespace duct::ui_runtime
