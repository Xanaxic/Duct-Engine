#include "engine/ui/editor_tools/editor_tool_manager.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_input_system.h"

namespace duct::editor {

auto EditorToolManager::Register(std::unique_ptr<IEditorTool> tool) -> Result<void> {
    if (!tool) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorToolManager::Register: tool must not be null",
                                 duct::ErrorSubsystem::Editor);
    }

    std::string_view name = tool->Name();
    for (const auto& e : tools_) {
        if (e.name == name) {
            return Result<void>::Err(ErrorCode::AlreadyExists,
                                     "EditorToolManager::Register: tool '" + std::string(name) +
                                         "' is already registered",
                                     duct::ErrorSubsystem::Editor);
        }
    }

    tools_.push_back(Entry{std::move(tool), std::string(name)});
    return Result<void>::Ok();
}

auto EditorToolManager::Activate(std::string_view name) -> Result<void> {
    for (std::size_t i = 0; i < tools_.size(); ++i) {
        if (tools_[i].name == name) {
            if (activeIndex_ == i) {
                return Result<void>::Ok();
            }
            if (transaction_.IsActive()) {
                auto cancelResult = transaction_.Cancel();
                if (cancelResult.IsErr()) {
                    return duct::PropagateError(std::move(cancelResult).TakeError(),
                                                "EditorToolManager::Activate: cancel active "
                                                "transaction failed");
                }
            }
            if (activeIndex_ != std::size_t(-1) && activeIndex_ != i) {
                tools_[activeIndex_].tool->OnDeactivate();
            }
            activeIndex_ = i;
            return Result<void>::Ok();
        }
    }
    return Result<void>::Err(ErrorCode::EntityNotFound,
                             "EditorToolManager::Activate: tool '" + std::string(name) +
                                 "' is not registered",
                             duct::ErrorSubsystem::Editor);
}

auto EditorToolManager::ActiveToolName() const noexcept -> std::string_view {
    if (activeIndex_ == std::size_t(-1)) {
        return "";
    }
    return tools_[activeIndex_].name;
}

auto EditorToolManager::Tick(const EditorToolFrameDesc& desc) -> Result<void> {
    // Check for tool-switch actions.
    const auto& ids = toolActionIds_;

    for (const auto& state : desc.actionStates) {
        if (!state.pressed) {
            continue;
        }

        std::string_view switchToName{};
        if (ids.selectTool.IsValid() && state.action == ids.selectTool) {
            switchToName = "select";
        }
        if (ids.translateTool.IsValid() && state.action == ids.translateTool) {
            switchToName = "translate";
        }
        if (ids.rotateTool.IsValid() && state.action == ids.rotateTool) {
            switchToName = "rotate";
        }
        if (ids.scaleTool.IsValid() && state.action == ids.scaleTool) {
            switchToName = "scale";
        }

        if (!switchToName.empty()) {
            auto activateResult = Activate(switchToName);
            if (activateResult.IsErr()) {
                return activateResult;
            }
        }
    }

    // Tick the active tool.
    if (activeIndex_ == std::size_t(-1)) {
        return Result<void>::Ok();
    }

    EditorToolFrameDesc toolDesc = desc;
    toolDesc.transaction = &transaction_;

    return tools_[activeIndex_].tool->Tick(toolDesc);
}

} // namespace duct::editor
