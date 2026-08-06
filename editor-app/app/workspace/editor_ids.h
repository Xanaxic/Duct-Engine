#pragma once

#include <compare>
#include <cstdint>
#include <functional>

namespace duct::editor {

template <typename Tag> class EditorRuntimeId final {
  public:
    constexpr EditorRuntimeId() noexcept = default;
    explicit constexpr EditorRuntimeId(std::uint64_t value) noexcept : value_(value) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }
    [[nodiscard]] constexpr auto Value() const noexcept -> std::uint64_t { return value_; }

    friend constexpr auto operator<=>(EditorRuntimeId, EditorRuntimeId) noexcept = default;

  private:
    std::uint64_t value_ = 0;
};

struct EditorWindowHostIdTag;
struct EditorWorkspaceHostIdTag;
struct EditorWorkspaceInstanceIdTag;
struct EditorPaneInstanceIdTag;
struct EditorViewportInstanceIdTag;

using EditorWindowHostId = EditorRuntimeId<EditorWindowHostIdTag>;
using EditorWorkspaceHostId = EditorRuntimeId<EditorWorkspaceHostIdTag>;
using EditorWorkspaceInstanceId = EditorRuntimeId<EditorWorkspaceInstanceIdTag>;
using EditorPaneInstanceId = EditorRuntimeId<EditorPaneInstanceIdTag>;
using EditorViewportInstanceId = EditorRuntimeId<EditorViewportInstanceIdTag>;

} // namespace duct::editor

template <typename Tag> struct std::hash<duct::editor::EditorRuntimeId<Tag>> {
    [[nodiscard]] auto operator()(duct::editor::EditorRuntimeId<Tag> id) const noexcept
        -> std::size_t {
        return std::hash<std::uint64_t>{}(id.Value());
    }
};
