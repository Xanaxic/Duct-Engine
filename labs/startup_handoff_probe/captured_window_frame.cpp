#include "captured_window_frame.h"

#include "engine/core/error/error_code.h"

#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

namespace duct::startup_handoff_probe {

namespace {

class GdiCapture final {
  public:
    GdiCapture() = default;
    GdiCapture(const GdiCapture&) = delete;
    auto operator=(const GdiCapture&) -> GdiCapture& = delete;

    ~GdiCapture() {
        if (memoryDeviceContext_ != nullptr && previousBitmap_ != nullptr) {
            SelectObject(memoryDeviceContext_, previousBitmap_);
        }
        if (bitmap_ != nullptr) {
            DeleteObject(bitmap_);
        }
        if (memoryDeviceContext_ != nullptr) {
            DeleteDC(memoryDeviceContext_);
        }
        if (screenDeviceContext_ != nullptr) {
            ReleaseDC(nullptr, screenDeviceContext_);
        }
    }

    [[nodiscard]] auto Initialize(std::int32_t width, std::int32_t height) -> Result<void> {
        screenDeviceContext_ = GetDC(nullptr);
        if (screenDeviceContext_ == nullptr) {
            return Result<void>::Err(MakeWin32ProbeError("GetDC(desktop)", GetLastError()));
        }
        memoryDeviceContext_ = CreateCompatibleDC(screenDeviceContext_);
        if (memoryDeviceContext_ == nullptr) {
            return Result<void>::Err(MakeWin32ProbeError("CreateCompatibleDC", GetLastError()));
        }

        BITMAPINFO bitmapInfo{};
        bitmapInfo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bitmapInfo.bmiHeader.biWidth = width;
        bitmapInfo.bmiHeader.biHeight = -height;
        bitmapInfo.bmiHeader.biPlanes = 1;
        bitmapInfo.bmiHeader.biBitCount = 32;
        bitmapInfo.bmiHeader.biCompression = BI_RGB;
        bitmap_ = CreateDIBSection(screenDeviceContext_, &bitmapInfo, DIB_RGB_COLORS,
                                   reinterpret_cast<void**>(&pixels_), nullptr, 0);
        if (bitmap_ == nullptr || pixels_ == nullptr) {
            return Result<void>::Err(MakeWin32ProbeError("CreateDIBSection", GetLastError()));
        }
        HGDIOBJ previousBitmap = SelectObject(memoryDeviceContext_, bitmap_);
        if (previousBitmap == nullptr || previousBitmap == HGDI_ERROR) {
            return Result<void>::Err(MakeWin32ProbeError("SelectObject", GetLastError()));
        }
        previousBitmap_ = previousBitmap;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto Capture(POINT source, std::int32_t width, std::int32_t height)
        -> Result<void> {
        if (!BitBlt(memoryDeviceContext_, 0, 0, width, height, screenDeviceContext_, source.x,
                    source.y, SRCCOPY | CAPTUREBLT)) {
            return Result<void>::Err(MakeWin32ProbeError("BitBlt", GetLastError()));
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto Pixels() const noexcept -> const std::byte* { return pixels_; }

  private:
    HDC screenDeviceContext_ = nullptr;
    HDC memoryDeviceContext_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ previousBitmap_ = nullptr;
    std::byte* pixels_ = nullptr;
};

[[nodiscard]] auto ChannelMatches(std::uint8_t actual, std::uint8_t expected,
                                  std::uint8_t tolerance) noexcept -> bool {
    return std::abs(static_cast<int>(actual) - static_cast<int>(expected)) <= tolerance;
}

[[nodiscard]] auto WriteBitmap(const std::filesystem::path& outputPath, const std::byte* pixels,
                               std::int32_t width, std::int32_t height) -> Result<void> {
    const std::uint64_t pixelBytes =
        static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height) * 4ULL;
    const std::uint64_t fileBytes =
        sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER) + pixelBytes;
    if (fileBytes > std::numeric_limits<DWORD>::max()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "captured frame exceeds BMP file-size capacity",
                                 ErrorSubsystem::Tooling);
    }

    BITMAPFILEHEADER fileHeader{};
    fileHeader.bfType = 0x4D42U;
    fileHeader.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    fileHeader.bfSize = static_cast<DWORD>(fileBytes);

    BITMAPINFOHEADER infoHeader{};
    infoHeader.biSize = sizeof(BITMAPINFOHEADER);
    infoHeader.biWidth = width;
    infoHeader.biHeight = -height;
    infoHeader.biPlanes = 1;
    infoHeader.biBitCount = 32;
    infoHeader.biCompression = BI_RGB;
    infoHeader.biSizeImage = static_cast<DWORD>(pixelBytes);

    std::ofstream output(outputPath, std::ios::binary | std::ios::trunc);
    if (!output) {
        return Result<void>::Err(ErrorCode::PermissionDenied,
                                 "failed to open captured frame output", ErrorSubsystem::IO);
    }
    output.write(reinterpret_cast<const char*>(&fileHeader), sizeof(fileHeader));
    output.write(reinterpret_cast<const char*>(&infoHeader), sizeof(infoHeader));
    output.write(reinterpret_cast<const char*>(pixels), static_cast<std::streamsize>(pixelBytes));
    output.flush();
    if (!output) {
        return Result<void>::Err(ErrorCode::DiskFull, "failed while writing captured frame",
                                 ErrorSubsystem::IO);
    }
    return Result<void>::Ok();
}

} // namespace

auto CaptureWindowClientBmp(HWND window, const std::filesystem::path& outputPath,
                            CaptureColor expectedColor, std::uint8_t channelTolerance)
    -> Result<CapturedWindowFrame> {
    if (window == nullptr || !IsWindow(window)) {
        return Result<CapturedWindowFrame>::Err(ErrorCode::InvalidData,
                                                "frame capture requires a valid HWND",
                                                ErrorSubsystem::Platform);
    }
    if (!IsWindowVisible(window)) {
        return Result<CapturedWindowFrame>::Err(ErrorCode::InvalidState,
                                                "frame capture requires a visible window",
                                                ErrorSubsystem::Platform);
    }

    RECT client{};
    if (!GetClientRect(window, &client)) {
        return Result<CapturedWindowFrame>::Err(
            MakeWin32ProbeError("GetClientRect(capture)", GetLastError()));
    }
    const std::int32_t width = client.right - client.left;
    const std::int32_t height = client.bottom - client.top;
    if (width <= 0 || height <= 0) {
        return Result<CapturedWindowFrame>::Err(ErrorCode::InvalidState,
                                                "captured client extent is zero or negative",
                                                ErrorSubsystem::Platform);
    }
    POINT source{.x = client.left, .y = client.top};
    if (!ClientToScreen(window, &source)) {
        return Result<CapturedWindowFrame>::Err(
            MakeWin32ProbeError("ClientToScreen(capture)", GetLastError()));
    }

    const HRESULT flushResult = DwmFlush();
    if (FAILED(flushResult)) {
        return Result<CapturedWindowFrame>::Err(
            MakeHresultProbeError("DwmFlush(capture)", flushResult));
    }

    GdiCapture capture;
    auto initializeResult = capture.Initialize(width, height);
    if (initializeResult.IsErr()) {
        return Result<CapturedWindowFrame>::Err(std::move(initializeResult).TakeError());
    }
    auto captureResult = capture.Capture(source, width, height);
    if (captureResult.IsErr()) {
        return Result<CapturedWindowFrame>::Err(std::move(captureResult).TakeError());
    }
    auto writeResult = WriteBitmap(outputPath, capture.Pixels(), width, height);
    if (writeResult.IsErr()) {
        return Result<CapturedWindowFrame>::Err(std::move(writeResult).TakeError());
    }

    const std::uint64_t pixelCount =
        static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
    std::uint64_t matchingPixelCount = 0;
    for (std::uint64_t index = 0; index < pixelCount; ++index) {
        const auto* pixel = reinterpret_cast<const std::uint8_t*>(capture.Pixels() + index * 4ULL);
        if (ChannelMatches(pixel[2], expectedColor.red, channelTolerance) &&
            ChannelMatches(pixel[1], expectedColor.green, channelTolerance) &&
            ChannelMatches(pixel[0], expectedColor.blue, channelTolerance)) {
            ++matchingPixelCount;
        }
    }

    return Result<CapturedWindowFrame>::Ok(
        CapturedWindowFrame{.extent = PixelExtent{.width = static_cast<std::uint32_t>(width),
                                                  .height = static_cast<std::uint32_t>(height)},
                            .matchingPixelCount = matchingPixelCount,
                            .totalPixelCount = pixelCount});
}

} // namespace duct::startup_handoff_probe
