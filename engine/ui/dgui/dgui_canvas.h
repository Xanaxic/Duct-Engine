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

class Frame;

namespace detail {
struct CanvasAccess;
}

enum class CanvasLayer : std::uint8_t {
    Window = 0,
    Foreground,
};

enum class RectRoundedCorners : std::uint8_t {
    All = 0,
    Top,
};

struct UvRect {
    float u0 = 0.0F;
    float v0 = 0.0F;
    float u1 = 1.0F;
    float v1 = 1.0F;
};

struct HitTargetDesc {
    Id id{};
    Rect rect{};
    bool disabled = false;
    bool allowOverlap = false;
};

using HitTargetResult = InteractionResult;

struct DragDropPayload {
    std::vector<std::byte> bytes;
    Vec2 pointerPosition;
};

struct CanvasClipScopeDesc {
    Vec2 min{};
    Vec2 max{};
    bool intersect = true;
};

enum class TextElideMode : std::uint8_t {
    End,
    Middle,
};

struct TextElideResult {
    std::string text;
    bool elided = false;
};

class CanvasClipScope final {
  public:
    CanvasClipScope() = default;
    ~CanvasClipScope();

    CanvasClipScope(const CanvasClipScope&) = delete;
    auto operator=(const CanvasClipScope&) -> CanvasClipScope& = delete;
    CanvasClipScope(CanvasClipScope&& other) noexcept;
    auto operator=(CanvasClipScope&& other) noexcept -> CanvasClipScope&;

    [[nodiscard]] auto IsActive() const noexcept -> bool { return canvas_ != nullptr; }
    [[nodiscard]] auto End() -> Result<void>;
    void Reset() noexcept;

  private:
    friend class Canvas;

    CanvasClipScope(class Canvas& canvas, std::uint64_t scopeId) noexcept;

    class Canvas* canvas_ = nullptr;
    std::uint64_t scopeId_ = 0;
};

/// DGUI's bounded canvas adapter for bespoke product surfaces.
///
/// A canvas binds at creation to its frame, host frame serial, active native window and the draw
/// list of its layer. Every draw operation re-validates that binding; it fails explicitly after the
/// frame ends or aborts, after a frame serial change, or whenever the active native window or draw
/// list differs. A nested child window is a different native window, so a parent canvas cannot
/// draw while that child is current; after the child closes, the same parent canvas may draw
/// again in the window that created it. Drawing into any other native window requires
/// `CreateForActiveWindow()` (same frame and layer, rebound window) or a new `Canvas::Create()`
/// inside that window.
///
/// The adapter deliberately exposes Duct-owned geometry, colors, font
/// bindings, texture handles and interaction results only. Native draw-list,
/// popup, child-window and style calls are implemented in dgui_canvas.cpp.
/// Product/app code must never include the native UI header to draw a custom
/// surface.
class Canvas final {
  public:
    Canvas() = default;
    ~Canvas() = default;

    Canvas(const Canvas&) = delete;
    auto operator=(const Canvas&) -> Canvas& = delete;
    Canvas(Canvas&&) noexcept = default;
    auto operator=(Canvas&&) noexcept -> Canvas& = default;

    [[nodiscard]] static auto Create(Frame& frame,
                                     CanvasLayer layer = CanvasLayer::Window)
        -> Result<Canvas>;
    /// Binds drawing to the current native window while keeping this canvas frame and layer.
    [[nodiscard]] auto CreateForActiveWindow() const -> Result<Canvas>;

    [[nodiscard]] auto HostFrameSerial() const noexcept -> std::uint64_t {
        return hostFrameSerial_;
    }
    [[nodiscard]] auto Layer() const noexcept -> CanvasLayer { return layer_; }

    [[nodiscard]] auto MeasureText(const ui_theme::FontBinding& font, std::string_view text) const
        -> Result<Vec2>;
    // Compatibility assertion for bespoke surfaces that still carry an authored expected size.
    // The expected size must match font.sizePx; DGUI never rescales a baked font binding.
    [[nodiscard]] auto MeasureText(const ui_theme::FontBinding& font, float expectedDrawSizePx,
                                   std::string_view text) const -> Result<Vec2>;
    [[nodiscard]] auto ElideText(const ui_theme::FontBinding& font, std::string_view text,
                                 float maximumWidth, TextElideMode mode) const
        -> Result<TextElideResult>;
    [[nodiscard]] auto FramebufferScale() const noexcept -> float;
    [[nodiscard]] auto CursorScreenPosition() const noexcept -> Vec2;
    [[nodiscard]] auto ContentRegionAvailable() const noexcept -> Vec2;
    [[nodiscard]] auto WindowPosition() const noexcept -> Vec2;
    [[nodiscard]] auto WindowSize() const noexcept -> Vec2;
    [[nodiscard]] auto ItemSpacingX() const noexcept -> float;

    /// Publishes owned payload bytes for the last native item while it is being dragged.
    [[nodiscard]] auto PublishDragDropSource(std::string_view type,
                                             std::span<const std::byte> bytes,
                                             std::string_view preview) -> Result<bool>;
    /// Uses native window and rectangle arbitration without creating a pointer hit item.
    [[nodiscard]] auto AcceptDragDrop(Id id, Rect rect, std::string_view type)
        -> Result<std::optional<DragDropPayload>>;
    [[nodiscard]] auto HitTarget(const HitTargetDesc& desc) -> Result<HitTargetResult>;
    [[nodiscard]] auto BeginClipScope(const CanvasClipScopeDesc& desc)
        -> Result<CanvasClipScope>;

    [[nodiscard]] auto
    AddRectFilled(Vec2 min, Vec2 max, Color color, float rounding = 0.0F,
                  RectRoundedCorners roundedCorners = RectRoundedCorners::All)
        -> Result<void>;
    [[nodiscard]] auto AddRectFilledMultiColor(Vec2 min, Vec2 max, Color upperLeft,
                                               Color upperRight, Color lowerRight,
                                               Color lowerLeft) -> Result<void>;
    [[nodiscard]] auto AddRect(Vec2 min, Vec2 max, Color color, float rounding = 0.0F,
                               float thickness = 1.0F) -> Result<void>;
    [[nodiscard]] auto AddLine(Vec2 start, Vec2 end, Color color,
                               float thickness = 1.0F) -> Result<void>;
    [[nodiscard]] auto AddCircleFilled(Vec2 center, float radius, Color color,
                                       int segments = 0) -> Result<void>;
    [[nodiscard]] auto AddCircle(Vec2 center, float radius, Color color, int segments = 0,
                                 float thickness = 1.0F) -> Result<void>;
    [[nodiscard]] auto AddEllipseFilled(Vec2 center, Vec2 radius, Color color,
                                        float rotation = 0.0F, int segments = 0) -> Result<void>;
    [[nodiscard]] auto AddBezierCubic(Vec2 start, Vec2 control1, Vec2 control2,
                                      Vec2 end, Color color, float thickness,
                                      int segments = 0) -> Result<void>;
    [[nodiscard]] auto AddConvexPolygonFilled(std::span<const Vec2> points, Color color)
        -> Result<void>;
    [[nodiscard]] auto AddText(const ui_theme::FontBinding& font, Vec2 position,
                               Color color, std::string_view text) -> Result<void>;
    [[nodiscard]] auto AddText(const ui_theme::FontBinding& font, float expectedDrawSizePx,
                               Vec2 position, Color color, std::string_view text)
        -> Result<void>;
    [[nodiscard]] auto AddTextClipped(const ui_theme::FontBinding& font, Vec2 position,
                                      Color color, std::string_view text, Vec2 clipMin,
                                      Vec2 clipMax) -> Result<void>;
    [[nodiscard]] auto AddImage(ui_runtime::UiTextureHandle texture, Vec2 min, Vec2 max,
                                UvRect uv, Color tint) -> Result<void>;
    [[nodiscard]] auto AddIcon(ui_theme::EditorIconRole role, Vec2 min, Vec2 max,
                               Color tint) -> Result<void>;
    [[nodiscard]] auto AddImageQuad(ui_runtime::UiTextureHandle texture, Vec2 p0, Vec2 p1,
                                    Vec2 p2, Vec2 p3, UvRect uv, Color tint)
        -> Result<void>;

  private:
    friend class CanvasClipScope;
    friend struct detail::CanvasAccess;

    [[nodiscard]] auto ValidateActive(std::string_view operation) const -> Result<void>;
    void PushClipRectNative(Vec2 min, Vec2 max, bool intersect);

    Frame* frame_ = nullptr;
    std::uint64_t hostFrameSerial_ = 0;
    CanvasLayer layer_ = CanvasLayer::Window;
    // Opaque native window / draw-list tokens. Typed only in dgui_canvas.cpp.
    void* nativeWindow_ = nullptr;
    void* nativeDrawList_ = nullptr;
};

[[nodiscard]] auto MeasureText(const ui_theme::FontBinding& font, std::string_view text)
    -> Result<Vec2>;

} // namespace duct::dgui
