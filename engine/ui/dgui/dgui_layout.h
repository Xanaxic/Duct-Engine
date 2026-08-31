#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"

#include <cstdint>

namespace duct::dgui {

enum class DguiAlign : std::uint8_t {
    Start,
    Center,
    End,
};

[[nodiscard]] auto IsFiniteRect(DguiRect rect) noexcept -> bool;
[[nodiscard]] auto IsFiniteNonEmptyRect(DguiRect rect) noexcept -> bool;
[[nodiscard]] auto InsetRect(DguiRect rect, float left, float top, float right,
                             float bottom) noexcept -> DguiRect;
[[nodiscard]] auto InsetRect(DguiRect rect, float horizontal, float vertical) noexcept -> DguiRect;
[[nodiscard]] auto CenterInRect(DguiRect outer, DguiVec2 size) noexcept -> DguiRect;
[[nodiscard]] auto AlignInRect(DguiRect outer, DguiVec2 size, DguiAlign horizontal,
                               DguiAlign vertical) noexcept -> DguiRect;

class DguiColumn final {
  public:
    [[nodiscard]] auto Take(float height) -> Result<DguiRect>;
    [[nodiscard]] auto Remaining() const noexcept -> DguiRect { return remaining_; }

  private:
    explicit DguiColumn(DguiRect remaining) noexcept : remaining_(remaining) {}

    DguiRect remaining_{};

    friend auto Column(DguiRect rect) -> Result<DguiColumn>;
};

[[nodiscard]] auto Column(DguiRect rect) -> Result<DguiColumn>;

struct DguiSplit3Desc {
    DguiRect rect{};
    float leftWidth = 0.0F;
    float rightWidth = 0.0F;
    float gap = 0.0F;
};

struct DguiSplit3 {
    DguiRect left{};
    DguiRect center{};
    DguiRect right{};
};

struct DguiRowColumnsDesc {
    DguiRect rect{};
    float iconWidth = 56.0F;
    float versionWidth = 110.0F;
    float statusWidth = 150.0F;
    float chevronWidth = 24.0F;
    float gap = 12.0F;
};

struct DguiRowColumns {
    DguiRect icon{};
    DguiRect main{};
    DguiRect version{};
    DguiRect status{};
    DguiRect chevron{};
};

[[nodiscard]] auto SnapToPixel(float value) noexcept -> float;
[[nodiscard]] auto SnapRectToPixelGrid(DguiRect rect) noexcept -> DguiRect;
[[nodiscard]] auto SnapToFramebufferPixel(float value, float framebufferScale) noexcept -> float;
[[nodiscard]] auto SnapToFramebufferPixelGrid(DguiVec2 value, float framebufferScale) noexcept
    -> DguiVec2;
[[nodiscard]] auto SnapRectToFramebufferPixelGrid(DguiRect rect, float framebufferScale) noexcept
    -> DguiRect;
[[nodiscard]] auto Split3(const DguiSplit3Desc& desc) -> Result<DguiSplit3>;
[[nodiscard]] auto RowColumns(const DguiRowColumnsDesc& desc) -> Result<DguiRowColumns>;

} // namespace duct::dgui
