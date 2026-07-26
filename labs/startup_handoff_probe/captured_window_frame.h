#pragma once

#include "engine/core/error/result.h"

#include "win32_probe_support.h"

#include <Windows.h>

#include <cstdint>
#include <filesystem>

namespace duct::startup_handoff_probe {

struct CaptureColor {
    std::uint8_t red = 0;
    std::uint8_t green = 0;
    std::uint8_t blue = 0;
};

struct CapturedWindowFrame {
    PixelExtent extent;
    std::uint64_t matchingPixelCount = 0;
    std::uint64_t totalPixelCount = 0;
};

[[nodiscard]] auto CaptureWindowClientBmp(HWND window, const std::filesystem::path& outputPath,
                                          CaptureColor expectedColor, std::uint8_t channelTolerance)
    -> Result<CapturedWindowFrame>;

} // namespace duct::startup_handoff_probe
