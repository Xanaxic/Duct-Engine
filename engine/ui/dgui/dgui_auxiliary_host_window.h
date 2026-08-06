#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_platform_viewport.h"

#include <cstdint>
#include <string_view>

namespace duct::dgui {

enum class DguiAuxiliaryHostTaskbarMode : std::uint8_t {
    Normal,
    Utility,
};

struct DguiAuxiliaryHostWindowDesc {
    std::string_view stableId;
    std::string_view title;
    DguiVec2 initialPosition{};
    DguiVec2 initialSize{};
    float chromeInset = 0.0F;
    DguiAuxiliaryHostTaskbarMode taskbarMode = DguiAuxiliaryHostTaskbarMode::Normal;
};

struct DguiAuxiliaryHostWindowResult {
    bool visible = false;
    bool focused = false;
    bool closeRequested = false;
    bool platformWindowReady = false;
    DguiPlatformViewportId platformViewport;
    float dpiScale = 1.0F;
    DguiRect windowRect{};
    DguiRect chromeRect{};
    DguiRect contentRect{};
};

[[nodiscard]] auto ValidateDguiAuxiliaryHostWindowDesc(const DguiAuxiliaryHostWindowDesc& desc)
    -> Result<void>;

class DguiAuxiliaryHostWindowScope final {
  public:
    DguiAuxiliaryHostWindowScope() = default;
    ~DguiAuxiliaryHostWindowScope();

    DguiAuxiliaryHostWindowScope(const DguiAuxiliaryHostWindowScope&) = delete;
    auto operator=(const DguiAuxiliaryHostWindowScope&) -> DguiAuxiliaryHostWindowScope& = delete;
    DguiAuxiliaryHostWindowScope(DguiAuxiliaryHostWindowScope&& other) noexcept;
    auto operator=(DguiAuxiliaryHostWindowScope&& other) noexcept -> DguiAuxiliaryHostWindowScope&;

    [[nodiscard]] static auto Begin(const DguiContext& context,
                                    const DguiAuxiliaryHostWindowDesc& desc)
        -> Result<DguiAuxiliaryHostWindowScope>;

    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }
    [[nodiscard]] auto FrameResult() const noexcept -> const DguiAuxiliaryHostWindowResult& {
        return result_;
    }
    [[nodiscard]] auto End() -> Result<DguiAuxiliaryHostWindowResult>;

  private:
    const DguiContext* context_ = nullptr;
    std::uint64_t semanticScopeId_ = 0;
    DguiAuxiliaryHostWindowResult result_{};
    bool active_ = false;
};

} // namespace duct::dgui
