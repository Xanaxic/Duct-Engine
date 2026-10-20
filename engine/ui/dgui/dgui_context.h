#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_style.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"
#include "engine/ui/ui_runtime/ui_frame_contract.h"

#include <cstdint>
#include <string_view>

namespace duct::dgui {

class Runtime;
class Context;
class Canvas;
class ChildScope;
class DockRuntime;
struct NumberEditDesc;
struct NumberEditResult;
enum class SemanticTargetKind : std::uint8_t;

namespace detail {
struct ContextAccess;
[[nodiscard]] auto BuildContext(Runtime& runtime, ui_runtime::HostFrameToken hostToken,
                                const ui_runtime::UiDrawContext& ui) -> Result<Context>;
} // namespace detail

struct Vec2 {
    float x = 0.0F;
    float y = 0.0F;
};

struct Rect {
    Vec2 min{};
    Vec2 max{};

    [[nodiscard]] constexpr auto Width() const noexcept -> float { return max.x - min.x; }
    [[nodiscard]] constexpr auto Height() const noexcept -> float { return max.y - min.y; }
};

namespace detail {
[[nodiscard]] auto RecordWidgetSemanticTarget(const Context& context, std::string_view id,
                                              Rect logicalRect) -> Result<void>;
}

enum class SemanticScopeKind : std::uint8_t {
    Group,
    Style,
    Popup,
    ModalPopup,
    Child,
    MenuBar,
    Menu,
    TreeNode,
    Clip,
    Disabled,
    Id,
    DockHost,
    DockPane,
    AuxiliaryHostWindow,
};

class Context final {
  public:
    [[nodiscard]] auto IsActive() const noexcept -> bool;
    [[nodiscard]] auto ResolveColor(ui_theme::ColorRole role) const -> Result<Color>;
    [[nodiscard]] auto ResolveFont(ui_theme::FontRole role) const -> Result<ui_theme::FontBinding>;
    [[nodiscard]] auto ResolveMetric(ui_theme::MetricRole role) const -> Result<float>;
    [[nodiscard]] auto ValidateIconRole(ui_theme::EditorIconRole role) const -> Result<void>;
    [[nodiscard]] auto LayoutScale() const -> Result<ui_runtime::LayoutScale>;
    [[nodiscard]] auto Style() const noexcept -> const dgui::Style& { return style_; }
    [[nodiscard]] auto HostFrameSerial() const noexcept -> std::uint64_t {
        return hostFrameSerial_;
    }
    // Stable for one initialized DGUI runtime generation. DPI rebuilds create a
    // new generation, allowing product caches to invalidate without native IDs.
    [[nodiscard]] auto RuntimeGeneration() const noexcept -> std::uint64_t {
        return runtimeGeneration_;
    }
    [[nodiscard]] auto RegisterSemanticScope(SemanticScopeKind kind, bool nativeEndRequired,
                                             std::uint8_t variant = 0, void* nativeTarget = nullptr,
                                             Rect clipRect = {}) const -> Result<std::uint64_t>;
    [[nodiscard]] auto CloseSemanticScope(std::uint64_t scopeId, SemanticScopeKind kind,
                                          bool nativeEndRequired, std::uint8_t variant = 0) const
        -> Result<void>;
    // Internal modal-policy bridge used by DGUI popup controls. Product code
    // must enter modals through PopupScope and OpenPopup.
    [[nodiscard]] auto ValidatePopupOpenRequest(std::string_view stableId) const -> Result<void>;
    [[nodiscard]] auto RegisterVisibleModal(std::string_view stableId, std::uint32_t nativeId) const
        -> Result<void>;
    [[nodiscard]] auto CloseActiveModal() const -> Result<void>;

  private:
    Context() = default;

    [[nodiscard]] auto RecordSemanticTarget(std::string_view id, SemanticTargetKind kind,
                                            Rect logicalRect) const -> Result<void>;
    [[nodiscard]] auto ClipHitRect(void* nativeTarget, Rect rect) const noexcept -> Rect;

    Runtime* runtime_ = nullptr;
    ui_runtime::UiDrawContext ui_{};
    dgui::Style style_{};
    std::uint64_t hostFrameSerial_ = 0;
    std::uint64_t runtimeGeneration_ = 0;

    friend auto detail::BuildContext(Runtime&, ui_runtime::HostFrameToken,
                                     const ui_runtime::UiDrawContext&) -> Result<Context>;
    friend struct detail::ContextAccess;
    friend class Frame;
    friend class Canvas;
    friend class ChildScope;
    friend class DockRuntime;
    friend auto detail::RecordWidgetSemanticTarget(const Context&, std::string_view, Rect)
        -> Result<void>;
    friend auto NumberEdit(const Context&, const NumberEditDesc&) -> Result<NumberEditResult>;
};

} // namespace duct::dgui
