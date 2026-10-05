#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"

#include <cstdint>

namespace duct::dgui {

enum class Align : std::uint8_t {
    Start,
    Center,
    End,
};

[[nodiscard]] auto IsFiniteRect(Rect rect) noexcept -> bool;
[[nodiscard]] auto IsFiniteNonEmptyRect(Rect rect) noexcept -> bool;
/// Half-open containment for hit tests: true only when both the rectangle and the point are
/// finite, with min inclusive and max exclusive.
[[nodiscard]] auto ContainsPoint(Rect rect, Vec2 point) noexcept -> bool;
[[nodiscard]] auto InsetRect(Rect rect, float left, float top, float right, float bottom) noexcept
    -> Rect;
[[nodiscard]] auto InsetRect(Rect rect, float horizontal, float vertical) noexcept -> Rect;
[[nodiscard]] auto CenterInRect(Rect outer, Vec2 size) noexcept -> Rect;
[[nodiscard]] auto AlignInRect(Rect outer, Vec2 size, Align horizontal, Align vertical) noexcept
    -> Rect;

class ColumnLayout final {
  public:
    [[nodiscard]] auto Take(float height) -> Result<Rect>;
    [[nodiscard]] auto Remaining() const noexcept -> Rect { return remaining_; }

  private:
    explicit ColumnLayout(Rect remaining) noexcept : remaining_(remaining) {}

    Rect remaining_{};

    friend auto Column(Rect rect) -> Result<ColumnLayout>;
};

[[nodiscard]] auto Column(Rect rect) -> Result<ColumnLayout>;

/// Left-to-right cursor over a fixed-height row. Every taken slice spans the full row height.
/// The row does not clip: slices may extend past max.x when the host is narrower than the
/// content, and the caller owns that overflow policy (clip scope, hiding, or a right-anchored
/// element drawn over it).
class RowLayout final {
  public:
    [[nodiscard]] auto Take(float width) noexcept -> Rect;
    void Skip(float width) noexcept;
    [[nodiscard]] auto Remaining() const noexcept -> Rect { return remaining_; }

  private:
    explicit RowLayout(Rect remaining) noexcept : remaining_(remaining) {}

    Rect remaining_{};

    friend auto Row(Rect rect) noexcept -> RowLayout;
};

/// `rect` must be finite and non-inverted.
[[nodiscard]] auto Row(Rect rect) noexcept -> RowLayout;

[[nodiscard]] auto SnapToPixel(float value) noexcept -> float;
[[nodiscard]] auto SnapRectToPixelGrid(Rect rect) noexcept -> Rect;
[[nodiscard]] auto SnapToFramebufferPixel(float value, float framebufferScale) noexcept -> float;
[[nodiscard]] auto SnapToFramebufferPixelGrid(Vec2 value, float framebufferScale) noexcept -> Vec2;
[[nodiscard]] auto SnapRectToFramebufferPixelGrid(Rect rect, float framebufferScale) noexcept
    -> Rect;

} // namespace duct::dgui
