#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/vec3.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/dgui/dgui_platform_viewport.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace duct::dgui {

[[nodiscard]] auto HasActiveWindow(const Context& context) noexcept -> bool;
[[nodiscard]] auto CursorScreenPosition(const Context& context) -> Result<Vec2>;
[[nodiscard]] auto ContentRegionAvailable(const Context& context) -> Result<Vec2>;
[[nodiscard]] auto LastItemRect(const Context& context) -> Result<Rect>;
[[nodiscard]] auto CurrentFramebufferScale(const Context& context) -> Result<float>;
[[nodiscard]] auto ItemHovered(const Context& context) noexcept -> bool;
[[nodiscard]] auto ItemActive(const Context& context) noexcept -> bool;
[[nodiscard]] auto ItemActivated(const Context& context) noexcept -> bool;
[[nodiscard]] auto ItemEdited(const Context& context) noexcept -> bool;
[[nodiscard]] auto ItemId(const Context& context) noexcept -> std::uint32_t;

[[nodiscard]] auto Dummy(const Context& context, Vec2 size) -> Result<void>;
[[nodiscard]] auto Spacing(const Context& context) -> Result<void>;
[[nodiscard]] auto NextInlineItem(const Context& context) -> Result<void>;
[[nodiscard]] auto SetNextItemWidth(const Context& context, float width) -> Result<void>;
[[nodiscard]] auto SetNextWindowPosition(const Context& context, Vec2 position) -> Result<void>;
[[nodiscard]] auto SetNextWindowSize(const Context& context, Vec2 size) -> Result<void>;
[[nodiscard]] auto SetItemDefaultFocus(const Context& context) -> Result<void>;
[[nodiscard]] auto SetCursorScreenPosition(const Context& context, Vec2 position) -> Result<void>;

enum class PointerCursorShape : std::uint8_t {
    Arrow,
    ResizeNorthSouth,
    ResizeEastWest,
    ResizeAll,
    NotAllowed,
};

[[nodiscard]] auto SetPointerCursorShape(const Context& context, PointerCursorShape shape)
    -> Result<void>;

[[nodiscard]] auto TextLabel(const Context& context, std::string_view text) -> Result<void>;
[[nodiscard]] auto TextDisabled(const Context& context, std::string_view text) -> Result<void>;
[[nodiscard]] auto TextWrapped(const Context& context, std::string_view text,
                               ui_theme::FontRole fontRole = ui_theme::FontRole::Ui)
    -> Result<void>;
[[nodiscard]] auto Separator(const Context& context) -> Result<void>;
[[nodiscard]] auto SeparatorText(const Context& context, std::string_view text) -> Result<void>;
[[nodiscard]] auto LabelValue(const Context& context, std::string_view label,
                              std::string_view value) -> Result<void>;

struct MenuItemDesc {
    std::string_view label{};
    std::string_view shortcut{};
    ui_theme::FontRole fontRole = ui_theme::FontRole::Ui;
    bool selected = false;
    bool disabled = false;
};

struct MenuItemResult {
    bool activated = false;
};

using TextInputFontSource = std::variant<ui_theme::FontRole, ui_theme::FontBinding>;

struct TextInputDesc {
    Id id{};
    std::string_view placeholder{};
    char* buffer = nullptr;
    std::size_t bufferSize = 0;
    TextInputFontSource font = ui_theme::FontRole::Ui;
    float width = 0.0F;
    Vec2 multilineSize{};
    bool multiline = false;
};

struct TextInputEditState {
    std::size_t cursor = 0;
    float horizontalScroll = 0;
    bool hasSelection = false;
    bool wasAtEnd = false;
};

struct DynamicTextInputDesc {
    Id id{};
    std::string_view placeholder{};
    std::string* value = nullptr;
    TextInputFontSource font = ui_theme::FontRole::Ui;
    float width = 0.0F;
    bool focus = false;
    bool selectAll = false;
    bool reloadAtEnd = false;
    TextInputEditState* editState = nullptr;
};

using TextInputResult = InteractionResult;

enum class Key : std::uint8_t {
    Escape,
    A,
    C,
    E,
    L,
    GraveAccent,
    N,
    Q,
    R,
    T,
    W,
    Insert,
    Enter,
    Tab,
    Backspace,
    Delete,
    F2,
    F,
    Space,
    LeftBracket,
    RightBracket,
    UpArrow,
    DownArrow,
    LeftArrow,
    RightArrow,
};

struct KeyPressResult {
    bool pressed = false;
};

struct InputState {
    bool textInputActive = false;
    bool shiftDown = false;
    bool ctrlDown = false;
    bool primaryPointerDown = false;
    bool primaryPointerPressed = false;
    bool primaryPointerReleased = false;
    bool middlePointerDown = false, middlePointerPressed = false;
    bool secondaryPointerDown = false, secondaryPointerPressed = false;
    bool pointerPositionValid = false;
    // New hover admission is independent of coordinates retained for a captured gesture.
    bool pointerHoverAllowed = true;
    bool applicationFocused = true;
    // Pointer geometry is in the current UI's logical coordinate space (desktop logical for
    // multi-window hosts), and is usable only while pointerPositionValid. Scroll delta is a
    // backend-neutral per-frame input amount and must not be multiplied by DPI scale.
    Vec2 pointerPosition{};
    Vec2 pointerDelta{};
    Vec2 scrollDelta{};
    PlatformViewportId pointerViewport{};
    bool altDown = false;
    float frameDeltaSeconds = 0.0F;
    bool popupOpen = false;
};

enum class StylePreset : std::uint8_t {
    TransparentInput,
    Popup,
    ModalPopup,
    ChildList,
};

struct StyleScopeDesc {
    StylePreset preset = StylePreset::TransparentInput;
    Vec2 padding{};
    std::uint32_t firstColor = 0;
    std::uint32_t secondColor = 0;
    std::uint32_t thirdColor = 0;
    std::uint32_t fourthColor = 0;
    float popupRounding = 4.0F;
    float scrollbarSize = 10.0F;
    float scrollbarRounding = 6.0F;
};

struct PopupDesc {
    std::string_view stableId{};
    std::string_view title{};
    Vec2 initialSize{};
    // Anchored popups stay in the calling window's platform viewport. Requires initialSize.
    std::optional<Rect> anchor{};
    bool noCollapse = true;
    bool noSavedState = true;
    bool noTitleBar = true;
    bool noResize = false;
    bool noMove = false;
    bool noScrollbar = false;
    bool noScrollWithMouse = false;
    bool autoResize = false;
    bool closeOnEscape = true;
    bool activateDefaultActionOnEnter = false;
    // Callers that already own the native modal style can opt out so a
    // default padding/style layer does not change their fixed geometry.
    bool applyDefaultModalStyle = true;
};

struct PopupInteraction {
    bool visible = false;
    bool escapePressed = false;
    bool enterPressed = false;
};

struct ChildDesc {
    std::string_view stableId{};
    Vec2 size{};
    bool border = false;
    bool noScrollbar = false;
    bool horizontalScrollbar = false;
    /// Resets vertical scroll before this child begins; callers own one-shot request state.
    bool resetScrollToTop = false;
    /// Optional stable observation target for the native vertical scrollbar thumb geometry.
    std::string_view verticalScrollbarSemanticTarget{};
};

struct TreeNodeDesc {
    Id id{};
    std::string_view label{};
    bool leaf = false;
    bool selected = false;
    bool defaultOpen = false;
};

struct BoolEditDesc {
    Id id{};
    std::string_view label{};
    bool value = false;
};

struct Int32EditDesc {
    Id id{};
    std::string_view label{};
    std::int32_t value = 0;
};

// Gesture/keyboard behavior only. The caller draws the field and its formatted value.
struct NumberEditDesc {
    Id id{};
    Rect rect{};
    Rect textRect{};
    double value = 0;
    double step = 0.01;
    double snapStep = 0.1;
    std::optional<double> minimum{};
    std::optional<double> maximum{};
    std::string_view suffix{};
    TextInputFontSource font = ui_theme::FontRole::Body;
    bool integer = false;
    bool disabled = false;
    // An owner increments this on external cancellation, independent of value or focus.
    std::uint64_t inputGeneration = 0;
    bool rejectOutOfRangeText = false;
};

struct NumberEditResult {
    InteractionResult interaction{};
    double value = 0;
    bool textEditing = false;
    bool committed = false;
    bool cancelled = false;
};

[[nodiscard]] auto NumberEdit(const Context& context, const NumberEditDesc& desc)
    -> Result<NumberEditResult>;

struct Float3EditDesc {
    Id id{};
    std::string_view label{};
    math::float3 value{};
};

template <typename T> struct EditResult {
    InteractionResult interaction{};
    T value{};
};

class GroupScope final {
  public:
    GroupScope() = default;
    ~GroupScope();
    GroupScope(const GroupScope&) = delete;
    auto operator=(const GroupScope&) -> GroupScope& = delete;
    GroupScope(GroupScope&& other) noexcept;
    auto operator=(GroupScope&& other) noexcept -> GroupScope&;

    [[nodiscard]] static auto Begin(const Context& context) -> Result<GroupScope>;
    [[nodiscard]] auto End() -> Result<void>;

  private:
    const Context* context_ = nullptr;
    std::uint64_t scopeId_ = 0;
    bool active_ = false;
};

class DisabledScope final {
  public:
    DisabledScope() = default;
    ~DisabledScope();
    DisabledScope(const DisabledScope&) = delete;
    auto operator=(const DisabledScope&) -> DisabledScope& = delete;
    DisabledScope(DisabledScope&& other) noexcept;
    auto operator=(DisabledScope&& other) noexcept -> DisabledScope&;

    [[nodiscard]] static auto Begin(const Context& context) -> Result<DisabledScope>;
    [[nodiscard]] auto End() -> Result<void>;
    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }

  private:
    const Context* context_ = nullptr;
    std::uint64_t scopeId_ = 0;
    bool active_ = false;
};

class StyleScope final {
  public:
    StyleScope() = default;
    ~StyleScope();
    StyleScope(const StyleScope&) = delete;
    auto operator=(const StyleScope&) -> StyleScope& = delete;
    StyleScope(StyleScope&& other) noexcept;
    auto operator=(StyleScope&& other) noexcept -> StyleScope&;

    [[nodiscard]] static auto Begin(const Context& context, const StyleScopeDesc& desc)
        -> Result<StyleScope>;
    [[nodiscard]] auto End() -> Result<void>;
    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }

  private:
    const Context* context_ = nullptr;
    std::uint8_t nativeStyleToken_ = 0;
    std::uint64_t scopeId_ = 0;
    bool active_ = false;
};

class PopupScope final {
  public:
    PopupScope() = default;
    ~PopupScope();
    PopupScope(const PopupScope&) = delete;
    auto operator=(const PopupScope&) -> PopupScope& = delete;
    PopupScope(PopupScope&& other) noexcept;
    auto operator=(PopupScope&& other) noexcept -> PopupScope&;

    [[nodiscard]] static auto Begin(const Context& context, const PopupDesc& desc)
        -> Result<PopupScope>;
    [[nodiscard]] static auto BeginModal(const Context& context, const PopupDesc& desc)
        -> Result<PopupScope>;
    [[nodiscard]] auto IsVisible() const noexcept -> bool { return interaction_.visible; }
    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }
    [[nodiscard]] auto Interaction() const noexcept -> const PopupInteraction& {
        return interaction_;
    }
    [[nodiscard]] auto End() -> Result<void>;

  private:
    const Context* context_ = nullptr;
    std::uint64_t scopeId_ = 0;
    bool active_ = false;
    SemanticScopeKind scopeKind_ = SemanticScopeKind::Popup;
    std::uint8_t scopeVariant_ = 0;
    PopupInteraction interaction_{};
};

class ChildScope final {
  public:
    ChildScope() = default;
    ~ChildScope();
    ChildScope(const ChildScope&) = delete;
    auto operator=(const ChildScope&) -> ChildScope& = delete;
    ChildScope(ChildScope&& other) noexcept;
    auto operator=(ChildScope&& other) noexcept -> ChildScope&;

    [[nodiscard]] static auto Begin(const Context& context, const ChildDesc& desc)
        -> Result<ChildScope>;
    [[nodiscard]] auto IsVisible() const noexcept -> bool { return visible_; }
    [[nodiscard]] auto End() -> Result<void>;

  private:
    const Context* context_ = nullptr;
    std::uint64_t scopeId_ = 0;
    bool active_ = false;
    bool visible_ = false;
};

class MenuBarScope final {
  public:
    MenuBarScope() = default;
    ~MenuBarScope();
    MenuBarScope(const MenuBarScope&) = delete;
    auto operator=(const MenuBarScope&) -> MenuBarScope& = delete;
    MenuBarScope(MenuBarScope&& other) noexcept;
    auto operator=(MenuBarScope&& other) noexcept -> MenuBarScope&;

    [[nodiscard]] static auto Begin(const Context& context) -> Result<MenuBarScope>;
    [[nodiscard]] auto IsVisible() const noexcept -> bool { return visible_; }
    [[nodiscard]] auto End() -> Result<void>;

  private:
    const Context* context_ = nullptr;
    std::uint64_t scopeId_ = 0;
    bool active_ = false;
    bool visible_ = false;
};

class MenuScope final {
  public:
    MenuScope() = default;
    ~MenuScope();
    MenuScope(const MenuScope&) = delete;
    auto operator=(const MenuScope&) -> MenuScope& = delete;
    MenuScope(MenuScope&& other) noexcept;
    auto operator=(MenuScope&& other) noexcept -> MenuScope&;

    [[nodiscard]] static auto Begin(const Context& context, std::string_view label,
                                    ui_theme::FontRole fontRole = ui_theme::FontRole::Ui)
        -> Result<MenuScope>;
    [[nodiscard]] auto IsVisible() const noexcept -> bool { return visible_; }
    [[nodiscard]] auto End() -> Result<void>;

  private:
    const Context* context_ = nullptr;
    std::uint64_t scopeId_ = 0;
    bool active_ = false;
    bool visible_ = false;
};

[[nodiscard]] auto MenuItem(const Context& context, const MenuItemDesc& desc)
    -> Result<MenuItemResult>;
[[nodiscard]] auto TextInput(const Context& context, const TextInputDesc& desc)
    -> Result<TextInputResult>;
[[nodiscard]] auto TextInput(const Context& context, const DynamicTextInputDesc& desc)
    -> Result<TextInputResult>;
[[nodiscard]] auto KeyPressed(const Context& context, Key key, bool repeat = true)
    -> Result<KeyPressResult>;
[[nodiscard]] auto QueryInputState(const Context& context) -> Result<InputState>;
[[nodiscard]] auto OpenPopup(const Context& context, std::string_view id) -> Result<void>;
[[nodiscard]] auto ClosePopup(const Context& context, std::string_view id) -> Result<void>;
[[nodiscard]] auto CloseCurrentPopup(const Context& context) -> Result<void>;
[[nodiscard]] auto IsPopupOpen(const Context& context, std::string_view id) -> Result<bool>;
[[nodiscard]] auto BoolEdit(const Context& context, const BoolEditDesc& desc)
    -> Result<EditResult<bool>>;
[[nodiscard]] auto Int32Edit(const Context& context, const Int32EditDesc& desc)
    -> Result<EditResult<std::int32_t>>;
[[nodiscard]] auto Float3Edit(const Context& context, const Float3EditDesc& desc)
    -> Result<EditResult<math::float3>>;

class TreeNodeScope final {
  public:
    TreeNodeScope() = default;
    ~TreeNodeScope();
    TreeNodeScope(const TreeNodeScope&) = delete;
    auto operator=(const TreeNodeScope&) -> TreeNodeScope& = delete;
    TreeNodeScope(TreeNodeScope&& other) noexcept;
    auto operator=(TreeNodeScope&& other) noexcept -> TreeNodeScope&;

    [[nodiscard]] static auto Begin(const Context& context, const TreeNodeDesc& desc)
        -> Result<TreeNodeScope>;
    [[nodiscard]] auto IsOpen() const noexcept -> bool { return open_; }
    [[nodiscard]] auto WasClicked() const noexcept -> bool { return clicked_; }
    [[nodiscard]] auto End() -> Result<void>;

  private:
    const Context* context_ = nullptr;
    std::uint64_t scopeId_ = 0;
    bool active_ = false;
    bool open_ = false;
    bool clicked_ = false;
    bool popRequired_ = false;
    IdScope idScope_{};
};

[[nodiscard]] auto PackColor(const math::float4& color) noexcept -> std::uint32_t;

} // namespace duct::dgui
