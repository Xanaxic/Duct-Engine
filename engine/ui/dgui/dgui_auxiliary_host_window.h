#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_platform_viewport.h"

#include <optional>
#include <string_view>

namespace duct::dgui {

struct AuxiliaryHostWindowDesc {
    std::string_view stableId;
    std::string_view title;
    Vec2 initialPosition{};
    Vec2 initialSize{};
    Vec2 minimumSize{};
    float chromeInset = 0.0F;
    // One explicit placement request. Initial geometry remains first-use-only.
    std::optional<Rect> requestedPlacement{};
};

struct AuxiliaryHostWindowResult {
    bool visible = false;
    bool focused = false;
    bool closeRequested = false;
    bool platformWindowReady = false;
    PlatformViewportId platformViewport;
    float dpiScale = 1.0F;
    Rect windowRect{};
    Rect chromeRect{};
    Rect contentRect{};
    std::optional<Rect> monitorWorkArea{};
    bool platformPlacementSynchronized = false;
};

[[nodiscard]] auto ValidateAuxiliaryHostWindowDesc(const AuxiliaryHostWindowDesc& desc)
    -> Result<void>;

class AuxiliaryHostWindowScope final {
  public:
    AuxiliaryHostWindowScope() = default;
    ~AuxiliaryHostWindowScope();

    AuxiliaryHostWindowScope(const AuxiliaryHostWindowScope&) = delete;
    auto operator=(const AuxiliaryHostWindowScope&) -> AuxiliaryHostWindowScope& = delete;
    AuxiliaryHostWindowScope(AuxiliaryHostWindowScope&& other) noexcept;
    auto operator=(AuxiliaryHostWindowScope&& other) noexcept -> AuxiliaryHostWindowScope&;

    [[nodiscard]] static auto Begin(const Context& context, const AuxiliaryHostWindowDesc& desc)
        -> Result<AuxiliaryHostWindowScope>;

    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }
    [[nodiscard]] auto FrameResult() const noexcept -> const AuxiliaryHostWindowResult& {
        return result_;
    }
    [[nodiscard]] auto End() -> Result<AuxiliaryHostWindowResult>;

  private:
    const Context* context_ = nullptr;
    std::uint64_t semanticScopeId_ = 0;
    AuxiliaryHostWindowResult result_{};
    bool active_ = false;
};

} // namespace duct::dgui
