#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"

#include <cstdint>
#include <string_view>

namespace duct::dgui {

struct DguiId {
    std::string_view value{};

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return !value.empty(); }
};

struct DguiInteractionResult {
    bool pressed = false;
    bool contextPressed = false;
    bool doublePressed = false;
    bool hovered = false;
    bool active = false;
    bool focused = false;
    bool edited = false;
    bool deactivated = false;
    bool deactivatedAfterEdit = false;
};

class DguiIdScope final {
  public:
    DguiIdScope() = default;
    ~DguiIdScope();

    DguiIdScope(const DguiIdScope&) = delete;
    auto operator=(const DguiIdScope&) -> DguiIdScope& = delete;
    DguiIdScope(DguiIdScope&& other) noexcept;
    auto operator=(DguiIdScope&& other) noexcept -> DguiIdScope&;

    [[nodiscard]] static auto Begin(const DguiContext& context, DguiId id) -> Result<DguiIdScope>;
    [[nodiscard]] auto End() -> Result<void>;
    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }

  private:
    const DguiContext* context_ = nullptr;
    std::uint64_t scopeId_ = 0;
    bool active_ = false;
};

} // namespace duct::dgui
