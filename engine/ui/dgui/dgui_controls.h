#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/vec3.h"
#include "engine/ui/dgui/dgui_context.h"

#include <cstdint>
#include <string_view>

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
[[nodiscard]] auto SameLine(const DguiContext& context) -> Result<void>;
[[nodiscard]] auto SetItemDefaultFocus(const DguiContext& context) -> Result<void>;
[[nodiscard]] auto SetCursorScreenPosition(const DguiContext& context, DguiVec2 position)
    -> Result<void>;

[[nodiscard]] auto TextUnformatted(const DguiContext& context, std::string_view text)
    -> Result<void>;
[[nodiscard]] auto TextDisabled(const DguiContext& context, std::string_view text) -> Result<void>;
[[nodiscard]] auto TextWrapped(const DguiContext& context, std::string_view text) -> Result<void>;
[[nodiscard]] auto Separator(const DguiContext& context) -> Result<void>;
[[nodiscard]] auto SeparatorText(const DguiContext& context, std::string_view text) -> Result<void>;
[[nodiscard]] auto LabelValue(const DguiContext& context, std::string_view label,
                              std::string_view value) -> Result<void>;

struct DguiMenuItemDesc {
    std::string_view label{};
    std::string_view shortcut{};
    bool selected = false;
    bool disabled = false;
};

struct DguiMenuItemResult {
    bool activated = false;
};

struct DguiTreeNodeDesc {
    std::string_view stableId{};
    std::string_view label{};
    bool leaf = false;
    bool selected = false;
    bool defaultOpen = false;
};

struct DguiDockspaceDesc {
    std::string_view stableId{};
    DguiVec2 size{};
};

struct DguiDockspaceResult {
    std::uint32_t nativeId = 0;
};

struct DguiBoolEditDesc {
    std::string_view stableId{};
    std::string_view label{};
    bool value = false;
};

struct DguiInt32EditDesc {
    std::string_view stableId{};
    std::string_view label{};
    std::int32_t value = 0;
};

struct DguiFloatEditDesc {
    std::string_view stableId{};
    std::string_view label{};
    float value = 0.0F;
};

struct DguiFloat3EditDesc {
    std::string_view stableId{};
    std::string_view label{};
    math::float3 value{};
};

template <typename T> struct DguiEditResult {
    bool changed = false;
    bool active = false;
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
    bool active_ = false;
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

    [[nodiscard]] static auto Begin(const DguiContext& context, std::string_view label)
        -> Result<DguiMenuScope>;
    [[nodiscard]] auto IsVisible() const noexcept -> bool { return visible_; }
    [[nodiscard]] auto End() -> Result<void>;

  private:
    const DguiContext* context_ = nullptr;
    bool active_ = false;
    bool visible_ = false;
};

[[nodiscard]] auto MenuItem(const DguiContext& context, const DguiMenuItemDesc& desc)
    -> Result<DguiMenuItemResult>;
[[nodiscard]] auto Dockspace(const DguiContext& context, const DguiDockspaceDesc& desc)
    -> Result<DguiDockspaceResult>;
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
    bool active_ = false;
    bool open_ = false;
    bool clicked_ = false;
    bool popRequired_ = false;
};

[[nodiscard]] auto PackColor(const math::float4& color) noexcept -> std::uint32_t;

} // namespace duct::dgui
