#pragma once

// Editor menu registry — process-local registration of main-menu items.
//
// Each menu item binds a command (by EditorCommandId) to a menu path
// ("File/Save"), a display label, an optional shortcut string, and an order
// for sorting within its menu group. DrawMenuItems renders all registered
// items grouped by path inside a shell-owned menu bar.

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_command_registry.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace duct::editor_framework {

struct EditorServices;

struct EditorMenuItemDesc {
    EditorCommandId command;
    std::string_view path;     // "File/Save"
    std::string_view label;    // "Save"
    std::string_view shortcut; // "Ctrl+S" (may be empty)
    std::uint32_t order = 0;   // sort order within the same menu group
};

struct EditorMenuContext {
    EditorServices* services = nullptr;
};

class EditorMenuRegistry {
  public:
    EditorMenuRegistry(); // defined in .cpp (Impl incomplete here)
    ~EditorMenuRegistry();

    EditorMenuRegistry(const EditorMenuRegistry&) = delete;
    auto operator=(const EditorMenuRegistry&) -> EditorMenuRegistry& = delete;
    EditorMenuRegistry(EditorMenuRegistry&&) noexcept; // defined in .cpp (Impl incomplete here)
    auto operator=(EditorMenuRegistry&&) noexcept -> EditorMenuRegistry&; // defined in .cpp

    /// Register a menu item. Duplicate path+command returns Err. The registry
    /// copies path/label/shortcut into its own storage.
    [[nodiscard]] auto RegisterMenuItem(EditorMenuItemDesc desc) -> Result<void>;

    /// Draw registered top-level menus into an already-open ImGui menu bar.
    /// Used by EditorShell to place the app title and menus in one caption row.
    [[nodiscard]] auto DrawMenuItems(EditorMenuContext& ctx) -> Result<void>;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor_framework
