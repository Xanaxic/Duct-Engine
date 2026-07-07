#include "labs/ui_lab/surfaces/editor_shell_lab_host.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_command_registry.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_layout_manager.h"
#include "engine/ui/editor_framework/editor_menu_registry.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_framework/editor_services.h"
#include "engine/ui/editor_framework/editor_shell.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"
#include "labs/ui_lab/workspace/ui_lab_action_recorder.h"
#include "labs/ui_lab/workspace/ui_lab_workspace_state.h"

#include <imgui.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace duct::ui_lab {

namespace {

constexpr const char* kLogSurface = "editor_shell_lab";

// Thread-local recorder pointer set by EditorShellLabHost::Draw before invoking
// the shell, so mock command handlers can record dispatches without a direct
// reference to the workspace.
thread_local UiLabActionRecorder* g_activeRecorder = nullptr;

// ---- Mock panels -----------------------------------------------------------

class MockEditorPanel : public editor_framework::IEditorPanel {
  public:
    MockEditorPanel(std::string stableName, std::string displayTitle,
                    editor_framework::EditorDockSlot dockSlot, std::string drawText)
        : stableName_{std::move(stableName)}, displayTitle_{std::move(displayTitle)},
          drawText_{std::move(drawText)} {
        desc_.stableName = stableName_;
        desc_.displayTitle = displayTitle_;
        desc_.defaultDockSlot = dockSlot;
        desc_.openByDefault = true;
    }

    [[nodiscard]] auto Desc() const noexcept -> const editor_framework::EditorPanelDesc& override {
        return desc_;
    }

    auto Draw(editor_framework::EditorPanelContext& ctx) -> Result<void> override {
        if (ctx.services == nullptr || ctx.services->ui == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MockEditorPanel: services/ui is null");
        }
        const std::string label = displayTitle_ + "###" + stableName_;
        if (ImGui::Begin(label.c_str())) {
            ImGui::TextUnformatted(drawText_.c_str());
            if (ctx.viewportTextureAvailable) {
                ImGui::TextDisabled("(viewport texture fixture available)");
            } else if (std::string_view{stableName_} == "duct.viewport") {
                ImGui::TextDisabled("(missing viewport texture fixture)");
            }
        }
        ImGui::End();
        return Result<void>::Ok();
    }

  private:
    std::string stableName_;
    std::string displayTitle_;
    std::string drawText_;
    editor_framework::EditorPanelDesc desc_{};
};

[[nodiscard]] auto MakePanel(std::string stableName, std::string displayTitle,
                             editor_framework::EditorDockSlot dockSlot, std::string drawText)
    -> std::unique_ptr<editor_framework::IEditorPanel> {
    return std::make_unique<MockEditorPanel>(std::move(stableName), std::move(displayTitle),
                                             dockSlot, std::move(drawText));
}

// ---- Mock command handler --------------------------------------------------

class MockCommandHandler : public editor_framework::IEditorCommandHandler {
  public:
    explicit MockCommandHandler(std::string commandName) : commandName_{std::move(commandName)} {}

    auto Execute(editor_framework::EditorCommandInvokeContext&) -> Result<void> override {
        // The Lab host stashes a pointer to the active UiLabActionRecorder in
        // the EditContext's sceneWorld slot is not safe; instead the host sets
        // a thread-local recorder pointer before invoking the shell, and the
        // command handler reads it here.
        if (g_activeRecorder != nullptr) {
            g_activeRecorder->Record(kLogSurface, "command", commandName_);
        }
        return Result<void>::Ok();
    }

  private:
    std::string commandName_;
};

[[nodiscard]] auto MakeCommand(std::string stableName, std::string displayName)
    -> std::pair<editor_framework::EditorCommandDesc,
                 std::unique_ptr<editor_framework::IEditorCommandHandler>> {
    editor_framework::EditorCommandDesc desc{};
    desc.stableName = stableName;
    desc.displayName = displayName;
    desc.defaultActionName = {};
    return {desc, std::make_unique<MockCommandHandler>(std::move(stableName))};
}

} // namespace

// ---- Host implementation ---------------------------------------------------

struct EditorShellLabHost::Impl {
    imgui_theme::EditorThemeRuntimeStore* theme = nullptr;
    std::optional<editor_framework::EditorReflectionContext> reflection;
    editor_framework::EditContext editContext{};
    editor_framework::EditorPanelRegistry panels;
    editor_framework::EditorMenuRegistry menus;
    editor_framework::EditorCommandRegistry commands;
    editor_framework::EditorLayoutManager layout;
    editor_framework::EditorDocumentRegistry documents;
    editor_framework::EditorShell shell;
    editor_framework::EditorServices services{};
    bool initialized = false;
};

EditorShellLabHost::EditorShellLabHost() : impl_{std::make_unique<Impl>()} {}
EditorShellLabHost::~EditorShellLabHost() = default;
EditorShellLabHost::EditorShellLabHost(EditorShellLabHost&&) noexcept = default;
auto EditorShellLabHost::operator=(EditorShellLabHost&&) noexcept -> EditorShellLabHost& = default;

void EditorShellLabHost::SetThemeStore(imgui_theme::EditorThemeRuntimeStore& theme) noexcept {
    if (impl_ != nullptr) {
        impl_->theme = &theme;
    }
}

auto EditorShellLabHost::Initialize() -> Result<void> {
    if (impl_ == nullptr) {
        impl_ = std::make_unique<Impl>();
    }
    if (impl_->initialized) {
        return Result<void>::Ok();
    }
    if (impl_->theme == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorShellLabHost::Initialize: theme store is null");
    }

    // Reflection context (registers Transform + CameraComponent).
    auto reflectionResult = editor_framework::EditorReflectionContext::Create();
    if (reflectionResult.IsErr()) {
        return Result<void>::Err(reflectionResult.GetError(),
                                 std::string(reflectionResult.GetMessage()));
    }
    impl_->reflection.emplace(std::move(reflectionResult).Unwrap());

    // Mock panels.
    const auto registerPanel = [&](std::string stableName, std::string displayTitle,
                                   editor_framework::EditorDockSlot slot,
                                   std::string drawText) -> Result<void> {
        auto panel =
            MakePanel(std::move(stableName), std::move(displayTitle), slot, std::move(drawText));
        auto reg = impl_->panels.Register(std::move(panel));
        if (reg.IsErr()) {
            return Result<void>::Err(reg.GetError(), std::string(reg.GetMessage()));
        }
        return Result<void>::Ok();
    };
    if (auto r = registerPanel("duct.viewport", "Viewport",
                               editor_framework::EditorDockSlot::Center, "Viewport panel (mock).");
        r.IsErr()) {
        return r;
    }
    if (auto r = registerPanel("duct.hierarchy", "Hierarchy",
                               editor_framework::EditorDockSlot::Left, "Hierarchy panel (mock).");
        r.IsErr()) {
        return r;
    }
    if (auto r = registerPanel("duct.inspector", "Inspector",
                               editor_framework::EditorDockSlot::Right, "Inspector panel (mock).");
        r.IsErr()) {
        return r;
    }
    if (auto r = registerPanel("duct.content_browser", "Content Browser",
                               editor_framework::EditorDockSlot::Bottom,
                               "Content Browser panel (mock).");
        r.IsErr()) {
        return r;
    }
    if (auto r = registerPanel("duct.console", "Console", editor_framework::EditorDockSlot::Bottom,
                               "Console panel (mock).");
        r.IsErr()) {
        return r;
    }
    if (auto r =
            registerPanel("duct.diagnostics", "Diagnostics",
                          editor_framework::EditorDockSlot::Right, "Diagnostics panel (mock).");
        r.IsErr()) {
        return r;
    }

    // Mock commands.
    const auto registerCommand = [&](std::string stableName,
                                     std::string displayName) -> Result<void> {
        auto [desc, handler] = MakeCommand(std::move(stableName), std::move(displayName));
        auto reg = impl_->commands.Register(std::move(desc), std::move(handler));
        if (reg.IsErr()) {
            return Result<void>::Err(reg.GetError(), std::string(reg.GetMessage()));
        }
        return Result<void>::Ok();
    };
    if (auto r = registerCommand("duct.command.file.save", "Save"); r.IsErr()) {
        return r;
    }
    if (auto r = registerCommand("duct.command.file.save_as", "Save As"); r.IsErr()) {
        return r;
    }
    if (auto r = registerCommand("duct.command.file.close", "Close"); r.IsErr()) {
        return r;
    }
    if (auto r = registerCommand("duct.command.tool.select", "Select"); r.IsErr()) {
        return r;
    }
    if (auto r = registerCommand("duct.command.tool.translate", "Translate"); r.IsErr()) {
        return r;
    }
    if (auto r = registerCommand("duct.command.tool.rotate", "Rotate"); r.IsErr()) {
        return r;
    }
    if (auto r = registerCommand("duct.command.tool.scale", "Scale"); r.IsErr()) {
        return r;
    }
    if (auto r = registerCommand("duct.command.view.reset_layout", "Reset Layout"); r.IsErr()) {
        return r;
    }
    if (auto r = registerCommand("duct.command.debug.emit_diagnostic", "Emit Diagnostic");
        r.IsErr()) {
        return r;
    }

    // Mock menus — each binds a command to a menu path.
    const auto registerMenu = [&](editor_framework::EditorCommandId command, std::string path,
                                  std::string label, std::uint32_t order) -> Result<void> {
        auto reg = impl_->menus.RegisterMenuItem(editor_framework::EditorMenuItemDesc{
            .command = command,
            .path = std::move(path),
            .label = std::move(label),
            .shortcut = {},
            .order = order,
        });
        if (reg.IsErr()) {
            return Result<void>::Err(reg.GetError(), std::string(reg.GetMessage()));
        }
        return Result<void>::Ok();
    };
    // Resolve command ids for menu binding.
    const auto resolve = [&](std::string_view name) -> Result<editor_framework::EditorCommandId> {
        auto found = impl_->commands.Find(name);
        if (found.IsErr()) {
            return Result<editor_framework::EditorCommandId>::Err(found.GetError(),
                                                                  std::string(found.GetMessage()));
        }
        return found;
    };
    auto saveCmd = resolve("duct.command.file.save");
    if (saveCmd.IsErr()) {
        return Result<void>::Err(saveCmd.GetError(), std::string(saveCmd.GetMessage()));
    }
    auto saveAsCmd = resolve("duct.command.file.save_as");
    if (saveAsCmd.IsErr()) {
        return Result<void>::Err(saveAsCmd.GetError(), std::string(saveAsCmd.GetMessage()));
    }
    auto closeCmd = resolve("duct.command.file.close");
    if (closeCmd.IsErr()) {
        return Result<void>::Err(closeCmd.GetError(), std::string(closeCmd.GetMessage()));
    }
    auto selectCmd = resolve("duct.command.tool.select");
    if (selectCmd.IsErr()) {
        return Result<void>::Err(selectCmd.GetError(), std::string(selectCmd.GetMessage()));
    }
    auto translateCmd = resolve("duct.command.tool.translate");
    if (translateCmd.IsErr()) {
        return Result<void>::Err(translateCmd.GetError(), std::string(translateCmd.GetMessage()));
    }
    auto rotateCmd = resolve("duct.command.tool.rotate");
    if (rotateCmd.IsErr()) {
        return Result<void>::Err(rotateCmd.GetError(), std::string(rotateCmd.GetMessage()));
    }
    auto scaleCmd = resolve("duct.command.tool.scale");
    if (scaleCmd.IsErr()) {
        return Result<void>::Err(scaleCmd.GetError(), std::string(scaleCmd.GetMessage()));
    }
    auto resetLayoutCmd = resolve("duct.command.view.reset_layout");
    if (resetLayoutCmd.IsErr()) {
        return Result<void>::Err(resetLayoutCmd.GetError(),
                                 std::string(resetLayoutCmd.GetMessage()));
    }
    auto emitDiagCmd = resolve("duct.command.debug.emit_diagnostic");
    if (emitDiagCmd.IsErr()) {
        return Result<void>::Err(emitDiagCmd.GetError(), std::string(emitDiagCmd.GetMessage()));
    }
    if (auto r = registerMenu(saveCmd.Unwrap(), "File/Save", "Save", 10); r.IsErr()) {
        return r;
    }
    if (auto r = registerMenu(saveAsCmd.Unwrap(), "File/Save As", "Save As", 20); r.IsErr()) {
        return r;
    }
    if (auto r = registerMenu(closeCmd.Unwrap(), "File/Close", "Close", 30); r.IsErr()) {
        return r;
    }
    if (auto r = registerMenu(selectCmd.Unwrap(), "Tools/Select", "Select", 10); r.IsErr()) {
        return r;
    }
    if (auto r = registerMenu(translateCmd.Unwrap(), "Tools/Translate", "Translate", 20);
        r.IsErr()) {
        return r;
    }
    if (auto r = registerMenu(rotateCmd.Unwrap(), "Tools/Rotate", "Rotate", 30); r.IsErr()) {
        return r;
    }
    if (auto r = registerMenu(scaleCmd.Unwrap(), "Tools/Scale", "Scale", 40); r.IsErr()) {
        return r;
    }
    if (auto r = registerMenu(resetLayoutCmd.Unwrap(), "View/Reset Layout", "Reset Layout", 10);
        r.IsErr()) {
        return r;
    }
    if (auto r = registerMenu(emitDiagCmd.Unwrap(), "Help/Emit Diagnostic", "Emit Diagnostic", 10);
        r.IsErr()) {
        return r;
    }

    // Services bag. tools/input/projectSession/ownerWindow left null — the shell
    // does not validate them. activeToolName must be toolbar-addressable.
    impl_->services.ui = nullptr; // set per-frame in Draw
    impl_->services.theme = impl_->theme;
    impl_->services.reflection = &(*impl_->reflection);
    impl_->services.editContext = &impl_->editContext;
    impl_->services.panels = &impl_->panels;
    impl_->services.menus = &impl_->menus;
    impl_->services.commands = &impl_->commands;
    impl_->services.layout = &impl_->layout;
    impl_->services.input = nullptr;
    impl_->services.tools = nullptr;
    impl_->services.activeToolName = "select";
    impl_->services.documents = &impl_->documents;
    impl_->services.projectSession = nullptr;
    impl_->services.ownerWindow = nullptr;

    impl_->initialized = true;
    return Result<void>::Ok();
}

auto EditorShellLabHost::Draw(UiLabWorkspaceState& state, const ui_runtime::UiDrawContext& ui)
    -> Result<void> {
    if (impl_ == nullptr || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorShellLabHost::Draw: not initialized");
    }
    impl_->services.ui = &ui;

    // Feed fixture state into the shell draw desc.
    editor_framework::EditorShellDrawDesc shellDesc{
        .services = &impl_->services,
        .viewportTextureRaw = 0,
        .viewportTextureAvailable = state.fixture.viewportTextureAvailable,
        .viewportOverlayDraw = {},
    };

    // Surface fixture diagnostics into the workspace so the Diagnostics panel
    // (mock) and the Lab diagnostics window can observe them.
    if (state.fixture.blockingDiagnostic) {
        state.diagnostic = state.fixture.diagnostic;
    }

    // Let mock command handlers record into the Lab action recorder.
    g_activeRecorder = &state.actions;
    auto drawResult = impl_->shell.Draw(std::move(shellDesc));
    g_activeRecorder = nullptr;

    if (drawResult.IsErr()) {
        return drawResult;
    }

    // Reflect fixture document state into the workspace diagnostic so the
    // dirty/save-as fixture is visible through the mock editor surface.
    if (state.fixture.documentDirty && state.diagnostic.empty()) {
        state.diagnostic = "Document is dirty (fixture).";
    }
    return Result<void>::Ok();
}

void EditorShellLabHost::Reset() {
    if (impl_ != nullptr) {
        impl_->initialized = false;
        impl_->panels = editor_framework::EditorPanelRegistry{};
        impl_->menus = editor_framework::EditorMenuRegistry{};
        impl_->commands = editor_framework::EditorCommandRegistry{};
        impl_->layout = editor_framework::EditorLayoutManager{};
        impl_->documents = editor_framework::EditorDocumentRegistry{};
        impl_->reflection.reset();
        impl_->services = editor_framework::EditorServices{};
    }
}

} // namespace duct::ui_lab
