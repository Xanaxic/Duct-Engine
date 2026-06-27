#pragma once

#include "engine/rendering/render_core/render_ids.h"

#include <cstdint>
#include <string>
#include <vector>

namespace duct::render {

enum class RenderDiagnosticSeverity : std::uint8_t {
    Info,
    Warning,
    Error,
};

struct RenderDiagnostic {
    RenderDiagnosticSeverity severity = RenderDiagnosticSeverity::Info;
    std::string code;
    std::string message;
};

struct RenderDiagnostics {
    std::vector<RenderDiagnostic> entries;

    void Add(RenderDiagnosticSeverity severity, std::string code, std::string message) {
        entries.push_back(RenderDiagnostic{severity, std::move(code), std::move(message)});
    }

    [[nodiscard]] auto HasErrors() const noexcept -> bool {
        for (const RenderDiagnostic& entry : entries) {
            if (entry.severity == RenderDiagnosticSeverity::Error) {
                return true;
            }
        }
        return false;
    }
};

struct RenderFrameDiagnostics {
    RenderFrameSerial serial{};
    RenderFrameSlot slot{};
    RenderDiagnostics diagnostics;
};

} // namespace duct::render
