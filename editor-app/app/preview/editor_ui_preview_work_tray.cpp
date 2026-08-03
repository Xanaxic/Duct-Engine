#include "editor_ui_preview_work_tray.h"

#include "editor_ui_preview_asset_browser.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/editor_surfaces/editor_console_surface.h"
#include "engine/ui/editor_surfaces/editor_output_log_surface.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace duct::editor {

namespace {

constexpr std::array kConsoleContexts{
    EditorConsoleContextModel{"editor", "Editor"},
    EditorConsoleContextModel{"game", "Game"},
    EditorConsoleContextModel{"script", "Script"},
};
constexpr std::array<std::string_view, 6> kConsoleCommands{
    "stat fps", "reload_shader duct_surface",   "help", "clear",
    "rhi.info", "asset.find PR_Duct_Module_01",
};
constexpr std::array kOutputChannels{
    EditorOutputLogChannelModel{"all", "All Channels", true},
    EditorOutputLogChannelModel{"asset", "Asset"},
    EditorOutputLogChannelModel{"renderer", "Renderer"},
    EditorOutputLogChannelModel{"physics", "Physics"},
    EditorOutputLogChannelModel{"script", "Script"},
    EditorOutputLogChannelModel{"build", "Build"},
    EditorOutputLogChannelModel{"compiler", "Compiler"},
};
constexpr std::array kOutputEntries{
    EditorOutputLogEntryModel{"preview.output.imported", "22:41:03", EditorOutputLogSeverity::Info,
                              "asset", "Imported PR_Duct_Module_01", "",
                              EditorOutputLogEntryAction::LocateAsset},
    EditorOutputLogEntryModel{"preview.output.fallback", "22:41:04",
                              EditorOutputLogSeverity::Warning, "renderer",
                              "Missing fallback material", "Fallback: M_Default_Surface"},
    EditorOutputLogEntryModel{"preview.output.shader", "22:41:06", EditorOutputLogSeverity::Error,
                              "compiler", "Shader compilation failed",
                              "duct_surface.glsl:128 · expected ';'",
                              EditorOutputLogEntryAction::OpenSource},
    EditorOutputLogEntryModel{"preview.output.physics", "22:41:08", EditorOutputLogSeverity::Info,
                              "physics", "Jolt world initialized", ""},
    EditorOutputLogEntryModel{"preview.output.scan", "22:41:09", EditorOutputLogSeverity::Debug,
                              "build", "Incremental asset scan completed in 41 ms", ""},
    EditorOutputLogEntryModel{"preview.output.script", "22:41:11", EditorOutputLogSeverity::Warning,
                              "script", "Deprecated API used by FoundryDoor",
                              "scripts/foundry_door.lua:74"},
};

[[nodiscard]] auto ToDguiRect(const EditorUiPreviewRect& rect) noexcept -> dgui::DguiRect {
    return {.min = {.x = rect.x, .y = rect.y},
            .max = {.x = rect.x + rect.width, .y = rect.y + rect.height}};
}

[[nodiscard]] auto ScaleRect(float scale, const dgui::DguiRect& rect) noexcept -> dgui::DguiRect {
    return {.min = {.x = rect.min.x * scale, .y = rect.min.y * scale},
            .max = {.x = rect.max.x * scale, .y = rect.max.y * scale}};
}

[[nodiscard]] auto ScaleLayout(float scale, const EditorWorkTrayLayout& layout) noexcept
    -> EditorWorkTrayLayout {
    return {
        .strip = ScaleRect(scale, layout.strip),
        .drawer = ScaleRect(scale, layout.drawer),
        .resizeHandle = ScaleRect(scale, layout.resizeHandle),
        .header = ScaleRect(scale, layout.header),
        .content = ScaleRect(scale, layout.content),
        .drawerHeight = layout.drawerHeight * scale,
        .minimumDrawerHeight = layout.minimumDrawerHeight * scale,
        .maximumDrawerHeight = layout.maximumDrawerHeight * scale,
        .open = layout.open,
    };
}

[[nodiscard]] auto WorkTrayTabFromIndex(std::size_t index) -> Result<EditorWorkTrayTab> {
    switch (index) {
    case 0:
        return Result<EditorWorkTrayTab>::Ok(EditorWorkTrayTab::AssetBrowser);
    case 1:
        return Result<EditorWorkTrayTab>::Ok(EditorWorkTrayTab::Console);
    case 2:
        return Result<EditorWorkTrayTab>::Ok(EditorWorkTrayTab::OutputLog);
    default:
        return Result<EditorWorkTrayTab>::Err(
            ErrorCode::InvalidState, "Preview Work Tray tab is invalid", ErrorSubsystem::Editor);
    }
}

[[nodiscard]] auto WorkTrayTabIndex(EditorWorkTrayTab tab) -> Result<std::size_t> {
    switch (tab) {
    case EditorWorkTrayTab::AssetBrowser:
        return Result<std::size_t>::Ok(0);
    case EditorWorkTrayTab::Console:
        return Result<std::size_t>::Ok(1);
    case EditorWorkTrayTab::OutputLog:
        return Result<std::size_t>::Ok(2);
    }
    return Result<std::size_t>::Err(ErrorCode::InvalidState, "Work Tray returned an invalid tab",
                                    ErrorSubsystem::Editor);
}

[[nodiscard]] auto ConsoleCommandResult(std::string_view command, std::string_view context)
    -> std::string {
    if (command == "stat fps") {
        return "FPS: 117.3";
    }
    if (command == "reload_shader duct_surface") {
        return "Shader compiled successfully in 183 ms";
    }
    if (command == "rhi.info") {
        return "Vulkan 1.3 · D3D12 compatible · 144 Hz presentation";
    }
    if (command == "asset.find PR_Duct_Module_01") {
        return "Located Content/Environment/TestChamber/PR_Duct_Module_01";
    }
    if (command == "help") {
        return "Commands: stat fps, reload_shader, rhi.info, asset.find, clear";
    }
    return std::string(context) + ": unknown command '" + std::string(command) + "' · type help";
}

void SelectConsoleHistory(EditorUiPreviewWorkspaceState& state, int direction) {
    if (state.consoleHistory.empty()) {
        return;
    }
    if (direction < 0) {
        if (state.consoleHistoryCursor < 0) {
            state.consoleHistoryCursor = static_cast<int>(state.consoleHistory.size()) - 1;
        } else if (state.consoleHistoryCursor > 0) {
            --state.consoleHistoryCursor;
        }
    } else if (state.consoleHistoryCursor >= 0 &&
               state.consoleHistoryCursor + 1 < static_cast<int>(state.consoleHistory.size())) {
        ++state.consoleHistoryCursor;
    } else {
        state.consoleHistoryCursor = -1;
    }
    state.consoleCommand =
        state.consoleHistoryCursor >= 0
            ? state.consoleHistory[static_cast<std::size_t>(state.consoleHistoryCursor)]
            : std::string{};
}

void CompleteConsoleCommand(EditorUiPreviewWorkspaceState& state) {
    for (const auto command : kConsoleCommands) {
        if (state.consoleCommand.empty() || command.starts_with(state.consoleCommand)) {
            state.consoleCommand = command;
            return;
        }
    }
}

void ExecuteConsoleCommand(EditorUiPreviewWorkspaceState& state) {
    const std::size_t first = state.consoleCommand.find_first_not_of(" \t");
    if (first == std::string::npos) {
        state.consoleCommand.clear();
        return;
    }
    const std::size_t last = state.consoleCommand.find_last_not_of(" \t");
    const std::string command = state.consoleCommand.substr(first, last - first + 1);
    if (state.consoleHistory.empty() || state.consoleHistory.back() != command) {
        state.consoleHistory.push_back(command);
    }
    state.consoleHistoryCursor = -1;
    if (command == "clear") {
        state.consoleTranscript.clear();
    } else {
        const auto& context = kConsoleContexts[state.consoleContext];
        state.consoleTranscript.push_back(EditorUiPreviewConsoleTranscriptEntry{
            .context = std::string(context.label),
            .command = command,
            .response = ConsoleCommandResult(command, context.label),
        });
    }
    state.consoleCommand.clear();
}

[[nodiscard]] auto ApplyWorkTrayResult(EditorUiPreviewWorkspaceState& state,
                                       const EditorWorkTrayResult& result) -> Result<void> {
    for (const auto& intent : result.intents) {
        if (const auto* tab = std::get_if<EditorSetWorkTrayTabIntent>(&intent)) {
            DUCT_TRY_ASSIGN(state.trayTab, WorkTrayTabIndex(tab->tab));
        } else if (const auto* open = std::get_if<EditorSetWorkTrayOpenIntent>(&intent)) {
            state.trayOpen = open->open;
        } else if (const auto* height = std::get_if<EditorSetWorkTrayDrawerHeightIntent>(&intent)) {
            if (!std::isfinite(height->height) || height->height < 0.0F) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Work Tray returned an invalid drawer height",
                                         ErrorSubsystem::Editor);
            }
            state.trayDrawerHeight = height->height;
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto BuildConsoleModels(const EditorUiPreviewWorkspaceState& state,
                                      std::vector<std::string>& stableIds,
                                      std::vector<EditorConsoleTranscriptEntryModel>& entries)
    -> Result<void> {
    if (state.consoleContext >= kConsoleContexts.size() || !std::isfinite(state.consoleScroll) ||
        state.consoleScroll < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidState, "Preview Console state is invalid",
                                 ErrorSubsystem::Editor);
    }
    stableIds.reserve(state.consoleTranscript.size());
    entries.reserve(state.consoleTranscript.size());
    for (std::size_t index = 0; index < state.consoleTranscript.size(); ++index) {
        stableIds.push_back("preview.console.transcript." + std::to_string(index));
    }
    for (std::size_t index = 0; index < state.consoleTranscript.size(); ++index) {
        const auto& entry = state.consoleTranscript[index];
        entries.push_back({stableIds[index], entry.context, entry.command, entry.response});
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ApplyConsoleResult(EditorUiPreviewWorkspaceState& state,
                                      const EditorConsoleResult& result) -> Result<void> {
    for (const auto& intent : result.intents) {
        if (const auto* selected = std::get_if<EditorSetConsoleContextIntent>(&intent)) {
            const auto found = std::find_if(
                kConsoleContexts.begin(), kConsoleContexts.end(),
                [&](const auto& context) { return context.stableId == selected->stableId; });
            if (found == kConsoleContexts.end()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Console returned an unknown context",
                                         ErrorSubsystem::Editor);
            }
            state.consoleContext =
                static_cast<std::size_t>(std::distance(kConsoleContexts.begin(), found));
        } else if (std::holds_alternative<EditorClearConsoleIntent>(intent)) {
            state.consoleTranscript.clear();
            state.consoleScroll = 0.0F;
        } else if (const auto* paused = std::get_if<EditorSetConsolePausedIntent>(&intent)) {
            state.consolePaused = paused->paused;
        } else if (const auto* wrap = std::get_if<EditorSetConsoleWrapIntent>(&intent)) {
            state.consoleWrap = wrap->wrap;
        } else if (const auto* search = std::get_if<EditorSetConsoleSearchIntent>(&intent)) {
            state.consoleSearch = search->search;
            state.consoleScroll = 0.0F;
        } else if (const auto* draft = std::get_if<EditorSetConsoleDraftIntent>(&intent)) {
            state.consoleCommand = draft->draft;
            state.consoleHistoryCursor = -1;
        } else if (const auto* history = std::get_if<EditorRequestConsoleHistoryIntent>(&intent)) {
            if (history->direction != -1 && history->direction != 1) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Console returned an invalid history direction",
                                         ErrorSubsystem::Editor);
            }
            SelectConsoleHistory(state, history->direction);
        } else if (std::holds_alternative<EditorRequestConsoleCompletionIntent>(intent)) {
            CompleteConsoleCommand(state);
        } else if (std::holds_alternative<EditorExecuteConsoleCommandIntent>(intent)) {
            ExecuteConsoleCommand(state);
        } else if (const auto* scroll = std::get_if<EditorSetConsoleScrollIntent>(&intent)) {
            if (!std::isfinite(scroll->offset) || scroll->offset < 0.0F) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Console returned an invalid scroll offset",
                                         ErrorSubsystem::Editor);
            }
            state.consoleScroll = scroll->offset;
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto SeverityIndex(EditorOutputLogSeverity severity) noexcept -> std::size_t {
    return static_cast<std::size_t>(severity) + 1;
}

[[nodiscard]] auto ApplyOutputResult(EditorUiPreviewWorkspaceState& state,
                                     const EditorOutputLogResult& result) -> Result<void> {
    for (const auto& intent : result.intents) {
        if (const auto* channel = std::get_if<EditorSetOutputLogChannelIntent>(&intent)) {
            const auto found =
                std::find_if(kOutputChannels.begin(), kOutputChannels.end(),
                             [&](const auto& item) { return item.stableId == channel->stableId; });
            if (found == kOutputChannels.end()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Output Log returned an unknown channel",
                                         ErrorSubsystem::Editor);
            }
            state.outputChannel =
                static_cast<std::size_t>(std::distance(kOutputChannels.begin(), found));
        } else if (const auto* severity = std::get_if<EditorSetOutputLogSeverityIntent>(&intent)) {
            if (severity->severity.has_value() &&
                !IsValidEditorOutputLogSeverity(*severity->severity)) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Output Log returned an invalid severity",
                                         ErrorSubsystem::Editor);
            }
            state.outputSeverity =
                severity->severity.has_value() ? SeverityIndex(*severity->severity) : 0;
        } else if (const auto* search = std::get_if<EditorSetOutputLogSearchIntent>(&intent)) {
            state.outputSearch = search->search;
            state.outputScroll = 0.0F;
        } else if (const auto* paused = std::get_if<EditorSetOutputLogPausedIntent>(&intent)) {
            state.outputPaused = paused->paused;
        } else if (const auto* autoScroll =
                       std::get_if<EditorSetOutputLogAutoScrollIntent>(&intent)) {
            state.outputAutoScroll = autoScroll->autoScroll;
        } else if (std::holds_alternative<EditorClearOutputLogIntent>(intent)) {
            state.outputCleared = true;
            state.outputSourceOpened = false;
            state.outputErrorExpanded = false;
            state.outputScroll = 0.0F;
        } else if (const auto* toggle = std::get_if<EditorToggleOutputLogEntryIntent>(&intent)) {
            if (toggle->stableId != "preview.output.shader") {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Output Log returned a non-expandable entry",
                                         ErrorSubsystem::Editor);
            }
            state.outputErrorExpanded = !state.outputErrorExpanded;
        } else if (const auto* action =
                       std::get_if<EditorRequestOutputLogEntryActionIntent>(&intent)) {
            if (action->stableId == "preview.output.imported" &&
                action->action == EditorOutputLogEntryAction::LocateAsset) {
                NavigateEditorUiPreviewAssetFolder(state.assetBrowser, 3);
                state.assetBrowser.selectedAsset = 6;
                state.assetBrowser.search.clear();
                state.trayTab = 0;
            } else if (action->stableId == "preview.output.shader" &&
                       action->action == EditorOutputLogEntryAction::OpenSource) {
                state.outputSourceOpened = true;
            } else {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Output Log returned an invalid entry action",
                                         ErrorSubsystem::Editor);
            }
        } else if (const auto* scroll = std::get_if<EditorSetOutputLogScrollIntent>(&intent)) {
            if (!std::isfinite(scroll->offset) || scroll->offset < 0.0F) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Output Log returned an invalid scroll offset",
                                         ErrorSubsystem::Editor);
            }
            state.outputScroll = scroll->offset;
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto OutputSeverityFromIndex(std::size_t index)
    -> Result<std::optional<EditorOutputLogSeverity>> {
    if (index == 0) {
        return Result<std::optional<EditorOutputLogSeverity>>::Ok(std::nullopt);
    }
    if (index > 4) {
        return Result<std::optional<EditorOutputLogSeverity>>::Err(
            ErrorCode::InvalidState, "Preview Output Log severity is invalid",
            ErrorSubsystem::Editor);
    }
    return Result<std::optional<EditorOutputLogSeverity>>::Ok(
        static_cast<EditorOutputLogSeverity>(index - 1));
}

} // namespace

auto BuildEditorUiPreviewWorkTrayLayout(const EditorUiPreviewWorkspaceState& state,
                                        const EditorUiPreviewLayout& layout)
    -> Result<EditorWorkTrayLayout> {
    return ComputeEditorWorkTrayLayout({.viewport = ToDguiRect(layout.viewport),
                                        .strip = ToDguiRect(layout.workTray),
                                        .preferredDrawerHeight = state.trayDrawerHeight,
                                        .uiScale = 1.0F,
                                        .open = state.trayOpen});
}

auto ApplyEditorUiPreviewWorkTrayResult(EditorUiPreviewWorkspaceState& state,
                                        const EditorWorkTrayResult& result) -> Result<void> {
    auto next = state;
    DUCT_TRY(ApplyWorkTrayResult(next, result));
    state = std::move(next);
    return Result<void>::Ok();
}

auto ApplyEditorUiPreviewConsoleResult(EditorUiPreviewWorkspaceState& state,
                                       const EditorConsoleResult& result) -> Result<void> {
    auto next = state;
    DUCT_TRY(ApplyConsoleResult(next, result));
    state = std::move(next);
    return Result<void>::Ok();
}

auto ApplyEditorUiPreviewOutputLogResult(EditorUiPreviewWorkspaceState& state,
                                         const EditorOutputLogResult& result) -> Result<void> {
    auto next = state;
    DUCT_TRY(ApplyOutputResult(next, result));
    state = std::move(next);
    return Result<void>::Ok();
}

auto DrawEditorUiPreviewWorkTray(dgui::DguiCanvas& canvas, const dgui::DguiContext& dguiContext,
                                 EditorUiPreviewWorkspaceState& state,
                                 const EditorUiPreviewWorkTrayDesc& desc) -> Result<void> {
    auto next = state;
    DUCT_TRY_ASSIGN(auto activeTab, WorkTrayTabFromIndex(next.trayTab));
    if (!std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Preview Work Tray requires a positive UI scale",
                                 ErrorSubsystem::Editor);
    }
    const float scale = desc.uiScale;
    const auto outputLayout = ScaleLayout(scale, desc.logicalLayout);
    DUCT_TRY_ASSIGN(auto shell,
                    DrawEditorWorkTray(canvas, dguiContext,
                                       {.layout = outputLayout,
                                        .model = {.activeTab = activeTab,
                                                  .preferredDrawerHeight = next.trayDrawerHeight,
                                                  .outputErrorCount = 3,
                                                  .backgroundTaskCount = 2,
                                                  .open = next.trayOpen},
                                        .fonts = desc.fonts,
                                        .style = desc.style,
                                        .input = desc.input,
                                        .uiScale = scale,
                                        .interactionEnabled = desc.interactionEnabled}));
    DUCT_TRY(ApplyWorkTrayResult(next, shell));

    if (desc.logicalLayout.open) {
        if (next.trayTab == 0) {
            DUCT_TRY_ASSIGN(auto frameModel,
                            BuildEditorUiPreviewAssetBrowserFrameModel(next.assetBrowser));
            DUCT_TRY_ASSIGN(auto assetResult, DrawEditorAssetBrowser(
                                                  canvas, dguiContext,
                                                  {.rect = outputLayout.content,
                                                   .model = frameModel.Model(next.assetBrowser),
                                                   .uiState = next.assetBrowser.uiState,
                                                   .fonts = {.body = desc.fonts.body,
                                                             .annotation = desc.fonts.annotation},
                                                   .style = desc.assetBrowserStyle,
                                                   .input = desc.input,
                                                   .uiScale = scale,
                                                   .interactionEnabled = desc.interactionEnabled}));
            DUCT_TRY(ApplyEditorUiPreviewAssetBrowserResult(next.assetBrowser, assetResult));
        } else if (next.trayTab == 1) {
            std::vector<std::string> stableIds;
            std::vector<EditorConsoleTranscriptEntryModel> entries;
            DUCT_TRY(BuildConsoleModels(next, stableIds, entries));
            DUCT_TRY_ASSIGN(
                auto console,
                DrawEditorConsole(
                    canvas, dguiContext,
                    {.rect = outputLayout.content,
                     .model = {.contexts = kConsoleContexts,
                               .transcript = entries,
                               .activeContextId = kConsoleContexts[next.consoleContext].stableId,
                               .search = next.consoleSearch,
                               .draft = next.consoleCommand,
                               .scroll = next.consoleScroll,
                               .paused = next.consolePaused,
                               .wrap = next.consoleWrap},
                     .fonts = desc.fonts,
                     .style = desc.style,
                     .input = desc.input,
                     .uiScale = scale,
                     .interactionEnabled = desc.interactionEnabled}));
            DUCT_TRY(ApplyConsoleResult(next, console));
        } else if (next.trayTab == 2) {
            if (next.outputChannel >= kOutputChannels.size()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Preview Output Log channel is invalid",
                                         ErrorSubsystem::Editor);
            }
            DUCT_TRY_ASSIGN(auto severity, OutputSeverityFromIndex(next.outputSeverity));
            DUCT_TRY_ASSIGN(
                auto output,
                DrawEditorOutputLog(
                    canvas, dguiContext,
                    {.rect = outputLayout.content,
                     .model = {.channels = kOutputChannels,
                               .entries = kOutputEntries,
                               .activeChannelId = kOutputChannels[next.outputChannel].stableId,
                               .severity = severity,
                               .search = next.outputSearch,
                               .expandedEntryId = next.outputErrorExpanded ? "preview.output.shader"
                                                                           : std::string_view{},
                               .openedEntryId = next.outputSourceOpened ? "preview.output.shader"
                                                                        : std::string_view{},
                               .counts = {.errors = 3, .warnings = 8, .messages = 142},
                               .scroll = next.outputScroll,
                               .paused = next.outputPaused,
                               .autoScroll = next.outputAutoScroll,
                               .cleared = next.outputCleared},
                     .fonts = desc.fonts,
                     .style = desc.style,
                     .input = desc.input,
                     .uiScale = scale,
                     .interactionEnabled = desc.interactionEnabled}));
            DUCT_TRY(ApplyOutputResult(next, output));
        } else {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Preview Work Tray active tab is invalid",
                                     ErrorSubsystem::Editor);
        }
    }
    state = std::move(next);
    return Result<void>::Ok();
}

} // namespace duct::editor
