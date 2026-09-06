#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct::dgui {

class DguiFrame;

namespace detail {
struct DguiCanvasAccess;
}

enum class DguiCanvasLayer : std::uint8_t {
    Window = 0,
    Foreground,
};

enum class DguiRectRoundedCorners : std::uint8_t {
    All = 0,
    Top,
};

struct DguiUvRect {
    float u0 = 0.0F;
    float v0 = 0.0F;
    float u1 = 1.0F;
    float v1 = 1.0F;
};

struct DguiHitTargetDesc {
    DguiId id{};
    DguiRect rect{};
    bool disabled = false;
    bool allowOverlap = false;
};

using DguiHitTargetResult = DguiInteractionResult;

struct DguiDragDropPayload {
    std::vector<std::byte> bytes;
    DguiVec2 pointerPosition;
};

struct DguiCanvasClipScopeDesc {
    DguiVec2 min{};
    DguiVec2 max{};
    bool intersect = true;
};

enum class DguiTextElideMode : std::uint8_t {
    End,
    Middle,
};

struct DguiTextElideResult {
    std::string text;
    bool elided = false;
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
    [[nodiscard]] auto End() -> Result<void>;
    void Reset() noexcept;

  private:
    friend class DguiCanvas;

    DguiCanvasClipScope(class DguiCanvas& canvas, std::uint64_t scopeId) noexcept;

    class DguiCanvas* canvas_ = nullptr;
    std::uint64_t scopeId_ = 0;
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

    [[nodiscard]] static auto Create(DguiFrame& frame,
                                     DguiCanvasLayer layer = DguiCanvasLayer::Window)
        -> Result<DguiCanvas>;
    /// Binds drawing to the current native window while keeping this canvas frame and layer.
    [[nodiscard]] auto CreateForActiveWindow() const -> Result<DguiCanvas>;

    [[nodiscard]] auto HostFrameSerial() const noexcept -> std::uint64_t {
        return hostFrameSerial_;
    }
    [[nodiscard]] auto Layer() const noexcept -> DguiCanvasLayer { return layer_; }

    [[nodiscard]] auto MeasureText(const ui_theme::UiFontBinding& font, std::string_view text) const
        -> Result<DguiVec2>;
    // Compatibility assertion for bespoke surfaces that still carry an authored expected size.
    // The expected size must match font.sizePx; DGUI never rescales a baked font binding.
    [[nodiscard]] auto MeasureText(const ui_theme::UiFontBinding& font, float expectedDrawSizePx,
                                   std::string_view text) const -> Result<DguiVec2>;
    [[nodiscard]] auto ElideText(const ui_theme::UiFontBinding& font, std::string_view text,
                                 float maximumWidth, DguiTextElideMode mode) const
        -> Result<DguiTextElideResult>;
    [[nodiscard]] auto FramebufferScale() const noexcept -> float;
    [[nodiscard]] auto CursorScreenPosition() const noexcept -> DguiVec2;
    [[nodiscard]] auto ContentRegionAvailable() const noexcept -> DguiVec2;
    [[nodiscard]] auto WindowPosition() const noexcept -> DguiVec2;
    [[nodiscard]] auto WindowSize() const noexcept -> DguiVec2;
    [[nodiscard]] auto ItemSpacingX() const noexcept -> float;

    /// Publishes owned payload bytes for the last native item while it is being dragged.
    [[nodiscard]] auto PublishDragDropSource(std::string_view type,
                                             std::span<const std::byte> bytes,
                                             std::string_view preview) -> Result<bool>;
    /// Uses native window and rectangle arbitration without creating a pointer hit item.
    [[nodiscard]] auto AcceptDragDrop(DguiId id, DguiRect rect, std::string_view type)
        -> Result<std::optional<DguiDragDropPayload>>;
    [[nodiscard]] auto HitTarget(const DguiHitTargetDesc& desc) -> Result<DguiHitTargetResult>;
    [[nodiscard]] auto BeginClipScope(const DguiCanvasClipScopeDesc& desc)
        -> Result<DguiCanvasClipScope>;

    [[nodiscard]] auto
    AddRectFilled(DguiVec2 min, DguiVec2 max, DguiColor color, float rounding = 0.0F,
                  DguiRectRoundedCorners roundedCorners = DguiRectRoundedCorners::All)
        -> Result<void>;
    [[nodiscard]] auto AddRectFilledMultiColor(DguiVec2 min, DguiVec2 max, DguiColor upperLeft,
                                               DguiColor upperRight, DguiColor lowerRight,
                                               DguiColor lowerLeft) -> Result<void>;
    [[nodiscard]] auto AddRect(DguiVec2 min, DguiVec2 max, DguiColor color, float rounding = 0.0F,
                               float thickness = 1.0F) -> Result<void>;
    [[nodiscard]] auto AddLine(DguiVec2 start, DguiVec2 end, DguiColor color,
                               float thickness = 1.0F) -> Result<void>;
    [[nodiscard]] auto AddCircleFilled(DguiVec2 center, float radius, DguiColor color,
                                       int segments = 0) -> Result<void>;
    [[nodiscard]] auto AddCircle(DguiVec2 center, float radius, DguiColor color, int segments = 0,
                                 float thickness = 1.0F) -> Result<void>;
    [[nodiscard]] auto AddEllipseFilled(DguiVec2 center, DguiVec2 radius, DguiColor color,
                                        float rotation = 0.0F, int segments = 0) -> Result<void>;
    [[nodiscard]] auto AddBezierCubic(DguiVec2 start, DguiVec2 control1, DguiVec2 control2,
                                      DguiVec2 end, DguiColor color, float thickness,
                                      int segments = 0) -> Result<void>;
    [[nodiscard]] auto AddConvexPolygonFilled(std::span<const DguiVec2> points, DguiColor color)
        -> Result<void>;
    [[nodiscard]] auto AddText(const ui_theme::UiFontBinding& font, DguiVec2 position,
                               DguiColor color, std::string_view text) -> Result<void>;
    [[nodiscard]] auto AddText(const ui_theme::UiFontBinding& font, float expectedDrawSizePx,
                               DguiVec2 position, DguiColor color, std::string_view text)
        -> Result<void>;
    [[nodiscard]] auto AddTextClipped(const ui_theme::UiFontBinding& font, DguiVec2 position,
                                      DguiColor color, std::string_view text, DguiVec2 clipMin,
                                      DguiVec2 clipMax) -> Result<void>;
    [[nodiscard]] auto AddImage(ui_runtime::UiTextureHandle texture, DguiVec2 min, DguiVec2 max,
                                DguiUvRect uv, DguiColor tint) -> Result<void>;
    [[nodiscard]] auto AddIcon(ui_theme::EditorIconRole role, DguiVec2 min, DguiVec2 max,
                               DguiColor tint) -> Result<void>;
    [[nodiscard]] auto AddImageQuad(ui_runtime::UiTextureHandle texture, DguiVec2 p0, DguiVec2 p1,
                                    DguiVec2 p2, DguiVec2 p3, DguiUvRect uv, DguiColor tint)
        -> Result<void>;

  private:
    friend class DguiCanvasClipScope;
    friend struct detail::DguiCanvasAccess;

    [[nodiscard]] auto ValidateActiveCanvas(std::string_view operation) const -> Result<void>;
    void PushClipRectNative(DguiVec2 min, DguiVec2 max, bool intersect);

    DguiFrame* frame_ = nullptr;
    std::uint64_t hostFrameSerial_ = 0;
    DguiCanvasLayer layer_ = DguiCanvasLayer::Window;
    // Opaque native window / draw-list tokens. Typed only in dgui_canvas.cpp.
    void* nativeWindow_ = nullptr;
    void* nativeDrawList_ = nullptr;
};

[[nodiscard]] auto MeasureText(const ui_theme::UiFontBinding& font, std::string_view text)
    -> Result<DguiVec2>;

} // namespace duct::dgui
