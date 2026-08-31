#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>

namespace duct::editor {

// Process-local identity for one projected UI item. It is never serialized and
// never used as domain identity. A projector owns the frame-local mapping from
// this key to a durable scene, component, or property address.
class EditorUiKey final {
  public:
    constexpr EditorUiKey() noexcept = default;
    explicit constexpr EditorUiKey(std::uint64_t value) noexcept : value_(value) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }
    [[nodiscard]] constexpr auto Value() const noexcept -> std::uint64_t { return value_; }
    friend constexpr auto operator<=>(EditorUiKey, EditorUiKey) noexcept = default;

  private:
    std::uint64_t value_ = 0;
};

} // namespace duct::editor

template <> struct std::hash<duct::editor::EditorUiKey> {
    [[nodiscard]] auto operator()(duct::editor::EditorUiKey key) const noexcept -> std::size_t {
        return std::hash<std::uint64_t>{}(key.Value());
    }
};
