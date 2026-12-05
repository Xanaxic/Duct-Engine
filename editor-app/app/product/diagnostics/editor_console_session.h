#pragma once

#include "editor-app/app/product/diagnostics/editor_console_service.h"
#include "engine/ui/editor_surfaces/editor_console_surface.h"

namespace duct::platform {
class Platform;
}

namespace duct::scene {
class World;
}

namespace duct::editor {

struct ConsolePopupCandidates {
    ConsolePopupMode mode = ConsolePopupMode::Closed;
    ConsolePaneScope scope = ConsolePaneScope::All;
    std::string draft;
    const scene::World* world = nullptr;
    std::uint64_t hierarchyRevision = 0;
    std::uint64_t documentGeneration = 0;
    std::size_t historySize = 0;
    ConsoleCompletionResult completion;
    std::vector<ConsoleHistoryMatch> reverse;
    std::size_t refreshCount = 0;
};

struct ConsoleUiState {
    ConsolePaneScope scope = ConsolePaneScope::All;
    bool errorsOnly = false;
    bool wrap = true;
    std::string search;
    std::string draft;
    std::string reverseDraft;
    std::vector<std::uint64_t> searchCollapsed;
    std::string toast;
    float toastSeconds = 0;
    std::uint64_t selectedId = 0;
    std::uint64_t horizontalRow = 0;
    bool following = true;
    float scroll = 0;
    float horizontalScroll = 0;
    ConsolePopupMode popup = ConsolePopupMode::Closed;
    ConsolePopupCandidates popupCandidates;
    std::size_t active = 0;
    std::size_t first = 0;
    bool popupNavigated = false;
    bool focusInputRequested = false;
    bool focusPane = false;
};

class ConsolePaneProjection {
  public:
    [[nodiscard]] auto Build(ConsoleUiState& ui, const ConsoleService& service,
                             const ConsoleExecutionContext& context) -> ConsoleModel;

  private:
    std::vector<ConsoleTranscriptEntryModel> transcript_;
    std::vector<ConsoleCandidateModel> candidates_;
    std::string ghost_;
};

void ApplyConsoleIntents(ConsoleUiState& ui, ConsoleService& service,
                         const ConsoleExecutionContext& context, platform::Platform* platform,
                         std::span<const ConsoleIntent> intents);

} // namespace duct::editor
