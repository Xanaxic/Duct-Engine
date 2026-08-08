#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/editor_ui_key.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace duct::editor {

enum class EditorSceneHierarchyTab : std::uint8_t {
    Scene,
    Layers,
    Sets,
};

enum class EditorSceneHierarchyRowKind : std::uint8_t {
    SceneRoot,
    Collection,
    Object,
    Geometry,
    Prefab,
    Light,
    Layer,
    SelectionSet,
};

struct EditorSceneHierarchyRowModel {
    EditorUiKey key{};
    std::string_view label{};
    std::size_t depth = 0;
    EditorSceneHierarchyRowKind kind = EditorSceneHierarchyRowKind::Object;
    bool expandable = false;
    bool expanded = false;
    bool selected = false;
    bool visible = true;
    bool locked = false;
    bool selectable = true;
    bool visibilityActionEnabled = true;
    bool lockActionEnabled = true;
};

struct EditorSceneHierarchyModel {
    EditorSceneHierarchyTab activeTab = EditorSceneHierarchyTab::Scene;
    std::array<bool, 3> tabEnabled{true, true, true};
    std::span<const EditorSceneHierarchyRowModel> rows{};
    std::string_view filter{};
    float scrollOffset = 0.0F;
};

struct EditorSceneHierarchyFonts {
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding annotation{};
};

struct EditorSceneHierarchyStyle {
    dgui::DguiColor panel = 0;
    dgui::DguiColor header = 0;
    dgui::DguiColor headerShadow = 0;
    dgui::DguiColor inset = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor raisedHover = 0;
    dgui::DguiColor tabSelected = 0;
    dgui::DguiColor surfaceSelected = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor text = 0;
    dgui::DguiColor textSecondary = 0;
    dgui::DguiColor textMuted = 0;
};

struct EditorSceneHierarchyDesc {
    dgui::DguiRect rect{};
    EditorSceneHierarchyModel model{};
    EditorSceneHierarchyFonts fonts{};
    EditorSceneHierarchyStyle style{};
    dgui::DguiInputState input{};
    float uiScale = 1.0F;
    bool interactionEnabled = true;
};

struct EditorSelectSceneHierarchyTabIntent {
    EditorSceneHierarchyTab tab = EditorSceneHierarchyTab::Scene;
};

struct EditorSetSceneHierarchyFilterIntent {
    std::string filter;
};

struct EditorSelectSceneHierarchyRowIntent {
    EditorUiKey key{};
};

struct EditorSetSceneHierarchyRowExpandedIntent {
    EditorUiKey key{};
    bool expanded = false;
};

struct EditorSetSceneHierarchyRowVisibleIntent {
    EditorUiKey key{};
    bool visible = true;
};

struct EditorSetSceneHierarchyRowLockedIntent {
    EditorUiKey key{};
    bool locked = false;
};

struct EditorSetSceneHierarchyScrollIntent {
    float offset = 0.0F;
};

using EditorSceneHierarchyIntent =
    std::variant<EditorSelectSceneHierarchyTabIntent, EditorSetSceneHierarchyFilterIntent,
                 EditorSelectSceneHierarchyRowIntent, EditorSetSceneHierarchyRowExpandedIntent,
                 EditorSetSceneHierarchyRowVisibleIntent, EditorSetSceneHierarchyRowLockedIntent,
                 EditorSetSceneHierarchyScrollIntent>;

struct EditorSceneHierarchyResult {
    std::vector<EditorSceneHierarchyIntent> intents;
};

[[nodiscard]] auto ValidateEditorSceneHierarchyModel(const EditorSceneHierarchyModel& model)
    -> Result<void>;
[[nodiscard]] auto ProjectEditorSceneHierarchyRows(const EditorSceneHierarchyModel& model)
    -> Result<std::vector<std::size_t>>;
[[nodiscard]] auto DrawEditorSceneHierarchy(dgui::DguiCanvas& canvas,
                                            const dgui::DguiContext& dguiContext,
                                            const EditorSceneHierarchyDesc& desc)
    -> Result<EditorSceneHierarchyResult>;

} // namespace duct::editor
