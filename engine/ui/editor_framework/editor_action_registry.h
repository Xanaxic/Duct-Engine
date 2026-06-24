#pragma once

// EditorActionRegistry (PR 7b, E6.5) — stable-string-name + interned handle
// action registry. Actions are identified by a stable string name (e.g.
// "duct.action.undo") and a process-interned EditorActionId handle. The registry
// owns storage for all names — caller's string_view does not need to outlive the
// Register call.
//
// IMPORTANT: action identity is NOT a closed enum. Every new module (Material
// Editor, Graph Editor, Sequencer...) can register its own actions without
// touching core enums. See plan §12.2 / §8.

#include "engine/core/error/result.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace duct::editor_framework {

/// Process-interned handle for a registered action. Not a closed enum.
/// Acquired via EditorActionRegistry::Register or ::Find.
struct EditorActionId {
    std::uint64_t value = 0;
    [[nodiscard]] auto IsValid() const noexcept -> bool { return value != 0; }
    bool operator==(const EditorActionId&) const = default;
};

/// What kind of input gesture drives this action.
enum class EditorActionKind : std::uint8_t {
    Trigger,    // fires once on key-down edge (Undo, Redo, Save, tool switch...)
    Continuous, // active while all chord conditions are held (fly-cam move, speed_boost...)
    Axis,       // produces a scalar delta each frame (mouse-wheel adjust speed...)
};

/// Description used when registering an action.
struct EditorActionDesc {
    std::string_view stableName;   // e.g. "duct.action.viewport.move_forward"
    std::string_view displayName;  // e.g. "Move Forward"
    EditorActionKind kind = EditorActionKind::Trigger;
};

/// Registry of editor actions. Owns storage for all stable names.
/// Register → Find → use EditorActionId with the binding registry.
///
/// Duplicate stableName → Err. Unknown stableName → Err.
/// Thread-safety: not thread-safe; used from the editor main thread only.
class EditorActionRegistry {
public:
    EditorActionRegistry() = default;

    // Non-copyable, movable.
    EditorActionRegistry(const EditorActionRegistry&) = delete;
    auto operator=(const EditorActionRegistry&) -> EditorActionRegistry& = delete;
    EditorActionRegistry(EditorActionRegistry&&) = default;
    auto operator=(EditorActionRegistry&&) -> EditorActionRegistry& = default;

    /// Register an action. Copies stableName + displayName into registry-owned
    /// storage. Returns Err if stableName is empty or already registered.
    [[nodiscard]] auto Register(EditorActionDesc desc) -> Result<EditorActionId>;

    /// Find a previously registered action by stable name.
    /// Returns Err if the action has not been registered.
    [[nodiscard]] auto Find(std::string_view stableName) const -> Result<EditorActionId>;

    /// Returns the action kind for a registered id, or Err if unknown.
    [[nodiscard]] auto GetKind(EditorActionId id) const -> Result<EditorActionKind>;

private:
    struct Entry {
        std::string stableName;   // registry-owned copy
        std::string displayName;  // registry-owned copy
        EditorActionKind kind = EditorActionKind::Trigger;
        EditorActionId id{};
    };

    std::vector<Entry> entries_;
    std::unordered_map<std::string, std::size_t> nameToIndex_;
    std::uint64_t nextHandle_ = 1; // 0 is reserved for "invalid"
};

} // namespace duct::editor_framework
