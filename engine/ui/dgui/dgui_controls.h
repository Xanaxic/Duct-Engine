#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/vec3.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/dgui/dgui_platform_viewport.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <variant>

namespace duct::dgui {

[[nodiscard]] auto HasActiveWindow(const DguiContext& context) noexcept -> bool;
[[nodiscard]] auto CursorScreenPosition(const DguiContext& context) -> Result<DguiVec2>;
[[nodiscard]] auto ContentRegionAvailable(const DguiContext& context) -> Result<DguiVec2>;
[[nodiscard]] auto LastItemRect(const DguiContext& context) -> Result<DguiRect>;
[[nodiscard]] auto CurrentFramebufferScale(const DguiContext& context) -> Result<float>;
[[nodiscard]] auto ItemHovered(const DguiContext& context) noexcept -> bool;
[[nodiscard]] auto ItemActive(const DguiContext& context) noexcept -> bool;
[[nodiscard]] auto ItemActivated(const DguiContext& context) noexcept -> bool;
[[nodiscard]] auto ItemEdited(const DguiContext& context) noexcept -> bool;
[[nodiscard]] auto ItemId(const DguiContext& context) noexcept -> std::uint32_t;

[[nodiscard]] auto Dummy(const DguiContext& context, DguiVec2 size) -> Result<void>;
[[nodiscard]] auto Spacing(const DguiContext& context) -> Result<void>;
[[nodiscard]] auto NextInlineItem(const DguiContext& context) -> Result<void>;
[[nodiscard]] auto SetNextItemWidth(const DguiContext& context, float width) -> Result<void>;
[[nodiscard]] auto SetNextWindowPosition(const DguiContext& context, DguiVec2 position)
    -> Result<void>;
[[nodiscard]] auto SetNextWindowSize(const DguiContext& context, DguiVec2 size) -> Result<void>;
[[nodiscard]] auto SetItemDefaultFocus(const DguiContext& context) -> Result<void>;
[[nodiscard]] auto SetCursorScreenPosition(const DguiContext& context, DguiVec2 position)
    -> Result<void>;

enum class DguiPointerCursorShape : std::uint8_t {
    Arrow,
    ResizeNorthSouth,
    ResizeEastWest,
};

[[nodiscard]] auto SetPointerCursorShape(const DguiContext& context, DguiPointerCursorShape shape)
    -> Result<void>;

[[nodiscard]] auto TextLabel(const DguiContext& context, std::string_view text) -> Result<void>;
[[nodiscard]] auto TextDisabled(const DguiContext& context, std::string_view text) -> Result<void>;
[[nodiscard]] auto TextWrapped(const DguiContext& context, std::string_view text,
                               ui_theme::UiFontRole fontRole = ui_theme::UiFontRole::Ui)
    -> Result<void>;
[[nodiscard]] auto Separator(const DguiContext& context) -> Result<void>;
[[nodiscard]] auto SeparatorText(const DguiContext& context, std::string_view text) -> Result<void>;
[[nodiscard]] auto LabelValue(const DguiContext& context, std::string_view label,
                              std::string_view value) -> Result<void>;

struct DguiMenuItemDesc {
    std::string_view label{};
    std::string_view shortcut{};
    ui_theme::UiFontRole fontRole = ui_theme::UiFontRole::Ui;
    bool selected = false;
    bool disabled = false;
};

struct DguiMenuItemResult {
    bool activated = false;
};

using DguiTextInputFontSource = std::variant<ui_theme::UiFontRole, ui_theme::UiFontBinding>;

struct DguiTextInputDesc {
    DguiId id{};
    std::string_view placeholder{};
    char* buffer = nullptr;
    std::size_t bufferSize = 0;
    DguiTextInputFontSource font = ui_theme::UiFontRole::Ui;
    float width = 0.0F;
    DguiVec2 multilineSize{};
    bool multiline = false;
};

struct DguiDynamicTextInputDesc {
    DguiId id{};
    std::string_view placeholder{};
    std::string* value = nullptr;
    DguiTextInputFontSource font = ui_theme::UiFontRole::Ui;
    float width = 0.0F;
    bool focus = false;
    bool selectAll = false;
};

using DguiTextInputResult = DguiInteractionResult;

struct DguiSelectOptionDesc {
    DguiId id{};
    std::string_view label{};
    bool selected = false;
    ui_theme::UiFontRole fontRole = ui_theme::UiFontRole::Ui;
};

struct DguiSelectOptionResult {
    DguiInteractionResult interaction{};
    bool selected = false;
};

enum class DguiKey : std::uint8_t {
    Escape,
    A,
    E,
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
    UpArrow,
    DownArrow,
};

struct DguiKeyPressResult {
    bool pressed = false;
};

struct DguiInputState {
    bool textInputActive = false;
    bool shiftDown = false;
    bool ctrlDown = false;
    bool primaryPointerDown = false;
    bool primaryPointerPressed = false;
    bool primaryPointerReleased = false;
    // Pointer geometry is reported in framebuffer/screen coordinates. Scroll delta is a
    // backend-neutral per-frame input amount and must not be multiplied by DPI scale.
    DguiVec2 pointerPosition{};
    DguiVec2 pointerDelta{};
    DguiVec2 scrollDelta{};
    DguiPlatformViewportId pointerViewport{};
};

enum class DguiStylePreset : std::uint8_t {
    TransparentInput,
    Popup,
    ModalPopup,
    ChildList,
};

struct DguiStyleScopeDesc {
    DguiStylePreset preset = DguiStylePreset::TransparentInput;
    DguiVec2 padding{};
    std::uint32_t firstColor = 0;
    std::uint32_t secondColor = 0;
    std::uint32_t thirdColor = 0;
    std::uint32_t fourthColor = 0;
    float popupRounding = 4.0F;
    float scrollbarSize = 10.0F;
    float scrollbarRounding = 6.0F;
};

struct DguiPopupDesc {
    std::string_view stableId{};
    std::string_view title{};
    DguiVec2 initialSize{};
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

struct DguiPopupInteraction {
    bool visible = false;
    bool escapePressed = false;
    bool enterPressed = false;
};

struct DguiChildDesc {
    std::string_view stableId{};
    DguiVec2 size{};
    bool border = false;
    bool noScrollbar = false;
    /// Resets vertical scroll before this child begins; callers own one-shot request state.
    bool resetScrollToTop = false;
    /// Optional stable observation target for the native vertical scrollbar thumb geometry.
    std::string_view verticalScrollbarSemanticTarget{};
};

struct DguiTreeNodeDesc {
    DguiId id{};
    std::string_view label{};
    bool leaf = false;
    bool selected = false;
    bool defaultOpen = false;
};

struct DguiBoolEditDesc {
    DguiId id{};
    std::string_view label{};
    bool value = false;
};

struct DguiInt32EditDesc {
    DguiId id{};
    std::string_view label{};
    std::int32_t value = 0;
};

struct DguiFloatEditDesc {
    DguiId id{};
    std::string_view label{};
    float value = 0.0F;
};

struct DguiFloat3EditDesc {
    DguiId id{};
    std::string_view label{};
    math::float3 value{};
};

template <typename T> struct DguiEditResult {
    DguiInteractionResult interaction{};
    T value{};
};

class DguiGroupScope final {
  public:
    DguiGroupScope() = default;
    ~DguiGroupScope();
    DguiGroupScope(const DguiGroupScope&) = delete;
    auto operator=(const DguiGroupScope&) -> DguiGroupScope& = delete;
    DguiGroupScope(DguiGroupScope&& other) noexcept;
    auto operator=(DguiGroupScope&& other) noexcept -> DguiGroupScope&;

    [[nodiscard]] static auto Begin(const DguiContext& context) -> Result<DguiGroupScope>;
    [[nodiscard]] auto End() -> Result<void>;

  private:
    const DguiContext* context_ = nullptr;
    std::uint64_t scopeId_ = 0;
    bool active_ = false;
};

class DguiDisabledScope final {
  public:
    DguiDisabledScope() = default;
    ~DguiDisabledScope();
    DguiDisabledScope(const DguiDisabledScope&) = delete;
    auto operator=(const DguiDisabledScope&) -> DguiDisabledScope& = delete;
    DguiDisabledScope(DguiDisabledScope&& other) noexcept;
    auto operator=(DguiDisabledScope&& other) noexcept -> DguiDisabledScope&;

    [[nodiscard]] static auto Begin(const DguiContext& context) -> Result<DguiDisabledScope>;
    [[nodiscard]] auto End() -> Result<void>;
    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }

  private:
    const DguiContext* context_ = nullptr;
    std::uint64_t scopeId_ = 0;
    bool active_ = false;
};

class DguiStyleScope final {
  public:
    DguiStyleScope() = default;
    ~DguiStyleScope();
    DguiStyleScope(const DguiStyleScope&) = delete;
    auto operator=(const DguiStyleScope&) -> DguiStyleScope& = delete;
    DguiStyleScope(DguiStyleScope&& other) noexcept;
    auto operator=(DguiStyleScope&& other) noexcept -> DguiStyleScope&;

    [[nodiscard]] static auto Begin(const DguiContext& context, const DguiStyleScopeDesc& desc)
        -> Result<DguiStyleScope>;
    [[nodiscard]] auto End() -> Result<void>;
    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }

  private:
    const DguiContext* context_ = nullptr;
    std::uint8_t nativeStyleToken_ = 0;
    std::uint64_t scopeId_ = 0;
    bool active_ = false;
};

class DguiPopupScope final {
  public:
    DguiPopupScope() = default;
    ~DguiPopupScope();
    DguiPopupScope(const DguiPopupScope&) = delete;
    auto operator=(const DguiPopupScope&) -> DguiPopupScope& = delete;
    DguiPopupScope(DguiPopupScope&& other) noexcept;
    auto operator=(DguiPopupScope&& other) noexcept -> DguiPopupScope&;

    [[nodiscard]] static auto Begin(const DguiContext& context, const DguiPopupDesc& desc)
        -> Result<DguiPopupScope>;
    [[nodiscard]] static auto BeginModal(const DguiContext& context, const DguiPopupDesc& desc)
        -> Result<DguiPopupScope>;
    [[nodiscard]] auto IsVisible() const noexcept -> bool { return interaction_.visible; }
    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }
    [[nodiscard]] auto Interaction() const noexcept -> const DguiPopupInteraction& {
        return interaction_;
    }
    [[nodiscard]] auto End() -> Result<void>;

  private:
    const DguiContext* context_ = nullptr;
    std::uint64_t scopeId_ = 0;
    bool active_ = false;
    DguiSemanticScopeKind scopeKind_ = DguiSemanticScopeKind::Popup;
    std::uint8_t scopeVariant_ = 0;
    DguiPopupInteraction interaction_{};
};

class DguiChildScope final {
  public:
    DguiChildScope() = default;
    ~DguiChildScope();
    DguiChildScope(const DguiChildScope&) = delete;
    auto operator=(const DguiChildScope&) -> DguiChildScope& = delete;
    DguiChildScope(DguiChildScope&& other) noexcept;
    auto operator=(DguiChildScope&& other) noexcept -> DguiChildScope&;

    [[nodiscard]] static auto Begin(const DguiContext& context, const DguiChildDesc& desc)
        -> Result<DguiChildScope>;
    [[nodiscard]] auto IsVisible() const noexcept -> bool { return visible_; }
    [[nodiscard]] auto End() -> Result<void>;

  private:
    const DguiContext* context_ = nullptr;
    std::uint64_t scopeId_ = 0;
    bool active_ = false;
    bool visible_ = false;
};

class DguiMenuBarScope final {
  public:
    DguiMenuBarScope() = default;
    ~DguiMenuBarScope();
    DguiMenuBarScope(const DguiMenuBarScope&) = delete;
    auto operator=(const DguiMenuBarScope&) -> DguiMenuBarScope& = delete;
    DguiMenuBarScope(DguiMenuBarScope&& other) noexcept;
    auto operator=(DguiMenuBarScope&& other) noexcept -> DguiMenuBarScope&;

    [[nodiscard]] static auto Begin(const DguiContext& context) -> Result<DguiMenuBarScope>;
    [[nodiscard]] auto IsVisible() const noexcept -> bool { return visible_; }
    [[nodiscard]] auto End() -> Result<void>;

  private:
    const DguiContext* context_ = nullptr;
    std::uint64_t scopeId_ = 0;
    bool active_ = false;
    bool visible_ = false;
};

class DguiMenuScope final {
  public:
    DguiMenuScope() = default;
    ~DguiMenuScope();
    DguiMenuScope(const DguiMenuScope&) = delete;
    auto operator=(const DguiMenuScope&) -> DguiMenuScope& = delete;
    DguiMenuScope(DguiMenuScope&& other) noexcept;
    auto operator=(DguiMenuScope&& other) noexcept -> DguiMenuScope&;

    [[nodiscard]] static auto Begin(const DguiContext& context, std::string_view label,
                                    ui_theme::UiFontRole fontRole = ui_theme::UiFontRole::Ui)
        -> Result<DguiMenuScope>;
    [[nodiscard]] auto IsVisible() const noexcept -> bool { return visible_; }
    [[nodiscard]] auto End() -> Result<void>;

  private:
    const DguiContext* context_ = nullptr;
    std::uint64_t scopeId_ = 0;
    bool active_ = false;
    bool visible_ = false;
};

[[nodiscard]] auto MenuItem(const DguiContext& context, const DguiMenuItemDesc& desc)
    -> Result<DguiMenuItemResult>;
[[nodiscard]] auto TextInput(const DguiContext& context, const DguiTextInputDesc& desc)
    -> Result<DguiTextInputResult>;
[[nodiscard]] auto TextInput(const DguiContext& context, const DguiDynamicTextInputDesc& desc)
    -> Result<DguiTextInputResult>;
[[nodiscard]] auto SelectOption(const DguiContext& context, const DguiSelectOptionDesc& desc)
    -> Result<DguiSelectOptionResult>;
[[nodiscard]] auto KeyPressed(const DguiContext& context, DguiKey key, bool repeat = true)
    -> Result<DguiKeyPressResult>;
[[nodiscard]] auto QueryInputState(const DguiContext& context) -> Result<DguiInputState>;
[[nodiscard]] auto OpenPopup(const DguiContext& context, std::string_view id) -> Result<void>;
[[nodiscard]] auto ClosePopup(const DguiContext& context, std::string_view id) -> Result<void>;
[[nodiscard]] auto CloseCurrentPopup(const DguiContext& context) -> Result<void>;
[[nodiscard]] auto IsPopupOpen(const DguiContext& context, std::string_view id) -> Result<bool>;
[[nodiscard]] auto BoolEdit(const DguiContext& context, const DguiBoolEditDesc& desc)
    -> Result<DguiEditResult<bool>>;
[[nodiscard]] auto Int32Edit(const DguiContext& context, const DguiInt32EditDesc& desc)
    -> Result<DguiEditResult<std::int32_t>>;
[[nodiscard]] auto FloatEdit(const DguiContext& context, const DguiFloatEditDesc& desc)
    -> Result<DguiEditResult<float>>;
[[nodiscard]] auto Float3Edit(const DguiContext& context, const DguiFloat3EditDesc& desc)
    -> Result<DguiEditResult<math::float3>>;

class DguiTreeNodeScope final {
  public:
    DguiTreeNodeScope() = default;
    ~DguiTreeNodeScope();
    DguiTreeNodeScope(const DguiTreeNodeScope&) = delete;
    auto operator=(const DguiTreeNodeScope&) -> DguiTreeNodeScope& = delete;
    DguiTreeNodeScope(DguiTreeNodeScope&& other) noexcept;
    auto operator=(DguiTreeNodeScope&& other) noexcept -> DguiTreeNodeScope&;

    [[nodiscard]] static auto Begin(const DguiContext& context, const DguiTreeNodeDesc& desc)
        -> Result<DguiTreeNodeScope>;
    [[nodiscard]] auto IsOpen() const noexcept -> bool { return open_; }
    [[nodiscard]] auto WasClicked() const noexcept -> bool { return clicked_; }
    [[nodiscard]] auto End() -> Result<void>;

  private:
    const DguiContext* context_ = nullptr;
    std::uint64_t scopeId_ = 0;
    bool active_ = false;
    bool open_ = false;
    bool clicked_ = false;
    bool popRequired_ = false;
    DguiIdScope idScope_{};
};

[[nodiscard]] auto PackColor(const math::float4& color) noexcept -> std::uint32_t;

} // namespace duct::dgui
