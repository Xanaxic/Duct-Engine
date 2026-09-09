#pragma once

#include "engine/rendering/render_core/render_ids.h"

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
    std::vector<Diagnostic> entries;

    void Add(DiagnosticSeverity severity, std::string code, std::string message) {
        entries.push_back(Diagnostic{severity, std::move(code), std::move(message)});
    }

    [[nodiscard]] auto HasErrors() const noexcept -> bool {
        for (const Diagnostic& entry : entries) {
            if (entry.severity == DiagnosticSeverity::Error) {
                return true;
            }
        }
        return false;
    }
};

struct FrameDiagnostics {
    FrameSerial serial{};
    FrameSlot slot{};
    Diagnostics diagnostics;
};

} // namespace duct::render
