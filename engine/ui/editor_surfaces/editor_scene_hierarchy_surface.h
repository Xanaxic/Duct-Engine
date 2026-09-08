#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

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

enum class SceneHierarchyTab : std::uint8_t {
    Scene,
    Layers,
    Sets,
};

enum class SceneHierarchyRowKind : std::uint8_t {
    SceneRoot,
    Collection,
    Object,
    Geometry,
    Prefab,
    Light,
    Layer,
    SelectionSet,
};

struct SceneHierarchyRowModel {
    UiKey key{};
    std::string_view label{};
    std::size_t depth = 0;
    SceneHierarchyRowKind kind = SceneHierarchyRowKind::Object;
    bool expandable = false;
    bool expanded = false;
    bool selected = false;
    bool visible = true;
    bool locked = false;
    bool selectable = true;
    bool visibilityActionEnabled = true;
    bool lockActionEnabled = true;
};

struct SceneHierarchyModel {
    SceneHierarchyTab activeTab = SceneHierarchyTab::Scene;
    std::array<bool, 3> tabEnabled{true, true, true};
    std::span<const SceneHierarchyRowModel> rows{};
    std::string_view filter{};
    float scrollOffset = 0.0F;
};

struct SceneHierarchyFonts {
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding annotation{};
};

struct SceneHierarchyStyle {
    dgui::Color panel = 0;
    dgui::Color header = 0;
    dgui::Color headerShadow = 0;
    dgui::Color border = 0;
    dgui::Color raisedHover = 0;
    dgui::Color tabSelected = 0;
    dgui::Color surfaceSelected = 0;
    dgui::Color accent = 0;
    dgui::Color text = 0;
    dgui::Color textSecondary = 0;
    dgui::Color textMuted = 0;
};

struct SceneHierarchyDesc {
    dgui::Rect rect{};
    SceneHierarchyModel model{};
    SceneHierarchyFonts fonts{};
    SceneHierarchyStyle style{};
    dgui::InputState input{};
    bool interactionEnabled = true;
};

struct SelectSceneHierarchyTabIntent {
    SceneHierarchyTab tab = SceneHierarchyTab::Scene;
};

struct SetSceneHierarchyFilterIntent {
    std::string filter;
};

struct SelectSceneHierarchyRowIntent {
    UiKey key{};
};

struct SetSceneHierarchyRowExpandedIntent {
    UiKey key{};
    bool expanded = false;
};

struct SetSceneHierarchyRowVisibleIntent {
    UiKey key{};
    bool visible = true;
};

struct SetSceneHierarchyRowLockedIntent {
    UiKey key{};
    bool locked = false;
};

struct SetSceneHierarchyScrollIntent {
    float offset = 0.0F;
};

using SceneHierarchyIntent =
    std::variant<SelectSceneHierarchyTabIntent, SetSceneHierarchyFilterIntent,
                 SelectSceneHierarchyRowIntent, SetSceneHierarchyRowExpandedIntent,
                 SetSceneHierarchyRowVisibleIntent, SetSceneHierarchyRowLockedIntent,
                 SetSceneHierarchyScrollIntent>;

struct SceneHierarchyResult {
    std::vector<SceneHierarchyIntent> intents;
};

[[nodiscard]] auto ValidateSceneHierarchyModel(const SceneHierarchyModel& model)
    -> Result<void>;
[[nodiscard]] auto ProjectSceneHierarchyRows(const SceneHierarchyModel& model)
    -> Result<std::vector<std::size_t>>;
[[nodiscard]] auto DrawSceneHierarchy(dgui::Canvas& canvas,
                                            const dgui::Context& dguiContext,
                                            const SceneHierarchyDesc& desc)
    -> Result<SceneHierarchyResult>;

} // namespace duct::editor
