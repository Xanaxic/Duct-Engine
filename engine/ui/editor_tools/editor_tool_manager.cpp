#include "engine/ui/editor_tools/editor_tool_manager.h"

#include "engine/core/error/error_code.h"

#include <string>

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
    gizmoClaim_ = {};
    gizmoObservation_ = {};
    if (activeIndex_ == std::size_t(-1)) {
        return Result<void>::Ok();
    }

    EditorToolFrameDesc toolDesc = desc;
    toolDesc.gizmoClaim = &gizmoClaim_;
    toolDesc.gizmoObservation = &gizmoObservation_;

    return tools_[activeIndex_].tool->Tick(toolDesc);
}

} // namespace duct::editor
