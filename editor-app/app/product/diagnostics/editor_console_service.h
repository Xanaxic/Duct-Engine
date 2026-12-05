#pragma once

#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor_framework {
struct Services;
}

namespace duct::rhi {
class Device;
}

namespace duct::editor {

class DomainSession;

enum class ConsoleScope : std::uint8_t { All, Editor, Scene, Render };
enum class ConsoleEntryLevel : std::uint8_t { Info, Success, Warning, Error };
enum class ConsoleCompletionKind : std::uint8_t { Command, CVar, Argument };

struct ConsoleToken {
    std::string text;
    std::size_t start = 0;
    std::size_t end = 0;
};

struct ConsoleSegment {
    std::size_t start = 0;
    std::size_t end = 0;
    std::vector<ConsoleToken> tokens;
};

[[nodiscard]] auto LexConsoleLine(std::string_view line) -> Result<std::vector<ConsoleSegment>>;

struct ConsoleTranscriptEntry {
    std::uint64_t id = 0;
    std::string command;
    ConsoleScope scope = ConsoleScope::Editor;
    std::string time;
    double durationMs = 0;
    std::string output;
    ConsoleEntryLevel level = ConsoleEntryLevel::Info;
    std::string suggestedCommand;
    std::string suggestedLine;
    bool expanded = false;
};

// Inclusive IDs of retained entries from one invocation. Clear does not recycle IDs.
struct ConsoleEntryRange {
    std::uint64_t first = 0;
    std::uint64_t last = 0;

    [[nodiscard]] auto Empty() const noexcept -> bool { return first == 0; }
};

struct ConsoleFilters {
    ConsoleScope scope = ConsoleScope::All;
    bool errorsOnly = false;
    std::string_view search{};
};

struct ConsoleFilterConflicts {
    bool scope = false;
    bool errorsOnly = false;
    bool search = false;
};

// Scene execution and command routing borrow the live DomainSession frame.
struct ConsoleExecutionContext {
    DomainSession* domain = nullptr;
    rhi::Device* rhiDevice = nullptr;
    editor_framework::Services* services = nullptr;
    bool* statsOverlay = nullptr;
};

struct ConsoleCompletionItem {
    ConsoleCompletionKind kind = ConsoleCompletionKind::Command;
    std::string name;
    std::string signatureOrValue;
    std::string description;
    ConsoleScope scope = ConsoleScope::Editor;
    std::vector<std::size_t> matchIndices;
};

struct ConsoleCompletionResult {
    std::size_t replaceStart = 0;
    std::size_t replaceEnd = 0;
    bool isArgument = false;
    bool hasCvarValues = false;
    std::vector<ConsoleCompletionItem> items;
};

struct ConsoleHistoryMatch {
    std::string line;
    std::vector<std::size_t> matchIndices;
};

[[nodiscard]] auto ApplyCompletion(std::string_view input, const ConsoleCompletionResult& result,
                                   std::size_t index) -> std::string;
[[nodiscard]] auto ComputeGhostSuffix(std::string_view input, const ConsoleCompletionResult& result,
                                      std::size_t index = 0) -> std::string;

class ConsoleService final {
  public:
    [[nodiscard]] auto Execute(std::string_view line, const ConsoleExecutionContext& context)
        -> ConsoleEntryRange;
    [[nodiscard]] auto Transcript() const noexcept -> std::span<const ConsoleTranscriptEntry>;
    void ClearTranscript() noexcept;
    void SetExpanded(std::uint64_t id, bool expanded) noexcept;

    [[nodiscard]] auto RelaxFiltersForEntries(ConsoleEntryRange entries,
                                              ConsoleFilters filters) const
        -> ConsoleFilterConflicts;

    [[nodiscard]] auto History() const noexcept -> std::span<const std::string>;
    [[nodiscard]] auto WalkHistory(int step, std::string_view currentDraft)
        -> std::optional<std::string>;
    void ResetHistoryWalk() noexcept;
    [[nodiscard]] auto ReverseHistory(std::string_view query) const
        -> std::vector<ConsoleHistoryMatch>;

    [[nodiscard]] auto Complete(std::string_view input, ConsoleScope preferredScope,
                                const ConsoleExecutionContext& context) const
        -> ConsoleCompletionResult;
    void RefreshCompletionValues(ConsoleCompletionResult& result,
                                 const ConsoleExecutionContext& context) const;

  private:
    void Append(ConsoleTranscriptEntry entry);

    std::vector<ConsoleTranscriptEntry> entries_;
    std::vector<std::string> history_;
    std::optional<std::size_t> historyCursor_;
    std::string historyDraft_;
    std::uint64_t nextId_ = 1;
};

} // namespace duct::editor
