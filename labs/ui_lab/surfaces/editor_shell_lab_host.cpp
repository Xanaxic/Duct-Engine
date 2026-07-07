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

[[nodiscard]] auto StringView(const std::string& text) noexcept -> std::string_view {
    return std::string_view{text.data(), text.size()};
}

[[nodiscard]] auto ToolNameForCommand(std::string_view commandName) noexcept -> std::string_view {
    if (commandName == "duct.command.tool.select") {
        return "select";
    }
    if (commandName == "duct.command.tool.translate") {
        return "translate";
    }
    if (commandName == "duct.command.tool.rotate") {
        return "rotate";
    }
    if (commandName == "duct.command.tool.scale") {
        return "scale";
    }
    return {};
}

enum class MockPanelKind : std::uint8_t {
    Viewport,
    Hierarchy,
    Inspector,
    ContentBrowser,
    Console,
    Diagnostics,
};

struct MockPanelSharedState {
    const UiLabWorkspaceFixture* fixture = nullptr;
    const std::string* activeToolName = nullptr;
    const std::string* lastCommandName = nullptr;
    const std::string* commandDiagnostic = nullptr;
};

void DrawDiagnosticsPanel(const MockPanelSharedState& state) {
    const auto* fixture = state.fixture;
    bool hasDiagnostic = false;
    if (fixture != nullptr && fixture->blockingDiagnostic && !fixture->diagnostic.empty()) {
        ImGui::TextWrapped("%s", fixture->diagnostic.c_str());
        hasDiagnostic = true;
    }
    if (fixture != nullptr && fixture->documentDirty) {
        ImGui::TextUnformatted("Document is dirty.");
        hasDiagnostic = true;
    }
    if (fixture != nullptr && fixture->saveAsRequired) {
        ImGui::TextUnformatted("Save As is required before saving.");
        hasDiagnostic = true;
    }
    if (fixture != nullptr && fixture->dpiChromeRestartRequired) {
        ImGui::TextUnformatted("DPI chrome restart is required.");
        hasDiagnostic = true;
    }
    if (fixture != nullptr) {
        ImGui::Text("Chrome: %s", fixture->customChrome ? "custom" : "native");
    }
    if (state.commandDiagnostic != nullptr && !state.commandDiagnostic->empty()) {
        ImGui::TextWrapped("%s", state.commandDiagnostic->c_str());
        hasDiagnostic = true;
    }
    if (!hasDiagnostic) {
        ImGui::TextDisabled("No diagnostics.");
    }
}

class MockEditorPanel : public editor_framework::IEditorPanel {
  public:
    MockEditorPanel(std::string stableName, std::string displayTitle,
                    editor_framework::EditorDockSlot dockSlot, MockPanelKind kind,
                    MockPanelSharedState* sharedState)
        : stableName_{std::move(stableName)}, displayTitle_{std::move(displayTitle)}, kind_{kind},
          sharedState_{sharedState} {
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
            const auto* fixture = sharedState_ != nullptr ? sharedState_->fixture : nullptr;
            switch (kind_) {
            case MockPanelKind::Viewport:
                ImGui::TextUnformatted("Viewport panel (mock).");
                ImGui::TextDisabled(ctx.viewportTextureAvailable
                                        ? "viewport texture fixture available"
                                        : "missing viewport texture fixture");
                break;
            case MockPanelKind::Hierarchy:
                if (fixture != nullptr && fixture->hasProject) {
                    ImGui::Text("Project: %s", fixture->projectName.c_str());
                    ImGui::Text("Scene: %s", fixture->sceneName.c_str());
                } else {
                    ImGui::TextDisabled("No project fixture.");
                }
                break;
            case MockPanelKind::Inspector:
                ImGui::Text("Document: %s",
                            fixture != nullptr && fixture->documentDirty ? "dirty" : "clean");
                if (fixture != nullptr && fixture->saveAsRequired) {
                    ImGui::TextUnformatted("Save target: Save As required");
                }
                break;
            case MockPanelKind::ContentBrowser:
                ImGui::Text("Root: %s", fixture != nullptr && fixture->hasProject
                                            ? fixture->projectName.c_str()
                                            : "workspace");
                break;
            case MockPanelKind::Console:
                ImGui::Text("Active tool: %s",
                            sharedState_ != nullptr && sharedState_->activeToolName != nullptr
                                ? sharedState_->activeToolName->c_str()
                                : "select");
                if (sharedState_ != nullptr && sharedState_->lastCommandName != nullptr &&
                    !sharedState_->lastCommandName->empty()) {
                    ImGui::Text("Last command: %s", sharedState_->lastCommandName->c_str());
                }
                break;
            case MockPanelKind::Diagnostics:
                if (sharedState_ != nullptr) {
                    DrawDiagnosticsPanel(*sharedState_);
                }
                break;
            }
        }
        ImGui::End();
        return Result<void>::Ok();
    }

  private:
    std::string stableName_;
    std::string displayTitle_;
    MockPanelKind kind_ = MockPanelKind::Viewport;
    MockPanelSharedState* sharedState_ = nullptr;
    editor_framework::EditorPanelDesc desc_{};
};

[[nodiscard]] auto MakePanel(std::string stableName, std::string displayTitle,
                             editor_framework::EditorDockSlot dockSlot, MockPanelKind kind,
                             MockPanelSharedState* sharedState)
    -> std::unique_ptr<editor_framework::IEditorPanel> {
    return std::make_unique<MockEditorPanel>(std::move(stableName), std::move(displayTitle),
                                             dockSlot, kind, sharedState);
}

class MockCommandHandler : public editor_framework::IEditorCommandHandler {
  public:
    MockCommandHandler(std::string commandName, UiLabActionRecorder** activeRecorder,
                       std::string* activeToolName, std::string* lastCommandName,
                       std::string* commandDiagnostic)
        : commandName_{std::move(commandName)}, activeRecorder_{activeRecorder},
          activeToolName_{activeToolName}, lastCommandName_{lastCommandName},
          commandDiagnostic_{commandDiagnostic} {}

    auto Execute(editor_framework::EditorCommandInvokeContext& ctx) -> Result<void> override {
        if (lastCommandName_ != nullptr) {
            *lastCommandName_ = commandName_;
        }
        if (activeToolName_ != nullptr) {
            const std::string_view toolName = ToolNameForCommand(commandName_);
            if (!toolName.empty()) {
                *activeToolName_ = toolName;
                if (ctx.services != nullptr) {
                    ctx.services->activeToolName = StringView(*activeToolName_);
                }
            }
        }
        if (commandDiagnostic_ != nullptr && commandName_ == "duct.command.debug.emit_diagnostic") {
            *commandDiagnostic_ = "Diagnostic emitted by EditorShell mock command.";
        }
        if (activeRecorder_ != nullptr && *activeRecorder_ != nullptr) {
            (*activeRecorder_)->Record(kLogSurface, "command", commandName_);
        }
        return Result<void>::Ok();
    }

  private:
    std::string commandName_;
    UiLabActionRecorder** activeRecorder_ = nullptr;
    std::string* activeToolName_ = nullptr;
    std::string* lastCommandName_ = nullptr;
    std::string* commandDiagnostic_ = nullptr;
};

[[nodiscard]] auto MakeCommand(std::string stableName, std::string displayName,
                               UiLabActionRecorder** activeRecorder, std::string* activeToolName,
                               std::string* lastCommandName, std::string* commandDiagnostic)
    -> std::pair<editor_framework::EditorCommandDesc,
                 std::unique_ptr<editor_framework::IEditorCommandHandler>> {
    editor_framework::EditorCommandDesc desc{};
    desc.stableName = stableName;
    desc.displayName = displayName;
    desc.defaultActionName = {};
    return {desc, std::make_unique<MockCommandHandler>(std::move(stableName), activeRecorder,
                                                       activeToolName, lastCommandName,
                                                       commandDiagnostic)};
}

} // namespace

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
    MockPanelSharedState panelState;
    UiLabActionRecorder* activeRecorder = nullptr;
    std::string activeToolName = "select";
    std::string lastCommandName;
    std::string commandDiagnostic;
    bool initialized = false;

    [[nodiscard]] auto ActiveToolNameView() const noexcept -> std::string_view {
        return StringView(activeToolName);
    }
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

    auto reflectionResult = editor_framework::EditorReflectionContext::Create();
    if (reflectionResult.IsErr()) {
        return Result<void>::Err(reflectionResult.GetError(),
                                 std::string(reflectionResult.GetMessage()));
    }
    impl_->reflection.emplace(std::move(reflectionResult).Unwrap());

    const auto registerPanel = [&](std::string stableName, std::string displayTitle,
                                   editor_framework::EditorDockSlot slot,
                                   MockPanelKind kind) -> Result<void> {
        auto panel = MakePanel(std::move(stableName), std::move(displayTitle), slot, kind,
                               &impl_->panelState);
        auto reg = impl_->panels.Register(std::move(panel));
        if (reg.IsErr()) {
            return Result<void>::Err(reg.GetError(), std::string(reg.GetMessage()));
        }
        return Result<void>::Ok();
    };
    if (auto r = registerPanel("duct.viewport", "Viewport",
                               editor_framework::EditorDockSlot::Center, MockPanelKind::Viewport);
        r.IsErr()) {
        return r;
    }
    if (auto r = registerPanel("duct.hierarchy", "Hierarchy",
                               editor_framework::EditorDockSlot::Left, MockPanelKind::Hierarchy);
        r.IsErr()) {
        return r;
    }
    if (auto r = registerPanel("duct.inspector", "Inspector",
                               editor_framework::EditorDockSlot::Right, MockPanelKind::Inspector);
        r.IsErr()) {
        return r;
    }
    if (auto r =
            registerPanel("duct.content_browser", "Content Browser",
                          editor_framework::EditorDockSlot::Bottom, MockPanelKind::ContentBrowser);
        r.IsErr()) {
        return r;
    }
    if (auto r = registerPanel("duct.console", "Console", editor_framework::EditorDockSlot::Bottom,
                               MockPanelKind::Console);
        r.IsErr()) {
        return r;
    }
    if (auto r = registerPanel("duct.diagnostics", "Diagnostics",
                               editor_framework::EditorDockSlot::Right, MockPanelKind::Diagnostics);
        r.IsErr()) {
        return r;
    }

    const auto registerCommand = [&](std::string stableName,
                                     std::string displayName) -> Result<void> {
        auto [desc, handler] =
            MakeCommand(std::move(stableName), std::move(displayName), &impl_->activeRecorder,
                        &impl_->activeToolName, &impl_->lastCommandName, &impl_->commandDiagnostic);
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
    if (auto r = registerCommand("duct.command.edit.undo", "Undo"); r.IsErr()) {
        return r;
    }
    if (auto r = registerCommand("duct.command.edit.redo", "Redo"); r.IsErr()) {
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
    auto undoCmd = resolve("duct.command.edit.undo");
    if (undoCmd.IsErr()) {
        return Result<void>::Err(undoCmd.GetError(), std::string(undoCmd.GetMessage()));
    }
    auto redoCmd = resolve("duct.command.edit.redo");
    if (redoCmd.IsErr()) {
        return Result<void>::Err(redoCmd.GetError(), std::string(redoCmd.GetMessage()));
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
    if (auto r = registerMenu(undoCmd.Unwrap(), "Edit/Undo", "Undo", 10); r.IsErr()) {
        return r;
    }
    if (auto r = registerMenu(redoCmd.Unwrap(), "Edit/Redo", "Redo", 20); r.IsErr()) {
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

    impl_->services.ui = nullptr;
    impl_->services.theme = impl_->theme;
    impl_->services.reflection = &(*impl_->reflection);
    impl_->services.editContext = &impl_->editContext;
    impl_->services.panels = &impl_->panels;
    impl_->services.menus = &impl_->menus;
    impl_->services.commands = &impl_->commands;
    impl_->services.layout = &impl_->layout;
    impl_->services.input = nullptr;
    impl_->services.tools = nullptr;
    impl_->services.activeToolName = impl_->ActiveToolNameView();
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
    impl_->services.activeToolName = impl_->ActiveToolNameView();
    impl_->panelState.fixture = &state.fixture;
    impl_->panelState.activeToolName = &impl_->activeToolName;
    impl_->panelState.lastCommandName = &impl_->lastCommandName;
    impl_->panelState.commandDiagnostic = &impl_->commandDiagnostic;

    editor_framework::EditorShellDrawDesc shellDesc{
        .services = &impl_->services,
        .viewportTextureRaw = 0,
        .viewportTextureAvailable = state.fixture.viewportTextureAvailable,
        .viewportOverlayDraw = {},
    };

    impl_->activeRecorder = &state.actions;
    auto drawResult = impl_->shell.Draw(std::move(shellDesc));
    impl_->activeRecorder = nullptr;
    impl_->panelState.fixture = nullptr;

    if (drawResult.IsErr()) {
        return drawResult;
    }

    if (!impl_->commandDiagnostic.empty()) {
        state.diagnostic = impl_->commandDiagnostic;
    } else if (!state.fixture.diagnostic.empty()) {
        state.diagnostic = state.fixture.diagnostic;
    } else if (state.fixture.documentDirty && state.diagnostic.empty()) {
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
        impl_->panelState = MockPanelSharedState{};
        impl_->activeRecorder = nullptr;
        impl_->activeToolName = "select";
        impl_->lastCommandName.clear();
        impl_->commandDiagnostic.clear();
    }
}

} // namespace duct::ui_lab
