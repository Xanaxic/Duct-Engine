#include "editor_workspace_intent_accumulator.h"

#include <optional>
#include <utility>
#include <variant>

namespace duct::editor {
namespace {

template <typename MoveIntent>
void KeepTargetedMove(std::optional<MoveIntent>& retained, MoveIntent incoming) {
    const bool retainedHasTarget =
        retained.has_value() && retained->destinationPaneGroup.has_value();
    if (!retainedHasTarget || incoming.destinationPaneGroup.has_value()) {
        retained = std::move(incoming);
    }
}

} // namespace

void WorkspaceIntentAccumulator::Absorb(workspace::FrameResult result) {
    for (auto& intent : result.intents) {
        if (auto* tabMove = std::get_if<workspace::MovePaneTabIntent>(&intent)) {
            KeepTargetedMove(paneTabMove, std::move(*tabMove));
        } else if (auto* tabRelease = std::get_if<workspace::ReleasePaneTabIntent>(&intent)) {
            paneTabRelease = std::move(*tabRelease);
        } else if (auto* groupMove = std::get_if<workspace::MovePaneGroupDragIntent>(&intent)) {
            KeepTargetedMove(paneGroupMove, std::move(*groupMove));
        } else if (auto* groupRelease =
                       std::get_if<workspace::ReleasePaneGroupDragIntent>(&intent)) {
            paneGroupRelease = std::move(*groupRelease);
        } else {
            intents.push_back(std::move(intent));
        }
    }
}

auto WorkspaceIntentAccumulator::Finish() -> std::vector<workspace::Intent> {
    if (paneTabMove.has_value()) {
        intents.emplace_back(std::move(*paneTabMove));
    }
    if (paneGroupMove.has_value()) {
        intents.emplace_back(std::move(*paneGroupMove));
    }
    if (paneTabRelease.has_value()) {
        intents.emplace_back(std::move(*paneTabRelease));
    }
    if (paneGroupRelease.has_value()) {
        intents.emplace_back(std::move(*paneGroupRelease));
    }
    return std::move(intents);
}

} // namespace duct::editor
