#include "editor_workspace_host_reducer.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <string>
#include <unordered_set>
#include <utility>

namespace duct::editor {

namespace {

template <typename T> [[nodiscard]] auto InvalidData(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto FindHost(EditorWorkspaceRuntimeState& state, EditorWorkspaceHostId id)
    -> EditorWorkspaceHostState* {
    const auto found = std::find_if(state.hosts.begin(), state.hosts.end(),
                                    [id](const auto& host) { return host.id == id; });
    return found != state.hosts.end() ? &*found : nullptr;
}

[[nodiscard]] auto FindWorkspace(const EditorWorkspaceHostState& host,
                                 EditorWorkspaceInstanceId workspace) {
    return std::find(host.orderedTabs.begin(), host.orderedTabs.end(), workspace);
}

[[nodiscard]] auto FindWorkspace(EditorWorkspaceHostState& host,
                                 EditorWorkspaceInstanceId workspace) {
    return std::find(host.orderedTabs.begin(), host.orderedTabs.end(), workspace);
}

void SelectFallbackAfterRemoval(EditorWorkspaceHostState& host, std::size_t removedIndex,
                                bool removedActive) {
    if (!removedActive) {
        return;
    }
    if (host.orderedTabs.empty()) {
        host.activeTab.reset();
        return;
    }
    const std::size_t fallbackIndex = std::min(removedIndex, host.orderedTabs.size() - 1);
    host.activeTab = host.orderedTabs[fallbackIndex];
}

void AppendFinalEffects(EditorWorkspaceHostReduction& reduction,
                        const EditorWorkspaceHostState& focusHost) {
    reduction.effects.emplace_back(EditorFocusWorkspaceHostEffect{
        .host = focusHost.id,
        .windowHost = focusHost.windowHost,
    });
    reduction.effects.emplace_back(EditorPersistWorkspaceLayoutEffect{});
}

} // namespace

auto ValidateEditorWorkspaceRuntimeState(const EditorWorkspaceRuntimeState& state) -> Result<void> {
    if (state.hosts.empty()) {
        return InvalidData<void>("Workspace runtime state requires a primary host");
    }

    std::unordered_set<EditorWorkspaceHostId> hostIds;
    std::unordered_set<EditorWindowHostId> windowIds;
    std::unordered_set<EditorWorkspaceInstanceId> workspaceIds;
    std::size_t primaryCount = 0;

    for (const auto& host : state.hosts) {
        if (!host.id.IsValid() || !host.windowHost.IsValid()) {
            return InvalidData<void>("Workspace host identifiers must be valid");
        }
        if (!hostIds.insert(host.id).second) {
            return InvalidData<void>("Workspace host identifiers must be unique");
        }
        if (!windowIds.insert(host.windowHost).second) {
            return InvalidData<void>("Window host identifiers must be unique");
        }
        if (host.primary) {
            ++primaryCount;
        }

        for (const auto workspace : host.orderedTabs) {
            if (!workspace.IsValid()) {
                return InvalidData<void>("Workspace identifiers must be valid");
            }
            if (!workspaceIds.insert(workspace).second) {
                return InvalidData<void>("A workspace instance must belong to exactly one host");
            }
        }

        if (host.orderedTabs.empty()) {
            if (host.activeTab.has_value()) {
                return InvalidData<void>("An empty workspace host cannot have an active tab");
            }
        } else if (!host.activeTab.has_value() ||
                   FindWorkspace(host, *host.activeTab) == host.orderedTabs.end()) {
            return InvalidData<void>("A non-empty workspace host requires an active member tab");
        }
    }

    if (primaryCount != 1) {
        return InvalidData<void>("Workspace runtime state requires exactly one primary host");
    }
    return Result<void>::Ok();
}

auto ReduceEditorWorkspaceHostAction(const EditorWorkspaceRuntimeState& state,
                                     const EditorWorkspaceMoveRequest& request)
    -> Result<EditorWorkspaceHostReduction> {
    auto validation = ValidateEditorWorkspaceRuntimeState(state);
    if (validation.IsErr()) {
        return Result<EditorWorkspaceHostReduction>::Err(std::move(validation).TakeError());
    }
    if (!request.workspace.IsValid() || !request.sourceHost.IsValid() ||
        !request.targetHost.IsValid()) {
        return InvalidData<EditorWorkspaceHostReduction>(
            "Workspace move request identifiers must be valid");
    }

    EditorWorkspaceHostReduction reduction{.next = state};
    auto* source = FindHost(reduction.next, request.sourceHost);
    auto* target = FindHost(reduction.next, request.targetHost);
    if (source == nullptr || target == nullptr) {
        return InvalidData<EditorWorkspaceHostReduction>(
            "Workspace move source and target hosts must exist");
    }

    const auto workspace = FindWorkspace(*source, request.workspace);
    if (workspace == source->orderedTabs.end()) {
        return InvalidData<EditorWorkspaceHostReduction>(
            "Workspace move source does not contain the requested workspace");
    }

    if (source == target) {
        if (request.targetIndex >= source->orderedTabs.size()) {
            return InvalidData<EditorWorkspaceHostReduction>(
                "Same-host workspace move target index is out of range");
        }
        const auto moved = *workspace;
        source->orderedTabs.erase(workspace);
        source->orderedTabs.insert(
            source->orderedTabs.begin() + static_cast<std::ptrdiff_t>(request.targetIndex), moved);
        AppendFinalEffects(reduction, *source);
        return Result<EditorWorkspaceHostReduction>::Ok(std::move(reduction));
    }

    if (request.targetIndex > target->orderedTabs.size()) {
        return InvalidData<EditorWorkspaceHostReduction>(
            "Workspace move target index is out of range");
    }
    if (FindWorkspace(*target, request.workspace) != target->orderedTabs.end()) {
        return InvalidData<EditorWorkspaceHostReduction>(
            "Workspace move target already contains the requested workspace");
    }

    const std::size_t removedIndex =
        static_cast<std::size_t>(std::distance(source->orderedTabs.begin(), workspace));
    const bool removedActive = source->activeTab == request.workspace;
    source->orderedTabs.erase(workspace);
    SelectFallbackAfterRemoval(*source, removedIndex, removedActive);

    target->orderedTabs.insert(target->orderedTabs.begin() +
                                   static_cast<std::ptrdiff_t>(request.targetIndex),
                               request.workspace);
    target->activeTab = request.workspace;

    const auto targetId = target->id;
    const bool destroySource = source->orderedTabs.empty() && !source->primary;
    if (destroySource) {
        reduction.effects.emplace_back(EditorDestroyWorkspaceHostEffect{
            .host = source->id,
            .windowHost = source->windowHost,
        });
        const auto sourceId = source->id;
        std::erase_if(reduction.next.hosts,
                      [sourceId](const auto& host) { return host.id == sourceId; });
    }

    target = FindHost(reduction.next, targetId);
    if (target == nullptr) {
        return InvalidData<EditorWorkspaceHostReduction>(
            "Workspace move removed its target host unexpectedly");
    }
    AppendFinalEffects(reduction, *target);

    auto nextValidation = ValidateEditorWorkspaceRuntimeState(reduction.next);
    if (nextValidation.IsErr()) {
        return Result<EditorWorkspaceHostReduction>::Err(std::move(nextValidation).TakeError());
    }
    return Result<EditorWorkspaceHostReduction>::Ok(std::move(reduction));
}

auto ReduceEditorWorkspaceHostAction(const EditorWorkspaceRuntimeState& state,
                                     const EditorCloseWorkspaceHostRequest& request)
    -> Result<EditorWorkspaceHostReduction> {
    auto validation = ValidateEditorWorkspaceRuntimeState(state);
    if (validation.IsErr()) {
        return Result<EditorWorkspaceHostReduction>::Err(std::move(validation).TakeError());
    }

    EditorWorkspaceHostReduction reduction{.next = state};
    auto* closing = FindHost(reduction.next, request.host);
    const auto primary = std::find_if(reduction.next.hosts.begin(), reduction.next.hosts.end(),
                                      [](const auto& host) { return host.primary; });
    if (closing == nullptr) {
        return InvalidData<EditorWorkspaceHostReduction>("Workspace host to close does not exist");
    }
    if (closing->primary) {
        return InvalidData<EditorWorkspaceHostReduction>("The primary workspace host cannot close");
    }
    if (primary == reduction.next.hosts.end()) {
        return InvalidData<EditorWorkspaceHostReduction>("Primary workspace host is missing");
    }

    const auto primaryId = primary->id;
    const auto closingId = closing->id;
    const auto closingWindow = closing->windowHost;
    const auto returnedTabs = closing->orderedTabs;
    const auto returnedActive = closing->activeTab;
    auto* mutablePrimary = FindHost(reduction.next, primaryId);
    const bool primaryWasEmpty = mutablePrimary->orderedTabs.empty();
    mutablePrimary->orderedTabs.insert(mutablePrimary->orderedTabs.end(), returnedTabs.begin(),
                                       returnedTabs.end());
    if (primaryWasEmpty && !returnedTabs.empty()) {
        mutablePrimary->activeTab = returnedActive.value_or(returnedTabs.front());
    }

    std::erase_if(reduction.next.hosts,
                  [closingId](const auto& host) { return host.id == closingId; });
    reduction.effects.emplace_back(EditorDestroyWorkspaceHostEffect{
        .host = closingId,
        .windowHost = closingWindow,
    });

    mutablePrimary = FindHost(reduction.next, primaryId);
    AppendFinalEffects(reduction, *mutablePrimary);

    auto nextValidation = ValidateEditorWorkspaceRuntimeState(reduction.next);
    if (nextValidation.IsErr()) {
        return Result<EditorWorkspaceHostReduction>::Err(std::move(nextValidation).TakeError());
    }
    return Result<EditorWorkspaceHostReduction>::Ok(std::move(reduction));
}

} // namespace duct::editor
