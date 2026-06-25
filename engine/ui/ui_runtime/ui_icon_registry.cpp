#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include "engine/core/error/error_code.h"

#include <string>

namespace duct::ui_runtime {

namespace {

constexpr std::uint32_t kAtlasColumns = 4;
constexpr std::uint32_t kAtlasRows = 3;

// Stable raster atlas ABI: EditorIconRole ordinal order maps directly to
// row-major cells in the 4x3 atlas PNG. Any role count or atlas layout change
// must update the asset standard, provenance, and tests in the same batch.
static_assert(kAtlasColumns * kAtlasRows == imgui_theme::kEditorIconRoleCount,
              "EditorIconRole count must match the 4x3 raster atlas grid");

} // namespace

auto UiIconRegistry::ApplyAtlas(const UiIconAtlasDesc& atlas) -> Result<void> {
    if (atlas.textureId == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UiIconRegistry requires a non-zero atlas texture id");
    }
    if (atlas.width == 0 || atlas.height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UiIconRegistry requires a non-empty atlas size");
    }
    if ((atlas.width % kAtlasColumns) != 0 || (atlas.height % kAtlasRows) != 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UiIconRegistry atlas size must be divisible by 4x3");
    }

    const std::uint32_t cellWidth = atlas.width / kAtlasColumns;
    const std::uint32_t cellHeight = atlas.height / kAtlasRows;

    for (std::size_t i = 0; i < icons_.size(); ++i) {
        const std::uint32_t col = static_cast<std::uint32_t>(i % kAtlasColumns);
        const std::uint32_t row = static_cast<std::uint32_t>(i / kAtlasColumns);
        if (row >= kAtlasRows) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UiIconRegistry role table exceeds atlas grid");
        }

        const float u0 = static_cast<float>(col * cellWidth) / static_cast<float>(atlas.width);
        const float v0 = static_cast<float>(row * cellHeight) / static_cast<float>(atlas.height);
        const float u1 =
            static_cast<float>((col + 1U) * cellWidth) / static_cast<float>(atlas.width);
        const float v1 =
            static_cast<float>((row + 1U) * cellHeight) / static_cast<float>(atlas.height);

        icons_[i] = UiIconDesc{
            .textureId = atlas.textureId,
            .uv = UiIconUvRect{.u0 = u0, .v0 = v0, .u1 = u1, .v1 = v1},
            .pixelWidth = cellWidth,
            .pixelHeight = cellHeight,
        };
    }

    hasValue_ = true;
    return Result<void>::Ok();
}

auto UiIconRegistry::Icon(imgui_theme::EditorIconRole role) const -> Result<UiIconDesc> {
    if (!hasValue_) {
        return Result<UiIconDesc>::Err(ErrorCode::InvalidData, "UiIconRegistry is empty");
    }

    const auto index = static_cast<std::size_t>(role);
    if (index >= icons_.size()) {
        return Result<UiIconDesc>::Err(ErrorCode::InvalidData,
                                       "UiIconRegistry: icon role out of range");
    }

    const UiIconDesc icon = icons_[index];
    if (icon.textureId == 0 || icon.pixelWidth == 0 || icon.pixelHeight == 0) {
        return Result<UiIconDesc>::Err(ErrorCode::InvalidData,
                                       "UiIconRegistry: icon role is unmapped");
    }

    return Result<UiIconDesc>::Ok(icon);
}

} // namespace duct::ui_runtime
