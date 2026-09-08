#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>

namespace duct::editor {

// Process-local identity for one projected UI item. It is never serialized and
// never used as domain identity. A projector owns the frame-local mapping from
// this key to a durable scene, component, or property address.
class UiKey final {
  public:
    constexpr UiKey() noexcept = default;
    explicit constexpr UiKey(std::uint64_t value) noexcept : value_(value) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }
    [[nodiscard]] constexpr auto Value() const noexcept -> std::uint64_t { return value_; }
    friend constexpr auto operator<=>(UiKey, UiKey) noexcept = default;

  private:
    std::uint64_t value_ = 0;
};

} // namespace duct::editor

template <> struct std::hash<duct::editor::UiKey> {
    [[nodiscard]] auto operator()(duct::editor::UiKey key) const noexcept -> std::size_t {
        return std::hash<std::uint64_t>{}(key.Value());
    }
};
