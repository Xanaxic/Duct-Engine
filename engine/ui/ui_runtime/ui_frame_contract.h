#pragma once

#include <cstdint>

namespace duct::imgui_backend {
class ImGuiBackend;
}

namespace duct::dgui {
class Frame;
}

namespace duct::ui_runtime {

namespace detail {
class FrameContractTestAccess;
}

class HostFrameToken final {
  public:
    HostFrameToken() = default;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return serial_ != 0; }
    [[nodiscard]] constexpr auto Serial() const noexcept -> std::uint64_t { return serial_; }
    friend constexpr auto operator==(HostFrameToken, HostFrameToken) noexcept
        -> bool = default;

  private:
    explicit constexpr HostFrameToken(std::uint64_t serial) noexcept : serial_(serial) {}

    std::uint64_t serial_ = 0;

    friend class imgui_backend::ImGuiBackend;
    friend class detail::FrameContractTestAccess;
};

class SemanticFrameToken final {
  public:
    SemanticFrameToken() = default;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return serial_ != 0; }
    [[nodiscard]] constexpr auto Serial() const noexcept -> std::uint64_t { return serial_; }
    friend constexpr auto operator==(SemanticFrameToken, SemanticFrameToken) noexcept
        -> bool = default;

  private:
    explicit constexpr SemanticFrameToken(std::uint64_t serial) noexcept : serial_(serial) {}

    std::uint64_t serial_ = 0;

    friend class dgui::Frame;
};

} // namespace duct::ui_runtime
