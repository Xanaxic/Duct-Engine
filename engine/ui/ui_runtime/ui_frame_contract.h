#pragma once

#include <cstdint>

namespace duct::imgui_backend {
class ImGuiBackend;
}

namespace duct::dgui {
class DguiFrame;
}

namespace duct::ui_runtime {

namespace detail {
class UiFrameContractTestAccess;
}

class UiHostFrameToken final {
  public:
    UiHostFrameToken() = default;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return serial_ != 0; }
    [[nodiscard]] constexpr auto Serial() const noexcept -> std::uint64_t { return serial_; }
    friend constexpr auto operator==(UiHostFrameToken, UiHostFrameToken) noexcept
        -> bool = default;

  private:
    explicit constexpr UiHostFrameToken(std::uint64_t serial) noexcept : serial_(serial) {}

    std::uint64_t serial_ = 0;

    friend class imgui_backend::ImGuiBackend;
    friend class detail::UiFrameContractTestAccess;
};

class UiSemanticFrameToken final {
  public:
    UiSemanticFrameToken() = default;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return serial_ != 0; }
    [[nodiscard]] constexpr auto Serial() const noexcept -> std::uint64_t { return serial_; }
    friend constexpr auto operator==(UiSemanticFrameToken, UiSemanticFrameToken) noexcept
        -> bool = default;

  private:
    explicit constexpr UiSemanticFrameToken(std::uint64_t serial) noexcept : serial_(serial) {}

    std::uint64_t serial_ = 0;

    friend class dgui::DguiFrame;
};

} // namespace duct::ui_runtime
