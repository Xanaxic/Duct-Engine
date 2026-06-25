#include "labs/ui_lab/screens/icon_gallery.h"

#include "engine/ui/imgui_theme/imgui_theme_tokens.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include <imgui.h>

#include <array>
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

} // namespace

void DrawIconGallery(UiLabAppState& state, const ui_runtime::UiDrawContext& ui) {
    ImGui::TextUnformatted("Icon Gallery");
    ImGui::Separator();

    if (ui.icons == nullptr) {
        state.lastIconError = "Icon registry unavailable";
        ImGui::TextUnformatted(state.lastIconError.c_str());
        return;
    }

    constexpr float iconSize = 32.0F;
    for (std::size_t i = 0; i < kIcons.size(); ++i) {
        const auto icon = ui.icons->Icon(kIcons[i].role);
        if (icon.IsErr()) {
            state.lastIconError = std::string(icon.GetMessage());
            ImGui::TextUnformatted(state.lastIconError.c_str());
            return;
        }
        const ui_runtime::UiIconDesc desc = icon.Unwrap();
        ImGui::Image(static_cast<ImTextureID>(desc.textureId), ImVec2{iconSize, iconSize},
                     ImVec2{desc.uv.u0, desc.uv.v0}, ImVec2{desc.uv.u1, desc.uv.v1});
        ImGui::TextUnformatted(kIcons[i].label);
        if ((i + 1U) % 4U != 0U) {
            ImGui::SameLine();
        }
    }
}

} // namespace duct::ui_lab
