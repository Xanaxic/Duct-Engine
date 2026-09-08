#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"

#include <cstdint>
#include <string_view>

namespace duct::dgui {

struct Id {
    std::string_view value{};

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return !value.empty(); }
};

struct InteractionResult {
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

class IdScope final {
  public:
    IdScope() = default;
    ~IdScope();

    IdScope(const IdScope&) = delete;
    auto operator=(const IdScope&) -> IdScope& = delete;
    IdScope(IdScope&& other) noexcept;
    auto operator=(IdScope&& other) noexcept -> IdScope&;

    [[nodiscard]] static auto Begin(const Context& context, Id id) -> Result<IdScope>;
    [[nodiscard]] auto End() -> Result<void>;
    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }

  private:
    const Context* context_ = nullptr;
    std::uint64_t scopeId_ = 0;
    bool active_ = false;
};

} // namespace duct::dgui
