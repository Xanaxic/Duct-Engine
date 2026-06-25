#include "editor_bootstrap.h"

#include "editor_app.h"

#include "engine/core/error/error_code.h"

#include <string>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto HasProjectPath(const EditorBootstrapDesc& desc) -> bool {
    return desc.projectPath != nullptr;
}

} // namespace

auto ResolveEditorBootstrap(const EditorBootstrapDesc& desc) -> Result<EditorBootstrapPlan> {
    if (desc.devEmptyWorkspace && HasProjectPath(desc)) {
        return Result<EditorBootstrapPlan>::Err(
            ErrorCode::InvalidData, "--project and --dev-empty-workspace cannot be used together");
    }

    if (desc.devEmptyWorkspace) {
        EditorBootstrapPlan plan;
        plan.mode = EditorBootstrapMode::DevEmptyWorkspace;
        return Result<EditorBootstrapPlan>::Ok(std::move(plan));
    }

    if (!HasProjectPath(desc)) {
        return Result<EditorBootstrapPlan>::Err(
            ErrorCode::InvalidData,
            "Project entry UI surface is removed pending UI Lab certification; launch "
            "with --project <path> or --dev-empty-workspace");
    }

    auto project = config::LoadProject(desc.projectPath);
    if (project.IsErr()) {
        return Result<EditorBootstrapPlan>::Err(
            project.GetError(), "Project load failed and project entry UI is removed pending UI "
                                "Lab certification: " +
                                    std::string(project.GetMessage()));
    }

    EditorBootstrapPlan plan;
    plan.mode = EditorBootstrapMode::Workspace;
    plan.project = std::move(project).Unwrap();
    return Result<EditorBootstrapPlan>::Ok(std::move(plan));
}

auto RunEditorBootstrap(const EditorBootstrapDesc& desc) -> Result<void> {
    auto planResult = ResolveEditorBootstrap(desc);
    if (planResult.IsErr()) {
        return Result<void>::Err(planResult.GetError(), std::string(planResult.GetMessage()));
    }

    auto plan = std::move(planResult).Unwrap();
    switch (plan.mode) {
    case EditorBootstrapMode::Workspace: {
        if (!plan.project.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Workspace bootstrap requires a validated project");
        }
        const auto projectPathText = plan.project->projectPath.string();
        return RunEditor(EditorLaunchDesc{
            .projectPath = projectPathText.c_str(),
            .engineResourceRoot = desc.engineResourceRoot,
        });
    }
    case EditorBootstrapMode::DevEmptyWorkspace:
        return RunEditor(EditorLaunchDesc{
            .projectPath = nullptr,
            .engineResourceRoot = desc.engineResourceRoot,
        });
    }

    return Result<void>::Err(ErrorCode::InvalidData, "Unknown editor bootstrap mode");
}

} // namespace duct::editor
