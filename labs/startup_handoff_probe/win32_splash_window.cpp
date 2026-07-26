#include "win32_splash_window.h"

#include "win32_probe_support.h"

#include "engine/core/error/error_code.h"

#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <future>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace duct::startup_handoff_probe {

namespace {

constexpr wchar_t kSplashClassName[] = L"DuctStartupHandoffProbeSplash";
constexpr UINT kStatusChangedMessage = WM_APP + 0x41U;

struct DecodedImage {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t stride = 0;
    std::vector<std::byte> pixels;
};

[[nodiscard]] auto DecodeImage(const std::filesystem::path& path) -> Result<DecodedImage> {
    using Microsoft::WRL::ComPtr;

    ComPtr<IWICImagingFactory> factory;
    HRESULT result = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&factory));
    if (FAILED(result)) {
        return Result<DecodedImage>::Err(MakeHresultProbeError("CoCreateInstance(WIC)", result));
    }

    ComPtr<IWICBitmapDecoder> decoder;
    result = factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                WICDecodeMetadataCacheOnLoad, &decoder);
    if (FAILED(result)) {
        return Result<DecodedImage>::Err(
            MakeHresultProbeError("IWICImagingFactory::CreateDecoderFromFilename", result));
    }

    ComPtr<IWICBitmapFrameDecode> frame;
    result = decoder->GetFrame(0, &frame);
    if (FAILED(result)) {
        return Result<DecodedImage>::Err(
            MakeHresultProbeError("IWICBitmapDecoder::GetFrame", result));
    }

    UINT width = 0;
    UINT height = 0;
    result = frame->GetSize(&width, &height);
    if (FAILED(result)) {
        return Result<DecodedImage>::Err(
            MakeHresultProbeError("IWICBitmapFrameDecode::GetSize", result));
    }
    if (width == 0 || height == 0 || width > UINT_MAX / 4U) {
        return Result<DecodedImage>::Err(ErrorCode::InvalidData,
                                         "startup background dimensions are invalid",
                                         ErrorSubsystem::Tooling);
    }

    ComPtr<IWICFormatConverter> converter;
    result = factory->CreateFormatConverter(&converter);
    if (FAILED(result)) {
        return Result<DecodedImage>::Err(
            MakeHresultProbeError("IWICImagingFactory::CreateFormatConverter", result));
    }
    result =
        converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone,
                              nullptr, 0.0, WICBitmapPaletteTypeCustom);
    if (FAILED(result)) {
        return Result<DecodedImage>::Err(
            MakeHresultProbeError("IWICFormatConverter::Initialize", result));
    }

    const std::uint32_t stride = width * 4U;
    const std::uint64_t byteCount = static_cast<std::uint64_t>(stride) * height;
    if (byteCount > UINT_MAX) {
        return Result<DecodedImage>::Err(ErrorCode::InvalidData,
                                         "startup background exceeds WIC copy capacity",
                                         ErrorSubsystem::Tooling);
    }

    std::vector<std::byte> pixels(static_cast<std::size_t>(byteCount));
    result = converter->CopyPixels(nullptr, stride, static_cast<UINT>(byteCount),
                                   reinterpret_cast<BYTE*>(pixels.data()));
    if (FAILED(result)) {
        return Result<DecodedImage>::Err(
            MakeHresultProbeError("IWICBitmapSource::CopyPixels", result));
    }

    return Result<DecodedImage>::Ok(DecodedImage{
        .width = width, .height = height, .stride = stride, .pixels = std::move(pixels)});
}

[[nodiscard]] auto ComputeSplashSize(const RECT& workArea, UINT dpi) -> SIZE {
    const std::int64_t workWidth = workArea.right - workArea.left;
    const std::int64_t workHeight = workArea.bottom - workArea.top;
    const std::int64_t preferredQ = (50LL * dpi + 48LL) / 96LL;
    const std::int64_t fitQ = std::min((workWidth - 2LL * ((32LL * dpi + 48LL) / 96LL)) / 16LL,
                                       (workHeight - 2LL * ((32LL * dpi + 48LL) / 96LL)) / 9LL);
    const std::int64_t smallQ = std::min((7LL * workWidth) / 160LL, (7LL * workHeight) / 90LL);
    const std::int64_t q = std::clamp(std::min({preferredQ, fitQ, smallQ, 200LL}), 1LL, 200LL);
    return SIZE{.cx = static_cast<LONG>(16LL * q), .cy = static_cast<LONG>(9LL * q)};
}

struct SplashWindowState {
    ~SplashWindowState() {
        if (brandFont != nullptr) {
            DeleteObject(brandFont);
        }
        if (statusFont != nullptr) {
            DeleteObject(statusFont);
        }
        if (backgroundBitmap != nullptr) {
            DeleteObject(backgroundBitmap);
        }
    }

    std::filesystem::path backgroundPath;
    DecodedImage image;
    std::mutex statusMutex;
    std::wstring status;
    std::thread thread;
    std::atomic<HWND> window{nullptr};
    std::atomic<bool> closedByUser{false};
    std::atomic<bool> closeRequested{false};
    std::atomic<bool> backgroundPainted{false};
    std::atomic<DWORD> paintError{ERROR_SUCCESS};
    HBITMAP backgroundBitmap = nullptr;
    HFONT brandFont = nullptr;
    HFONT statusFont = nullptr;
    UINT dpi = 96;
};

} // namespace

struct Win32SplashWindow::State final : SplashWindowState {};

namespace {

void PaintSplash(SplashWindowState& state, HWND window) noexcept {
    PAINTSTRUCT paint{};
    HDC deviceContext = BeginPaint(window, &paint);
    if (deviceContext == nullptr) {
        return;
    }

    RECT client{};
    GetClientRect(window, &client);
    const int destinationWidth = client.right - client.left;
    const int destinationHeight = client.bottom - client.top;

    std::uint32_t sourceX = 0;
    std::uint32_t sourceY = 0;
    std::uint32_t sourceWidth = state.image.width;
    std::uint32_t sourceHeight = state.image.height;
    const std::uint64_t sourceWidthTimesDestinationHeight =
        static_cast<std::uint64_t>(sourceWidth) * static_cast<std::uint64_t>(destinationHeight);
    const std::uint64_t sourceHeightTimesDestinationWidth =
        static_cast<std::uint64_t>(sourceHeight) * static_cast<std::uint64_t>(destinationWidth);
    if (sourceWidthTimesDestinationHeight > sourceHeightTimesDestinationWidth) {
        sourceWidth = static_cast<std::uint32_t>(static_cast<std::uint64_t>(sourceHeight) *
                                                 destinationWidth / destinationHeight);
        sourceX = (state.image.width - sourceWidth) / 2U;
    } else if (sourceHeightTimesDestinationWidth > sourceWidthTimesDestinationHeight) {
        sourceHeight = static_cast<std::uint32_t>(static_cast<std::uint64_t>(sourceWidth) *
                                                  destinationHeight / destinationWidth);
        sourceY = (state.image.height - sourceHeight) / 2U;
    }

    HDC sourceDeviceContext = CreateCompatibleDC(deviceContext);
    if (sourceDeviceContext == nullptr) {
        state.paintError.store(GetLastError());
        EndPaint(window, &paint);
        return;
    }
    HGDIOBJ previousBitmap = SelectObject(sourceDeviceContext, state.backgroundBitmap);
    if (previousBitmap == nullptr || previousBitmap == HGDI_ERROR) {
        state.paintError.store(GetLastError());
        DeleteDC(sourceDeviceContext);
        EndPaint(window, &paint);
        return;
    }
    SetStretchBltMode(deviceContext, HALFTONE);
    SetBrushOrgEx(deviceContext, 0, 0, nullptr);
    if (!StretchBlt(deviceContext, 0, 0, destinationWidth, destinationHeight, sourceDeviceContext,
                    static_cast<int>(sourceX), static_cast<int>(sourceY),
                    static_cast<int>(sourceWidth), static_cast<int>(sourceHeight), SRCCOPY)) {
        state.paintError.store(GetLastError());
    } else {
        state.backgroundPainted.store(true);
    }
    SelectObject(sourceDeviceContext, previousBitmap);
    DeleteDC(sourceDeviceContext);

    const int scale = static_cast<int>(state.dpi);
    RECT statusBackground{.left = 0,
                          .top = destinationHeight - MulDiv(60, scale, 96),
                          .right = destinationWidth,
                          .bottom = destinationHeight};
    HBRUSH backgroundBrush = CreateSolidBrush(RGB(10, 12, 15));
    FillRect(deviceContext, &statusBackground, backgroundBrush);
    DeleteObject(backgroundBrush);

    SetBkMode(deviceContext, TRANSPARENT);
    SetTextColor(deviceContext, RGB(224, 227, 232));
    HFONT previousFont = static_cast<HFONT>(SelectObject(deviceContext, state.brandFont));
    RECT brandRect{.left = MulDiv(18, scale, 96),
                   .top = MulDiv(17, scale, 96),
                   .right = destinationWidth - MulDiv(18, scale, 96),
                   .bottom = MulDiv(52, scale, 96)};
    DrawTextW(deviceContext, L"DUCT ENGINE  /  S1-0 PROBE", -1, &brandRect,
              DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);

    std::wstring status;
    {
        std::scoped_lock lock(state.statusMutex);
        status = state.status;
    }
    SelectObject(deviceContext, state.statusFont);
    RECT statusRect{.left = MulDiv(20, scale, 96),
                    .top = destinationHeight - MulDiv(47, scale, 96),
                    .right = destinationWidth - MulDiv(20, scale, 96),
                    .bottom = destinationHeight - MulDiv(18, scale, 96)};
    DrawTextW(deviceContext, status.c_str(), static_cast<int>(status.size()), &statusRect,
              DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

    HBRUSH trackBrush = CreateSolidBrush(RGB(46, 49, 55));
    RECT trackRect{.left = MulDiv(18, scale, 96),
                   .top = destinationHeight - MulDiv(12, scale, 96),
                   .right = destinationWidth - MulDiv(18, scale, 96),
                   .bottom = destinationHeight - MulDiv(7, scale, 96)};
    FillRect(deviceContext, &trackRect, trackBrush);
    DeleteObject(trackBrush);
    HBRUSH progressBrush = CreateSolidBrush(RGB(232, 91, 27));
    RECT progressRect = trackRect;
    progressRect.right = progressRect.left + (trackRect.right - trackRect.left) / 5;
    FillRect(deviceContext, &progressRect, progressBrush);
    DeleteObject(progressBrush);

    SelectObject(deviceContext, previousFont);
    EndPaint(window, &paint);
}

LRESULT CALLBACK SplashWindowProcedure(HWND window, UINT message, WPARAM wParam,
                                       LPARAM lParam) noexcept {
    auto* state = reinterpret_cast<SplashWindowState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        state = static_cast<SplashWindowState*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
    }

    switch (message) {
    case WM_NCHITTEST: {
        const LRESULT hit = DefWindowProcW(window, message, wParam, lParam);
        return hit == HTCLIENT ? HTCAPTION : hit;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        if (state != nullptr) {
            PaintSplash(*state, window);
            return 0;
        }
        break;
    case kStatusChangedMessage:
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    case WM_CLOSE:
        if (state != nullptr && !state->closeRequested.load()) {
            state->closedByUser.store(true);
        }
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        if (state != nullptr) {
            state->window.store(nullptr);
        }
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void RunSplashThread(SplashWindowState& state, std::promise<Result<void>> readyPromise) noexcept {
    const HRESULT initializeResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(initializeResult)) {
        readyPromise.set_value(
            Result<void>::Err(MakeHresultProbeError("CoInitializeEx", initializeResult)));
        return;
    }

    auto decoded = DecodeImage(state.backgroundPath);
    if (decoded.IsErr()) {
        readyPromise.set_value(Result<void>::Err(std::move(decoded).TakeError()));
        CoUninitialize();
        return;
    }
    state.image = std::move(decoded).Unwrap();

    BITMAPINFO bitmapInfo{};
    bitmapInfo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bitmapInfo.bmiHeader.biWidth = static_cast<LONG>(state.image.width);
    bitmapInfo.bmiHeader.biHeight = -static_cast<LONG>(state.image.height);
    bitmapInfo.bmiHeader.biPlanes = 1;
    bitmapInfo.bmiHeader.biBitCount = 32;
    bitmapInfo.bmiHeader.biCompression = BI_RGB;
    void* bitmapPixels = nullptr;
    state.backgroundBitmap =
        CreateDIBSection(nullptr, &bitmapInfo, DIB_RGB_COLORS, &bitmapPixels, nullptr, 0);
    if (state.backgroundBitmap == nullptr || bitmapPixels == nullptr) {
        readyPromise.set_value(
            Result<void>::Err(MakeWin32ProbeError("CreateDIBSection(background)", GetLastError())));
        CoUninitialize();
        return;
    }
    std::memcpy(bitmapPixels, state.image.pixels.data(), state.image.pixels.size());
    state.image.pixels.clear();
    state.image.pixels.shrink_to_fit();

    const HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = SplashWindowProcedure;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = kSplashClassName;
    const ATOM atom = RegisterClassExW(&windowClass);
    if (atom == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        readyPromise.set_value(
            Result<void>::Err(MakeWin32ProbeError("RegisterClassExW", GetLastError())));
        CoUninitialize();
        return;
    }

    POINT cursor{};
    if (!GetCursorPos(&cursor)) {
        cursor = POINT{.x = 0, .y = 0};
    }
    const HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (!GetMonitorInfoW(monitor, &monitorInfo)) {
        readyPromise.set_value(
            Result<void>::Err(MakeWin32ProbeError("GetMonitorInfoW", GetLastError())));
        CoUninitialize();
        return;
    }

    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
                                  kSplashClassName, L"Duct Startup Probe", WS_POPUP,
                                  monitorInfo.rcWork.left, monitorInfo.rcWork.top, 1, 1, nullptr,
                                  nullptr, instance, static_cast<SplashWindowState*>(&state));
    if (window == nullptr) {
        readyPromise.set_value(
            Result<void>::Err(MakeWin32ProbeError("CreateWindowExW", GetLastError())));
        CoUninitialize();
        return;
    }

    state.window.store(window);
    state.dpi = GetDpiForWindow(window);
    if (state.dpi == 0) {
        state.dpi = 96;
    }
    const SIZE clientSize = ComputeSplashSize(monitorInfo.rcWork, state.dpi);
    const int x = monitorInfo.rcWork.left +
                  ((monitorInfo.rcWork.right - monitorInfo.rcWork.left) - clientSize.cx) / 2;
    const int y = monitorInfo.rcWork.top +
                  ((monitorInfo.rcWork.bottom - monitorInfo.rcWork.top) - clientSize.cy) / 2;
    if (!SetWindowPos(window, HWND_TOPMOST, x, y, clientSize.cx, clientSize.cy,
                      SWP_NOACTIVATE | SWP_NOOWNERZORDER)) {
        Error error = MakeWin32ProbeError("SetWindowPos", GetLastError());
        DestroyWindow(window);
        readyPromise.set_value(Result<void>::Err(std::move(error)));
        CoUninitialize();
        return;
    }

    state.brandFont =
        CreateFontW(-MulDiv(10, static_cast<int>(state.dpi), 72), 0, 0, 0, FW_SEMIBOLD, FALSE,
                    FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                    CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
    state.statusFont =
        CreateFontW(-MulDiv(10, static_cast<int>(state.dpi), 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE,
                    FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                    CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
    if (state.brandFont == nullptr || state.statusFont == nullptr) {
        Error error = MakeWin32ProbeError("CreateFontW", GetLastError());
        DestroyWindow(window);
        readyPromise.set_value(Result<void>::Err(std::move(error)));
        if (state.brandFont != nullptr) {
            DeleteObject(state.brandFont);
            state.brandFont = nullptr;
        }
        if (state.statusFont != nullptr) {
            DeleteObject(state.statusFont);
            state.statusFont = nullptr;
        }
        CoUninitialize();
        return;
    }

    ShowWindow(window, SW_SHOWNOACTIVATE);
    if (!RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW)) {
        const DWORD errorCode = GetLastError();
        DestroyWindow(window);
        readyPromise.set_value(
            Result<void>::Err(MakeWin32ProbeError("RedrawWindow(background)", errorCode)));
        CoUninitialize();
        return;
    }
    const auto paintDeadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
    MSG startupMessage{};
    while (!state.backgroundPainted.load() && std::chrono::steady_clock::now() < paintDeadline) {
        MsgWaitForMultipleObjectsEx(0, nullptr, 25, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        while (PeekMessageW(&startupMessage, nullptr, 0, 0, PM_REMOVE)) {
            if (startupMessage.message == WM_QUIT) {
                state.paintError.store(ERROR_CANCELLED);
                break;
            }
            TranslateMessage(&startupMessage);
            DispatchMessageW(&startupMessage);
        }
        if (state.paintError.load() != ERROR_SUCCESS) {
            break;
        }
    }
    if (!state.backgroundPainted.load()) {
        const DWORD errorCode = state.paintError.load();
        DestroyWindow(window);
        readyPromise.set_value(Result<void>::Err(
            MakeWin32ProbeError("StretchBlt(background)",
                                errorCode == ERROR_SUCCESS ? ERROR_INVALID_DATA : errorCode)));
        CoUninitialize();
        return;
    }
    readyPromise.set_value(Result<void>::Ok());

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    if (state.brandFont != nullptr) {
        DeleteObject(state.brandFont);
        state.brandFont = nullptr;
    }
    if (state.statusFont != nullptr) {
        DeleteObject(state.statusFont);
        state.statusFont = nullptr;
    }
    CoUninitialize();
}

} // namespace

Win32SplashWindow::Win32SplashWindow(std::unique_ptr<State> state) : state_(std::move(state)) {}

Win32SplashWindow::Win32SplashWindow(Win32SplashWindow&&) noexcept = default;

auto Win32SplashWindow::operator=(Win32SplashWindow&&) noexcept -> Win32SplashWindow& = default;

Win32SplashWindow::~Win32SplashWindow() {
    if (state_ != nullptr) {
        auto ignored = Close();
        (void)ignored;
    }
}

auto Win32SplashWindow::Create(const std::filesystem::path& backgroundPath,
                               std::wstring_view status) -> Result<Win32SplashWindow> {
    std::error_code fileError;
    if (!std::filesystem::is_regular_file(backgroundPath, fileError)) {
        return Result<Win32SplashWindow>::Err(
            ErrorCode::FileNotFound,
            "startup probe background is missing or not a regular file: " + fileError.message(),
            ErrorSubsystem::IO);
    }

    auto state = std::make_unique<State>();
    state->backgroundPath = backgroundPath;
    state->status.assign(status);
    std::promise<Result<void>> readyPromise;
    auto readyFuture = readyPromise.get_future();
    State* statePointer = state.get();
    state->thread = std::thread([statePointer, promise = std::move(readyPromise)]() mutable {
        RunSplashThread(*statePointer, std::move(promise));
    });

    auto ready = readyFuture.get();
    if (ready.IsErr()) {
        if (state->thread.joinable()) {
            state->thread.join();
        }
        return Result<Win32SplashWindow>::Err(std::move(ready).TakeError());
    }
    return Result<Win32SplashWindow>::Ok(Win32SplashWindow{std::move(state)});
}

auto Win32SplashWindow::UpdateStatus(std::wstring_view status) -> Result<void> {
    if (state_ == nullptr || state_->closeRequested.load()) {
        return Result<void>::Err(ErrorCode::InvalidState, "startup probe splash is closed",
                                 ErrorSubsystem::Platform);
    }
    HWND window = state_->window.load();
    if (window == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "startup probe splash native window is unavailable",
                                 ErrorSubsystem::Platform);
    }
    {
        std::scoped_lock lock(state_->statusMutex);
        state_->status.assign(status);
    }
    if (!PostMessageW(window, kStatusChangedMessage, 0, 0)) {
        return Result<void>::Err(MakeWin32ProbeError("PostMessageW(status)", GetLastError()));
    }
    return Result<void>::Ok();
}

auto Win32SplashWindow::Close() -> Result<void> {
    if (state_ == nullptr) {
        return Result<void>::Ok();
    }
    const bool firstClose = !state_->closeRequested.exchange(true);
    HWND window = state_->window.load();
    std::optional<Error> postError;
    if (firstClose && window != nullptr && !PostMessageW(window, WM_CLOSE, 0, 0)) {
        postError = MakeWin32ProbeError("PostMessageW(close)", GetLastError());
    }
    if (state_->thread.joinable()) {
        state_->thread.join();
    }
    if (postError.has_value()) {
        return Result<void>::Err(std::move(*postError));
    }
    return Result<void>::Ok();
}

auto Win32SplashWindow::NativeHandle() const noexcept -> HWND {
    return state_ != nullptr ? state_->window.load() : nullptr;
}

auto Win32SplashWindow::WasClosedByUser() const noexcept -> bool {
    return state_ != nullptr && state_->closedByUser.load();
}

} // namespace duct::startup_handoff_probe
