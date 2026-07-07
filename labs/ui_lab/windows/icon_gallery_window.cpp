#include "labs/ui_lab/windows/icon_gallery_window.h"

#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include <imgui.h>

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace duct::ui_lab {

namespace {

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

void TextUnformatted(std::string_view text) {
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
}

void DrawIconPreview(const ui_runtime::UiIconDesc& icon, float previewSize,
                     const std::array<float, 4>& background,
                     const std::array<float, 4>& tintValue) {
    const float frameSize = previewSize + 12.0F;
    const ImVec2 frame{frameSize, frameSize};
    ImGui::InvisibleButton("preview", frame);

    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    const ImVec2 imageMin{min.x + 6.0F, min.y + 6.0F};
    const ImVec2 imageMax{max.x - 6.0F, max.y - 6.0F};
    const ImVec2 uv0{icon.uv.u0, icon.uv.v0};
    const ImVec2 uv1{icon.uv.u1, icon.uv.v1};
    const ImU32 backgroundColor = ImGui::ColorConvertFloat4ToU32(ToImVec4(background));
    const ImU32 tint = ImGui::ColorConvertFloat4ToU32(ToImVec4(tintValue));
    const ImU32 border = ImGui::GetColorU32(ImGuiCol_Border);

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(min, max, backgroundColor, 4.0F);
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

[[nodiscard]] auto DrawOutOfRangeDiagnostic(const ui_runtime::UiIconRegistry& icons)
    -> std::string {
    const auto result = icons.Icon(static_cast<imgui_theme::EditorIconRole>(-1));
    if (result.IsErr()) {
        const std::string message =
            "Missing role probe rejected: " + std::string(result.GetMessage());
        ImGui::TextUnformatted(message.c_str());
        return message;
    }
    const std::string message = "Out-of-range EditorIconRole unexpectedly resolved";
    ImGui::TextUnformatted(message.c_str());
    return message;
}

struct IconClassGroup {
    std::string_view className;
    const char* displayLabel;
};

constexpr std::array<IconClassGroup, 8> kIconClassGroups{{
    {"brand", "Brand"},
    {"asset", "Asset"},
    {"toolbar", "Toolbar"},
    {"status", "Status"},
    {"project_manager", "Project Manager"},
    {"editor", "Editor"},
    {"panels", "Panels"},
    {"filetypes", "Filetypes"},
}};

void DrawIconRow(const imgui_theme::EditorIconRoleInfo& role, const ui_runtime::UiDrawContext& ui,
                 UiLabAppState& state) {
    ImGui::TableNextColumn();
    ImGui::PushID(static_cast<int>(role.role));

    const auto icon = ui.icons->Icon(role.role);
    if (icon.IsErr()) {
        if (state.diagnostics.icon.empty()) {
            state.diagnostics.icon = std::string(icon.GetMessage());
        }
        TextUnformatted(role.displayName);
        ImGui::TextUnformatted(std::string(icon.GetMessage()).c_str());
        ImGui::PopID();
        return;
    }

    constexpr std::array<float, 3> kPreviewSizes{16.0F, 32.0F, 48.0F};
    constexpr std::array<std::array<float, 4>, 3> kBackgrounds{{
        std::array<float, 4>{0.0015F, 0.0018F, 0.0021F, 1.0F},
        std::array<float, 4>{0.18F, 0.19F, 0.20F, 1.0F},
        std::array<float, 4>{0.86F, 0.88F, 0.90F, 1.0F},
    }};
    const ui_runtime::UiIconDesc desc = icon.Unwrap();
    for (std::size_t sizeIndex = 0; sizeIndex < kPreviewSizes.size(); ++sizeIndex) {
        ImGui::PushID(static_cast<int>(sizeIndex));
        DrawIconPreview(desc, kPreviewSizes[sizeIndex], kBackgrounds[sizeIndex],
                        state.iconPreview.tint);
        if (sizeIndex + 1U < kPreviewSizes.size()) {
            ImGui::SameLine();
        }
        ImGui::PopID();
    }
    TextUnformatted(role.displayName);
    ImGui::Text("%ux%u px", desc.pixelWidth, desc.pixelHeight);
    ImGui::TextDisabled("class: %.*s", static_cast<int>(role.className.size()),
                        role.className.data());
    if (role.isPassthrough) {
        ImGui::TextColored(ImVec4{1.0F, 0.7F, 0.2F, 1.0F}, "passthrough SVG");
    } else {
        ImGui::TextColored(ImVec4{0.4F, 1.0F, 0.4F, 1.0F}, "vector SVG");
    }
    if (state.iconPreview.showUv) {
        ImGui::Text("UV %.3f %.3f", desc.uv.u0, desc.uv.v0);
        ImGui::Text("   %.3f %.3f", desc.uv.u1, desc.uv.v1);
    }
    ImGui::PopID();
}

} // namespace

void DrawIconGalleryWindow(UiLabAppState& state, const ui_runtime::UiDrawContext& ui) {
    if (!state.windows.iconGallery) {
        return;
    }

    ApplyWindowPlacement(state);
    if (!ImGui::Begin("Icon Matrix", &state.windows.iconGallery)) {
        ImGui::End();
        return;
    }

    state.diagnostics.icon.clear();
    DrawIconControls(state);
    ImGui::Separator();

    if (ui.icons == nullptr) {
        state.diagnostics.icon = "Icon registry unavailable";
        SetUiLabCertification(state, UiLabCertificationMatrix::Icon, UiLabCertificationState::Error,
                              state.diagnostics.icon);
        ImGui::TextUnformatted(state.diagnostics.icon.c_str());
        ImGui::End();
        return;
    }

    const std::string missingRoleDiagnostic = DrawOutOfRangeDiagnostic(*ui.icons);
    ImGui::Spacing();
    ImGui::TextWrapped(
        "Manual gate: inspect alpha edges on dark, mid, and light backgrounds; icons "
        "must remain legible without opaque source blocks. Icons are grouped by source class; "
        "passthrough SVGs wrap the original PNG and will be replaced by hand-authored vector "
        "art in a follow-up.");
    ImGui::Spacing();

    for (const auto& group : kIconClassGroups) {
        std::vector<const imgui_theme::EditorIconRoleInfo*> groupRoles;
        for (const auto& role : imgui_theme::kEditorIconRoles) {
            if (role.className == group.className) {
                groupRoles.push_back(&role);
            }
        }
        if (groupRoles.empty()) {
            continue;
        }

        ImGui::Separator();
        ImGui::TextUnformatted(group.displayLabel);
        ImGui::SameLine();
        ImGui::TextDisabled("(%zu roles)", groupRoles.size());

        if (ImGui::BeginTable("icon_gallery_table", 4,
                              ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg)) {
            for (const auto* role : groupRoles) {
                DrawIconRow(*role, ui, state);
            }
            ImGui::EndTable();
        }
    }

    if (!state.diagnostics.icon.empty()) {
        SetUiLabCertification(state, UiLabCertificationMatrix::Icon, UiLabCertificationState::Error,
                              state.diagnostics.icon);
    } else {
        state.diagnostics.icon = missingRoleDiagnostic;
        SetUiLabCertification(state, UiLabCertificationMatrix::Icon, UiLabCertificationState::Warn,
                              missingRoleDiagnostic);
    }

    ImGui::End();
}

} // namespace duct::ui_lab
