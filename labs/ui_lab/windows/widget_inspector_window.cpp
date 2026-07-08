#include "labs/ui_lab/windows/widget_inspector_window.h"

#include "engine/core/log/log.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"
#include "labs/ui_lab/windows/widget_inspector_persist.h"

#include <imgui.h>

#include <array>
#include <cstddef>
#include <cstdio>
#include <string>

namespace duct::ui_lab {

namespace {

constexpr log::Category kLogCategory{"UiLabWidgetInspector"};

namespace it = duct::imgui_theme;
using R = it::EditorColorRole;

struct ColorRow {
    R role;
    const char* label;
};

// Roles that actually drive the self-drawn showcase widgets (via dgui_style.cpp).
constexpr std::array<ColorRow, 8> kSurfaceRows{{
    {R::WindowBg, "Window bg"},
    {R::PanelBg, "Panel bg"},
    {R::PanelBgAlt, "Panel bg alt (card)"},
    {R::Header, "Header (raised)"},
    {R::HeaderHovered, "Card hover"},
    {R::HeaderActive, "Card selected"},
    {R::ViewportBg, "Inset (badge)"},
    {R::PopupBg, "Overlay"},
}};

constexpr std::array<ColorRow, 3> kTextRows{{
    {R::TextPrimary, "Text primary"},
    {R::TextSecondary, "Text secondary / muted"},
    {R::TextDisabled, "Text disabled"},
}};

constexpr std::array<ColorRow, 7> kAccentRows{{
    {R::Border, "Border (subtle)"},
    {R::BorderStrong, "Border strong"},
    {R::Accent, "Accent (selection / star)"},
    {R::Success, "Success"},
    {R::Warning, "Warning"},
    {R::Error, "Error"},
    {R::Info, "Info (tech tag)"},
}};

// Everything not mapped into the self-drawn widget palette; collapsed by default.
constexpr std::array<ColorRow, 19> kOtherRows{{
    {R::Tab, "Tab"},
    {R::TabHovered, "Tab hovered"},
    {R::TabActive, "Tab active"},
    {R::AccentHovered, "Accent hovered"},
    {R::AccentActive, "Accent active"},
    {R::WarningHovered, "Warning hovered"},
    {R::WarningActive, "Warning active"},
    {R::ErrorHovered, "Error hovered"},
    {R::ErrorActive, "Error active"},
    {R::SuccessHovered, "Success hovered"},
    {R::SuccessActive, "Success active"},
    {R::GridMinor, "Grid minor"},
    {R::GridMajor, "Grid major"},
    {R::GizmoX, "Gizmo X"},
    {R::GizmoY, "Gizmo Y"},
    {R::GizmoZ, "Gizmo Z"},
    {R::SelectionOutline, "Selection outline"},
    {R::InfoHovered, "Info hovered"},
    {R::InfoActive, "Info active"},
}};

struct SpacingRow {
    it::EditorSpacingRole role;
    const char* label;
};
constexpr std::array<SpacingRow, 5> kSpacingRows{{
    {it::EditorSpacingRole::PanelPadding, "Panel padding"},
    {it::EditorSpacingRole::ItemSpacing, "Item spacing"},
    {it::EditorSpacingRole::ToolbarPadding, "Toolbar padding"},
    {it::EditorSpacingRole::InspectorRowHeight, "Row height"},
    {it::EditorSpacingRole::DockTabPadding, "Dock tab padding"},
}};

void ApplyWindowPlacement(const UiLabAppState& state) {
    if (state.resetWindowLayout) {
        ImGui::SetNextWindowPos(ImVec2{8.0F, 16.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{324.0F, 660.0F}, ImGuiCond_Always);
        return;
    }
    ImGui::SetNextWindowSize(ImVec2{324.0F, 660.0F}, ImGuiCond_FirstUseEver);
}

// Draw one sRGB color row. Reads the linear draft value, presents it in sRGB, and
// writes the edited value back as linear. Returns true if the edit just finished
// (for debounced save).
[[nodiscard]] auto DrawColorRow(UiLabWidgetInspectorState& insp, const ColorRow& row) -> bool {
    const std::size_t idx = static_cast<std::size_t>(row.role);
    const math::float4 srgb = LinearToSrgb(insp.draftSource.colors[idx]);
    float rgba[4] = {srgb.x, srgb.y, srgb.z, srgb.w};
    if (ImGui::ColorEdit4(row.label, rgba,
                          ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreview)) {
        insp.draftSource.colors[idx] =
            SrgbToLinear(math::float4{rgba[0], rgba[1], rgba[2], rgba[3]});
    }
    return ImGui::IsItemDeactivatedAfterEdit();
}

[[nodiscard]] auto DrawColorGroup(UiLabWidgetInspectorState& insp, const char* header,
                                  const ColorRow* rows, std::size_t count, bool defaultOpen)
    -> bool {
    bool edited = false;
    if (ImGui::CollapsingHeader(header, defaultOpen ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
        for (std::size_t i = 0; i < count; ++i) {
            edited = DrawColorRow(insp, rows[i]) || edited;
        }
    }
    return edited;
}

[[nodiscard]] auto DrawSlider(const char* label, float& value, float min, float max) -> bool {
    ImGui::SliderFloat(label, &value, min, max, "%.3f");
    return ImGui::IsItemDeactivatedAfterEdit();
}

} // namespace

void DrawWidgetInspectorWindow(UiLabAppState& state) {
    if (!state.windows.widgetInspector) {
        return;
    }
    ApplyWindowPlacement(state);
    if (!ImGui::Begin("Widget Inspector", &state.windows.widgetInspector)) {
        ImGui::End();
        return;
    }

    UiLabWidgetInspectorState& insp = state.inspector;
    bool edited = false;

    // --- Header: dirty state + master toggle + actions ----------------------
    const bool dirty = WidgetInspectorDiffersFromSource(insp);
    if (dirty) {
        ImGui::TextColored(ImVec4{1.0F, 0.7F, 0.2F, 1.0F}, "\xE2\x97\x8f modified (differs from source)");
    } else {
        ImGui::TextDisabled("matches source");
    }

    ImGui::Checkbox("Live preview (apply draft theme)", &insp.livePreview);
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("When off, the compiled theme defaults are shown and the draft is "
                          "kept but not applied. The draft is global to the lab this frame.");
    }

    if (ImGui::Button("Reset to source defaults")) {
        const bool wasInit = insp.initialized;
        (void)SeedWidgetInspectorDraft(insp);
        insp.initialized = wasInit;
        insp.exportValid = false;
        edited = true; // Persist the reset too.
    }
    ImGui::SameLine();
    if (ImGui::Button("Export to source")) {
        const std::string text = BuildWidgetInspectorSourceExport(insp);
        std::snprintf(insp.exportBuffer.data(), insp.exportBuffer.size(), "%s", text.c_str());
        insp.exportValid = true;
    }

    ImGui::Separator();

    // --- Card geometry ------------------------------------------------------
    if (ImGui::CollapsingHeader("Card geometry", ImGuiTreeNodeFlags_DefaultOpen)) {
        edited = DrawSlider("Thumbnail inset", insp.cardStyle.thumbnailInset, 0.0F, 1.5F) || edited;
        edited = DrawSlider("Row gap ratio", insp.cardStyle.rowGapRatio, 0.0F, 2.0F) || edited;
        edited = DrawSlider("Min height (rows)", insp.cardStyle.minHeightRows, 1.0F, 5.0F) || edited;
        edited =
            DrawSlider("Accent width scale", insp.cardStyle.accentWidthScale, 0.0F, 6.0F) || edited;
        edited = DrawSlider("Star inner ratio", insp.cardStyle.starInnerRatio, 0.1F, 1.0F) || edited;
    }

    // --- Spacing & shape ----------------------------------------------------
    if (ImGui::CollapsingHeader("Spacing & shape", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const SpacingRow& row : kSpacingRows) {
            const std::size_t idx = static_cast<std::size_t>(row.role);
            edited = DrawSlider(row.label, insp.draftSource.spacing[idx], 0.0F, 48.0F) || edited;
        }
        edited = DrawSlider("Rounding", insp.draftSource.rounding, 0.0F, 16.0F) || edited;
        edited = DrawSlider("Border size", insp.draftSource.borderSize, 0.0F, 4.0F) || edited;
    }

    // --- Colors -------------------------------------------------------------
    edited =
        DrawColorGroup(insp, "Colors \xE2\x80\x94 Surfaces", kSurfaceRows.data(), kSurfaceRows.size(), true) ||
        edited;
    edited = DrawColorGroup(insp, "Colors \xE2\x80\x94 Text", kTextRows.data(), kTextRows.size(), false) ||
             edited;
    edited = DrawColorGroup(insp, "Colors \xE2\x80\x94 Accent & status", kAccentRows.data(),
                            kAccentRows.size(), false) ||
             edited;
    edited = DrawColorGroup(insp, "Colors \xE2\x80\x94 Other (no effect on this preview)",
                            kOtherRows.data(), kOtherRows.size(), false) ||
             edited;

    // --- Export text --------------------------------------------------------
    if (insp.exportValid) {
        ImGui::Separator();
        ImGui::TextDisabled("Copy into the engine source, then rebuild:");
        ImGui::InputTextMultiline("##widget_inspector_export", insp.exportBuffer.data(),
                                  insp.exportBuffer.size(), ImVec2{-1.0F, 180.0F},
                                  ImGuiInputTextFlags_ReadOnly);
    }

    // --- Debounced auto-save ------------------------------------------------
    if (edited) {
        auto save = SaveWidgetInspectorDraft(insp, WidgetInspectorDraftPath());
        if (save.IsErr()) {
            DUCT_LOG_WARN(kLogCategory, "widget draft auto-save failed: %s",
                          std::string(save.GetMessage()).c_str());
        }
    }

    ImGui::End();
}

} // namespace duct::ui_lab
