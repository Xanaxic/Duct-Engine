#pragma once

// Stable-string-name + interned-handle action registry. Actions are identified
// by a stable string name (e.g. "duct.action.undo") and a process-interned
// ActionId handle. The registry owns storage for all names; caller
// string_views do not need to outlive Register().
//
// Action identity is not a closed enum. New editor modules register their own
// actions without touching framework enums.

#include "engine/core/error/result.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace duct::editor_framework {

/// Process-interned handle for a registered action. Not a closed enum.
/// Acquired via ActionRegistry::Register or ::Find.
struct ActionId {
    std::uint64_t value = 0;
    [[nodiscard]] auto IsValid() const noexcept -> bool { return value != 0; }
    bool operator==(const ActionId&) const = default;
};

/// What kind of input gesture drives this action.
enum class ActionKind : std::uint8_t {
    Trigger,    // fires once on key-down edge (Undo, Redo, Save, tool switch...)
    Continuous, // active while all chord conditions are held (fly-cam move, speed_boost...)
    Axis,       // produces a scalar delta each frame (mouse-wheel adjust speed...)
};

/// Description used when registering an action.
struct ActionDesc {
    std::string_view stableName;  // e.g. "duct.action.viewport.move_forward"
    std::string_view displayName; // e.g. "Move Forward"
    ActionKind kind = ActionKind::Trigger;
};

/// Registry of editor actions. Owns storage for all stable names.
/// Register → Find → use ActionId with the binding registry.
///
/// Duplicate stableName → Err. Unknown stableName → Err.
/// Thread-safety: not thread-safe; used from the editor main thread only.
class ActionRegistry {
  public:
    ActionRegistry() = default;

    // Non-copyable, movable.
    ActionRegistry(const ActionRegistry&) = delete;
    auto operator=(const ActionRegistry&) -> ActionRegistry& = delete;
    ActionRegistry(ActionRegistry&&) = default;
    auto operator=(ActionRegistry&&) -> ActionRegistry& = default;

    /// Register an action. Copies stableName + displayName into registry-owned
    /// storage. Returns Err if stableName is empty or already registered.
    [[nodiscard]] auto Register(ActionDesc desc) -> Result<ActionId>;

    /// Find a previously registered action by stable name.
    /// Returns Err if the action has not been registered.
    [[nodiscard]] auto Find(std::string_view stableName) const -> Result<ActionId>;

    /// Returns the action kind for a registered id, or Err if unknown.
    [[nodiscard]] auto GetKind(ActionId id) const -> Result<ActionKind>;

    /// Look up an action's descriptor by process-local id.
    [[nodiscard]] auto Get(ActionId id) const -> Result<ActionDesc>;

  private:
    struct Entry {
        std::string stableName;  // registry-owned copy
        std::string displayName; // registry-owned copy
        ActionKind kind = ActionKind::Trigger;
        ActionId id{};
    };

    std::vector<Entry> entries_;
    std::unordered_map<std::string, std::size_t> nameToIndex_;
    std::uint64_t nextHandle_ = 1; // 0 is reserved for "invalid"
};

} // namespace duct::editor_framework
