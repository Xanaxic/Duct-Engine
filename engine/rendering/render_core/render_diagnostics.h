#pragma once

#include "engine/rendering/render_core/render_ids.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace duct::render {

enum class DiagnosticSeverity : std::uint8_t {
    Info,
    Warning,
    Error,
};

struct Diagnostic {
    DiagnosticSeverity severity = DiagnosticSeverity::Info;
    std::string code;
    std::string message;
};

struct Diagnostics {
    // A lifecycle that keeps rejecting frames appends one diagnostic per attempt, so the entry
    // list is capped. Entries are rejected once the cap is reached instead of evicting the oldest:
    // first occurrences (usually the root cause) and HasErrors() stay stable, back-pressure
    // warnings never grow memory without bound, and DroppedCount() reports what was not retained.
    // No product consumer reads the full list yet; memory sampling reads these counters only.
    static constexpr std::size_t kMaxEntryCount = 64;

    std::vector<Diagnostic> entries;

    void Add(DiagnosticSeverity severity, std::string code, std::string message) {
        if (entries.size() >= kMaxEntryCount) {
            ++droppedCount_;
            return;
        }
        entries.push_back(Diagnostic{severity, std::move(code), std::move(message)});
    }

    [[nodiscard]] auto EntryCount() const noexcept -> std::size_t { return entries.size(); }
    [[nodiscard]] auto DroppedCount() const noexcept -> std::size_t { return droppedCount_; }

    [[nodiscard]] auto HasErrors() const noexcept -> bool {
        for (const Diagnostic& entry : entries) {
            if (entry.severity == DiagnosticSeverity::Error) {
                return true;
            }
        }
        return false;
    }

  private:
    std::size_t droppedCount_ = 0;
};

struct FrameDiagnostics {
    FrameSerial serial{};
    FrameSlot slot{};
    Diagnostics diagnostics;
};

} // namespace duct::render
