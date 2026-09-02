#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_style.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"
#include "engine/ui/ui_runtime/ui_frame_contract.h"

#include <cstdint>
#include <string_view>

namespace duct::dgui {

class DguiRuntime;
class DguiContext;
class DguiChildScope;
class DguiDockRuntime;
enum class DguiSemanticTargetKind : std::uint8_t;

namespace detail {
struct DguiContextAccess;
[[nodiscard]] auto BuildDguiContext(DguiRuntime& runtime, ui_runtime::UiHostFrameToken hostToken,
                                    const ui_runtime::UiDrawContext& ui) -> Result<DguiContext>;
} // namespace detail

struct DguiVec2 {
    float x = 0.0F;
    float y = 0.0F;
};

struct DguiRect {
    DguiVec2 min{};
    DguiVec2 max{};

    [[nodiscard]] constexpr auto Width() const noexcept -> float { return max.x - min.x; }
    [[nodiscard]] constexpr auto Height() const noexcept -> float { return max.y - min.y; }
};

namespace detail {
[[nodiscard]] auto RecordWidgetSemanticTarget(const DguiContext& context, std::string_view id,
                                              DguiRect logicalRect) -> Result<void>;
}

enum class DguiSemanticScopeKind : std::uint8_t {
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

class DguiContext final {
  public:
    [[nodiscard]] auto IsActive() const noexcept -> bool;
    [[nodiscard]] auto ResolveColor(ui_theme::UiColorRole role) const -> Result<DguiColor>;
    [[nodiscard]] auto ResolveFont(ui_theme::UiFontRole role) const
        -> Result<ui_theme::UiFontBinding>;
    [[nodiscard]] auto ResolveMetric(ui_theme::UiMetricRole role) const -> Result<float>;
    [[nodiscard]] auto ValidateIconRole(ui_theme::EditorIconRole role) const -> Result<void>;
    [[nodiscard]] auto LayoutScale() const -> Result<ui_runtime::UiLayoutScale>;
    [[nodiscard]] auto Style() const noexcept -> const DguiStyle& { return style_; }
    [[nodiscard]] auto HostFrameSerial() const noexcept -> std::uint64_t {
        return hostFrameSerial_;
    }
    // Stable for one initialized DGUI runtime generation. DPI rebuilds create a
    // new generation, allowing product caches to invalidate without native IDs.
    [[nodiscard]] auto RuntimeGeneration() const noexcept -> std::uint64_t {
        return runtimeGeneration_;
    }
    [[nodiscard]] auto RegisterSemanticScope(DguiSemanticScopeKind kind, bool nativeEndRequired,
                                             std::uint8_t variant = 0,
                                             void* nativeTarget = nullptr) const
        -> Result<std::uint64_t>;
    [[nodiscard]] auto CloseSemanticScope(std::uint64_t scopeId, DguiSemanticScopeKind kind,
                                          bool nativeEndRequired, std::uint8_t variant = 0) const
        -> Result<void>;
    // Internal modal-policy bridge used by DGUI popup controls. Product code
    // must enter modals through DguiPopupScope and OpenPopup.
    [[nodiscard]] auto ValidatePopupOpenRequest(std::string_view stableId) const -> Result<void>;
    [[nodiscard]] auto RegisterVisibleModal(std::string_view stableId, std::uint32_t nativeId) const
        -> Result<void>;
    [[nodiscard]] auto CloseActiveModal() const -> Result<void>;

  private:
    DguiContext() = default;

    [[nodiscard]] auto RecordSemanticTarget(std::string_view id, DguiSemanticTargetKind kind,
                                            DguiRect logicalRect) const -> Result<void>;

    DguiRuntime* runtime_ = nullptr;
    ui_runtime::UiDrawContext ui_{};
    DguiStyle style_{};
    std::uint64_t hostFrameSerial_ = 0;
    std::uint64_t runtimeGeneration_ = 0;

    friend auto detail::BuildDguiContext(DguiRuntime&, ui_runtime::UiHostFrameToken,
                                         const ui_runtime::UiDrawContext&) -> Result<DguiContext>;
    friend struct detail::DguiContextAccess;
    friend class DguiFrame;
    friend class DguiChildScope;
    friend class DguiDockRuntime;
    friend auto detail::RecordWidgetSemanticTarget(const DguiContext&, std::string_view, DguiRect)
        -> Result<void>;
};

} // namespace duct::dgui
