#pragma once

#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/editor_widgets/duct_select.h"

#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace duct::dgui {
class Frame;
}

namespace duct::editor::settings {

enum class Page { Rendering, Project, General, Viewport };
enum class Field {
    AntiAliasing,
    TaaSharpness,
    TextureMipBias,
    VSync,
    Backend,
    ProjectName,
    DefaultScene,
    ContentRoot,
    EngineConfig,
    UiScale,
    MoveSpeed,
    BoostMultiplier,
    MouseSensitivity,
    WheelMultiplier,
    MinMoveSpeed,
    MaxMoveSpeed,
    LightmapDensity,
    LightmapPageEdge,
    LightmapLayoutStatus,
    LightmapQuality,
};

struct Choice {
    std::span<const editor_widgets::SelectOptionDesc> options{};
    std::size_t selected = 0;
    bool segmented = false;
};
struct Number {
    float value = 0;
    float step = 0.01F;
    std::optional<float> minimum{};
    std::optional<float> maximum{};
    int precision = 2;
    std::string_view suffix{};
};
struct Text {
    std::string value;
    bool editable = false;
};

struct FieldModel {
    Field field;
    Page page;
    std::string_view label;
    std::string_view group;
    std::variant<Choice, Number, Text> control;
    bool canReset = false;
    bool restart = false;
    std::string_view tooltip{};
};

struct Model {
    Page page = Page::General;
    std::span<const FieldModel> fields;
    bool canResetPage = false;
    bool projectOpen = false;
};

struct ViewState {
    std::string query;
    std::optional<std::string> nameDraft;
    // Scroll offset in layout units so it survives an immediate UI Scale change.
    float scroll = 0;
};

using Value = std::variant<std::size_t, float, std::string>;
struct Edit {
    Field field;
    Value value;
};
struct ResetField {
    Field field;
};
struct ResetPage {};
using Change = std::variant<Edit, ResetField, ResetPage>;

struct DrawResult {
    ViewState view;
    std::optional<Page> selectedPage;
    std::optional<Change> change;
    bool close = false;
};

[[nodiscard]] auto PageLabel(Page page) -> std::string_view;
[[nodiscard]] auto Matches(const FieldModel& field, std::string_view query) -> bool;
[[nodiscard]] auto Draw(dgui::Frame& frame, dgui::Rect host, const Model& model,
                        const ViewState& view, dgui::Color modalDim) -> Result<DrawResult>;

} // namespace duct::editor::settings
