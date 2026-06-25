#include "labs/ui_lab/windows/icon_gallery_window.h"

#include "engine/ui/imgui_theme/imgui_theme_tokens.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include <imgui.h>

#include <array>
#include <cstddef>
#include <string>

namespace duct::ui_lab {

namespace {

struct IconGalleryItem {
    imgui_theme::EditorIconRole role = imgui_theme::EditorIconRole::DuctLogo;
    const char* label = nullptr;
};

constexpr std::array<IconGalleryItem, imgui_theme::kEditorIconRoleCount> kIcons{{
    {imgui_theme::EditorIconRole::DuctLogo, "Duct Logo"},
    {imgui_theme::EditorIconRole::NewFile, "New File"},
    {imgui_theme::EditorIconRole::OpenFolder, "Open Folder"},
    {imgui_theme::EditorIconRole::History, "History"},
    {imgui_theme::EditorIconRole::SearchFolder, "Search Folder"},
    {imgui_theme::EditorIconRole::ImportFolder, "Import Folder"},
    {imgui_theme::EditorIconRole::Tiles, "Tiles"},
    {imgui_theme::EditorIconRole::AssetCubes, "Asset Cubes"},
    {imgui_theme::EditorIconRole::DocumentList, "Document List"},
    {imgui_theme::EditorIconRole::Settings, "Settings"},
    {imgui_theme::EditorIconRole::Pin, "Pin"},
    {imgui_theme::EditorIconRole::DuplicateFile, "Duplicate File"},
}};

void ApplyWindowPlacement(const UiLabAppState& state) {
    if (state.resetWindowLayout) {
        ImGui::SetNextWindowPos(ImVec2{320.0F, 16.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{560.0F, 500.0F}, ImGuiCond_Always);
        return;
    }
    ImGui::SetNextWindowSize(ImVec2{560.0F, 500.0F}, ImGuiCond_FirstUseEver);
}

[[nodiscard]] auto ToImVec4(const std::array<float, 4>& value) noexcept -> ImVec4 {
    return ImVec4{value[0], value[1], value[2], value[3]};
}

void EditColor(const char* label, std::array<float, 4>& value) {
    ImGui::ColorEdit4(label, value.data(), ImGuiColorEditFlags_NoInputs);
}

void DrawIconPreview(const ui_runtime::UiIconDesc& icon, const UiLabIconPreviewSettings& settings) {
    const float frameSize = settings.sizePx + 12.0F;
    const ImVec2 frame{frameSize, frameSize};
    ImGui::InvisibleButton("preview", frame);

    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    const ImVec2 imageMin{min.x + 6.0F, min.y + 6.0F};
    const ImVec2 imageMax{max.x - 6.0F, max.y - 6.0F};
    const ImVec2 uv0{icon.uv.u0, icon.uv.v0};
    const ImVec2 uv1{icon.uv.u1, icon.uv.v1};
    const ImU32 background = ImGui::ColorConvertFloat4ToU32(ToImVec4(settings.background));
    const ImU32 tint = ImGui::ColorConvertFloat4ToU32(ToImVec4(settings.tint));
    const ImU32 border = ImGui::GetColorU32(ImGuiCol_Border);

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(min, max, background, 4.0F);
    drawList->AddImage(static_cast<ImTextureID>(icon.textureId), imageMin, imageMax, uv0, uv1,
                       tint);
    drawList->AddRect(min, max, border, 4.0F);
}

void DrawIconControls(UiLabAppState& state) {
    ImGui::SliderFloat("Preview Size", &state.iconPreview.sizePx, 16.0F, 96.0F, "%.0f px");
    ImGui::Checkbox("Show UV", &state.iconPreview.showUv);
    EditColor("Tint", state.iconPreview.tint);
    ImGui::SameLine();
    EditColor("Background", state.iconPreview.background);
}

void DrawOutOfRangeDiagnostic(UiLabAppState& state, const ui_runtime::UiIconRegistry& icons) {
    const auto result = icons.Icon(static_cast<imgui_theme::EditorIconRole>(-1));
    if (result.IsErr()) {
        ImGui::Text("Out-of-range role: %s", std::string(result.GetMessage()).c_str());
        return;
    }
    state.diagnostics.icon = "Out-of-range EditorIconRole unexpectedly resolved";
    ImGui::TextUnformatted(state.diagnostics.icon.c_str());
}

} // namespace

void DrawIconGalleryWindow(UiLabAppState& state, const ui_runtime::UiDrawContext& ui) {
    if (!state.windows.iconGallery) {
        return;
    }

    ApplyWindowPlacement(state);
    if (!ImGui::Begin("Icon Gallery", &state.windows.iconGallery)) {
        ImGui::End();
        return;
    }

    state.diagnostics.icon.clear();
    DrawIconControls(state);
    ImGui::Separator();

    if (ui.icons == nullptr) {
        state.diagnostics.icon = "Icon registry unavailable";
        ImGui::TextUnformatted(state.diagnostics.icon.c_str());
        ImGui::End();
        return;
    }

    const bool hadIconDiagnostic = !state.diagnostics.icon.empty();
    DrawOutOfRangeDiagnostic(state, *ui.icons);
    const bool outOfRangeFailed = !state.diagnostics.icon.empty() && !hadIconDiagnostic;
    ImGui::Spacing();

    if (ImGui::BeginTable("icon_gallery_table", 4,
                          ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg)) {
        for (std::size_t i = 0; i < kIcons.size(); ++i) {
            ImGui::TableNextColumn();
            ImGui::PushID(static_cast<int>(i));
            const auto icon = ui.icons->Icon(kIcons[i].role);
            if (icon.IsErr()) {
                if (state.diagnostics.icon.empty()) {
                    state.diagnostics.icon = std::string(icon.GetMessage());
                }
                ImGui::TextUnformatted(kIcons[i].label);
                ImGui::TextUnformatted(std::string(icon.GetMessage()).c_str());
                ImGui::PopID();
                continue;
            }

            const ui_runtime::UiIconDesc desc = icon.Unwrap();
            DrawIconPreview(desc, state.iconPreview);
            ImGui::TextUnformatted(kIcons[i].label);
            ImGui::Text("%ux%u px", desc.pixelWidth, desc.pixelHeight);
            if (state.iconPreview.showUv) {
                ImGui::Text("UV %.3f %.3f", desc.uv.u0, desc.uv.v0);
                ImGui::Text("   %.3f %.3f", desc.uv.u1, desc.uv.v1);
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    if (outOfRangeFailed && state.diagnostics.icon.empty()) {
        state.diagnostics.icon = "Out-of-range EditorIconRole unexpectedly resolved";
    }

    ImGui::End();
}

} // namespace duct::ui_lab
