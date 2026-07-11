#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>
#include <string_view>

namespace duct::dgui {

class DguiFrame;

using DguiColor = std::uint32_t;

struct DguiUvRect {
    float u0 = 0.0F;
    float v0 = 0.0F;
    float u1 = 1.0F;
    float v1 = 1.0F;
};

struct DguiHitTargetDesc {
    std::string_view stableId{};
    DguiRect rect{};
    bool disabled = false;
};

struct DguiHitTargetResult {
    bool pressed = false;
    bool hovered = false;
    bool active = false;
};

struct DguiCanvasClipScopeDesc {
    DguiVec2 min{};
    DguiVec2 max{};
    bool intersect = true;
};

class DguiCanvasClipScope final {
  public:
    DguiCanvasClipScope() = default;
    ~DguiCanvasClipScope();

    DguiCanvasClipScope(const DguiCanvasClipScope&) = delete;
    auto operator=(const DguiCanvasClipScope&) -> DguiCanvasClipScope& = delete;
    DguiCanvasClipScope(DguiCanvasClipScope&& other) noexcept;
    auto operator=(DguiCanvasClipScope&& other) noexcept -> DguiCanvasClipScope&;

    [[nodiscard]] auto IsActive() const noexcept -> bool { return canvas_ != nullptr; }
    void Reset() noexcept;

  private:
    friend class DguiCanvas;

    explicit DguiCanvasClipScope(class DguiCanvas& canvas) noexcept;

    class DguiCanvas* canvas_ = nullptr;
};

/// DGUI's bounded canvas adapter for bespoke product surfaces.
///
/// The adapter deliberately exposes Duct-owned geometry, colors, font
/// bindings, texture handles and interaction results only. Native draw-list,
/// popup, child-window and style calls are implemented in dgui_canvas.cpp.
/// Product/app code must never include the native UI header to draw a custom
/// surface.
class DguiCanvas final {
  public:
    DguiCanvas() = default;
    ~DguiCanvas() = default;

    DguiCanvas(const DguiCanvas&) = delete;
    auto operator=(const DguiCanvas&) -> DguiCanvas& = delete;
    DguiCanvas(DguiCanvas&&) noexcept = default;
    auto operator=(DguiCanvas&&) noexcept -> DguiCanvas& = default;

    [[nodiscard]] static auto Create(DguiFrame& frame) -> Result<DguiCanvas>;

    [[nodiscard]] auto HostFrameSerial() const noexcept -> std::uint64_t {
        return hostFrameSerial_;
    }

    [[nodiscard]] auto MeasureText(const ui_theme::UiFontBinding& font, std::string_view text) const
        -> DguiVec2;
    [[nodiscard]] auto FramebufferScale() const noexcept -> float;
    [[nodiscard]] auto CursorScreenPosition() const noexcept -> DguiVec2;
    [[nodiscard]] auto ContentRegionAvailable() const noexcept -> DguiVec2;
    [[nodiscard]] auto WindowPosition() const noexcept -> DguiVec2;
    [[nodiscard]] auto WindowSize() const noexcept -> DguiVec2;
    [[nodiscard]] auto ItemSpacingX() const noexcept -> float;

    [[nodiscard]] auto HitTarget(const DguiHitTargetDesc& desc) -> Result<DguiHitTargetResult>;
    [[nodiscard]] auto BeginClipScope(const DguiCanvasClipScopeDesc& desc)
        -> Result<DguiCanvasClipScope>;

    [[nodiscard]] auto AddRectFilled(DguiVec2 min, DguiVec2 max, DguiColor color,
                                     float rounding = 0.0F) -> Result<void>;
    [[nodiscard]] auto AddRect(DguiVec2 min, DguiVec2 max, DguiColor color, float rounding = 0.0F,
                               float thickness = 1.0F) -> Result<void>;
    [[nodiscard]] auto AddLine(DguiVec2 start, DguiVec2 end, DguiColor color,
                               float thickness = 1.0F) -> Result<void>;
    [[nodiscard]] auto AddCircleFilled(DguiVec2 center, float radius, DguiColor color)
        -> Result<void>;
    [[nodiscard]] auto AddText(const ui_theme::UiFontBinding& font, DguiVec2 position,
                               DguiColor color, std::string_view text) -> Result<void>;
    [[nodiscard]] auto AddTextClipped(const ui_theme::UiFontBinding& font, DguiVec2 position,
                                      DguiColor color, std::string_view text, DguiVec2 clipMin,
                                      DguiVec2 clipMax) -> Result<void>;
    [[nodiscard]] auto AddImage(ui_runtime::UiTextureHandle texture, DguiVec2 min, DguiVec2 max,
                                DguiUvRect uv, DguiColor tint) -> Result<void>;
    [[nodiscard]] auto AddImageQuad(ui_runtime::UiTextureHandle texture, DguiVec2 p0, DguiVec2 p1,
                                    DguiVec2 p2, DguiVec2 p3, DguiUvRect uv, DguiColor tint)
        -> Result<void>;

    [[nodiscard]] auto SetCursorScreenPosition(DguiVec2 position) -> Result<void>;
    [[nodiscard]] auto SetNextItemWidth(float width) -> Result<void>;
    [[nodiscard]] auto SetNextWindowPosition(DguiVec2 position) -> Result<void>;
    [[nodiscard]] auto SetNextWindowSize(DguiVec2 size) -> Result<void>;
    [[nodiscard]] auto Spacing() -> Result<void>;
    [[nodiscard]] auto Dummy(DguiVec2 size) -> Result<void>;

  private:
    friend class DguiCanvasClipScope;

    [[nodiscard]] auto ValidateActiveCanvas(std::string_view operation) const -> Result<void>;
    void PushClipRectNative(DguiVec2 min, DguiVec2 max, bool intersect);
    void PopClipRectNative();

    DguiFrame* frame_ = nullptr;
    std::uint64_t hostFrameSerial_ = 0;
};

[[nodiscard]] auto MeasureText(const ui_theme::UiFontBinding& font, std::string_view text)
    -> Result<DguiVec2>;

} // namespace duct::dgui
