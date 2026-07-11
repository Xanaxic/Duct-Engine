#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_style.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"
#include "engine/ui/ui_runtime/ui_frame_contract.h"

#include <cstdint>

namespace duct::dgui {

class DguiRuntime;
class DguiContext;

namespace detail {
[[nodiscard]] auto BuildDguiContext(DguiRuntime& runtime,
                                    ui_runtime::UiHostFrameToken hostToken,
                                    const ui_runtime::UiDrawContext& ui)
    -> Result<DguiContext>;
}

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

class DguiContext final {
  public:
    [[nodiscard]] auto IsActive() const noexcept -> bool;
    [[nodiscard]] auto Ui() const noexcept -> const ui_runtime::UiDrawContext* { return ui_; }
    [[nodiscard]] auto Style() const noexcept -> const DguiStyle& { return style_; }
    [[nodiscard]] auto HostFrameSerial() const noexcept -> std::uint64_t {
        return hostFrameSerial_;
    }

  private:
    DguiContext() = default;

    DguiRuntime* runtime_ = nullptr;
    const ui_runtime::UiDrawContext* ui_ = nullptr;
    DguiStyle style_{};
    std::uint64_t hostFrameSerial_ = 0;

    friend auto detail::BuildDguiContext(DguiRuntime&, ui_runtime::UiHostFrameToken,
                                         const ui_runtime::UiDrawContext&)
        -> Result<DguiContext>;
    friend class DguiFrame;
};

} // namespace duct::dgui
