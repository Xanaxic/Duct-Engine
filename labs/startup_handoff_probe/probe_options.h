#pragma once

#include "engine/core/error/result.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>

namespace duct::startup_handoff_probe {

enum class ProbeMode : std::uint8_t {
    WindowOnly,
    Vulkan,
    D3D12,
};

struct ProbeOptions {
    ProbeMode mode = ProbeMode::WindowOnly;
    std::filesystem::path backgroundPath;
    std::filesystem::path outputDirectory;
    std::string runId = "manual";
    std::chrono::milliseconds observationDuration{1500};
    bool enableValidation = true;
};

[[nodiscard]] auto ParseProbeOptions(int argc, wchar_t** argv) -> Result<ProbeOptions>;
[[nodiscard]] auto ProbeModeName(ProbeMode mode) noexcept -> const char*;
void PrintProbeUsage();

} // namespace duct::startup_handoff_probe
