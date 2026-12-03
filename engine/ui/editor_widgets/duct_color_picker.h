#pragma once

#include "engine/core/math/vec3.h"
#include "engine/ui/dgui/dgui_canvas.h"

#include <string>

namespace duct::editor_widgets {

// Visual session state only; the property owner owns preview rollback and Undo.
struct ColorPickerState {
    std::string popupId;
    math::float3 original{};
    float hue = 0;
    float saturation = 0;
};

struct ColorPickerDesc {
    dgui::Id id{};
    dgui::Rect rect{};
    math::float3 value{}; // Linear RGB; positive HDR values are preserved.
    bool editing = false;
    bool disabled = false;
    std::uint64_t inputGeneration = 0;
    bool showReadout = false;
};

struct ColorPickerResult {
    math::float3 value{};
    bool began = false;
    bool changed = false;
    bool applied = false;
    bool cancelled = false;
    bool visible = false;
};

// An HDR swatch shows chromaticity at a displayable exposure; authored RGB is unchanged.
[[nodiscard]] auto ColorPreview(math::float3 linearRgb) noexcept -> dgui::Color;

[[nodiscard]] auto ColorPicker(const dgui::Context& context, dgui::Canvas& canvas,
                               const ColorPickerDesc& desc, ColorPickerState& state)
    -> Result<ColorPickerResult>;

} // namespace duct::editor_widgets
