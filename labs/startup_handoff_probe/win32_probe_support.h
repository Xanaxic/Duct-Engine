#pragma once

#include "engine/core/error/result.h"

#include <Windows.h>

#include <cstdint>
#include <string>

namespace duct::startup_handoff_probe {

struct PixelExtent {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

[[nodiscard]] auto MakeWin32ProbeError(const char* operation, DWORD errorCode) -> Error;
[[nodiscard]] auto MakeHresultProbeError(const char* operation, HRESULT result) -> Error;
[[nodiscard]] auto IsPerMonitorV2Awareness(DPI_AWARENESS_CONTEXT context) noexcept -> bool;
[[nodiscard]] auto DpiAwarenessName(DPI_AWARENESS_CONTEXT context) -> std::string;
[[nodiscard]] auto QueryWindowClientExtent(HWND window) -> Result<PixelExtent>;

} // namespace duct::startup_handoff_probe
