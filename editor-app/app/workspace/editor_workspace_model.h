#pragma once

#include "editor_dock_region.h"
#include "editor_ids.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

namespace duct::editor {

struct EditorWorkspaceShellState {
    bool contextDeckOpen = true;
    bool utilitiesOpen = true;
    float panelWidthLogical = 334.0F;
    float utilityHeightLogical = 420.0F;
};

enum class EditorWorkspaceShellSplitter : std::uint8_t {
    None,
    Panels,
    Utilities,
};

struct EditorWorkspaceShellInteractionState {
    EditorWorkspaceShellSplitter activeSplitter = EditorWorkspaceShellSplitter::None;
};

enum class EditorWindowHostKind : std::uint8_t {
    PrimaryEditor,
    Workspace,
    Tool,
};

struct EditorWorkspaceHostState {
    EditorWorkspaceHostId id;
    EditorWindowHostId windowHost;
    std::vector<EditorWorkspaceInstanceId> orderedTabs{};
    std::optional<EditorWorkspaceInstanceId> activeTab{};
    bool primary = false;
};

struct EditorWorkspaceRuntimeState {
    std::vector<EditorWorkspaceHostState> hosts;
};

struct EditorWorkspaceMoveRequest {
    EditorWorkspaceInstanceId workspace;
    EditorWorkspaceHostId sourceHost;
    EditorWorkspaceHostId targetHost;
    std::size_t targetIndex = 0;
    std::optional<EditorWorkspaceHostState> createTargetHost{};
};

struct EditorCloseWorkspaceHostRequest {
    EditorWorkspaceHostId host;
};

struct EditorCreateWorkspaceHostEffect {
    EditorWorkspaceHostState host;
};

struct EditorDestroyWorkspaceHostEffect {
    EditorWorkspaceHostId host;
    EditorWindowHostId windowHost;
};

struct EditorFocusWorkspaceHostEffect {
    EditorWorkspaceHostId host;
    EditorWindowHostId windowHost;
};

struct EditorPersistWorkspaceLayoutEffect {};

using EditorWorkspaceHostEffect =
    std::variant<EditorCreateWorkspaceHostEffect, EditorDestroyWorkspaceHostEffect,
                 EditorFocusWorkspaceHostEffect, EditorPersistWorkspaceLayoutEffect>;

struct EditorWorkspaceHostReduction {
    EditorWorkspaceRuntimeState next;
    std::vector<EditorWorkspaceHostEffect> effects{};
};

} // namespace duct::editor
