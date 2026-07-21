#include "engine/platform/startup_presentation/win32/startup_window_compositor_win32.h"

#include "engine/core/error/error_code.h"
#include "engine/platform/startup_presentation/win32/startup_window_image_win32.h"
#include "engine/platform/startup_presentation/win32/startup_window_text_win32.h"
#include "engine/platform/startup_presentation/win32/startup_window_win32_internal.h"

#if defined(DUCT_PLATFORM_WINDOWS)

#include <d2d1.h>
#include <d2d1helper.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <new>
#include <string>
#include <string_view>
#include <utility>

namespace duct::startup_presentation::detail::win32 {
namespace {

using Microsoft::WRL::ComPtr;

[[nodiscard]] auto InvalidCompositorData(std::string message) -> Error {
    return Error(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Platform);
}

[[nodiscard]] auto ToD2DColor(const RgbaColor& color) noexcept -> D2D1_COLOR_F {
    return D2D1::ColorF(color.red, color.green, color.blue, color.alpha);
}

[[nodiscard]] auto ToD2DRect(const DipRect& rect) noexcept -> D2D1_RECT_F {
    return D2D1::RectF(rect.x, rect.y, rect.x + rect.width, rect.y + rect.height);
}

[[nodiscard]] auto ToD2DRect(const StartupPhysicalRect& rect) noexcept -> D2D1_RECT_F {
    return D2D1::RectF(rect.x, rect.y, rect.x + rect.width, rect.y + rect.height);
}

[[nodiscard]] auto FindBackground(const StartupSplashSpec& spec, std::uint16_t scalePercent)
    -> Result<StartupImageVariant> {
    const auto found = std::find_if(spec.assets.backgrounds.begin(), spec.assets.backgrounds.end(),
                                    [scalePercent](const StartupImageVariant& variant) {
                                        return variant.scalePercent == scalePercent;
                                    });
    if (found == spec.assets.backgrounds.end()) {
        return Result<StartupImageVariant>::Err(
            InvalidCompositorData("Startup background catalog lost the resolved density tier"));
    }
    return Result<StartupImageVariant>::Ok(*found);
}

[[nodiscard]] auto ValidateAnimationFrame(const StartupAnimationFrame& frame) -> Result<void> {
    const bool validProgress = std::isfinite(frame.progressFillFraction) &&
                               frame.progressFillFraction >= 0.0 &&
                               frame.progressFillFraction <= 1.0;
    const bool validActivity =
        !frame.activityVisible ||
        (std::isfinite(frame.activityStartFraction) && std::isfinite(frame.activityEndFraction) &&
         std::isfinite(frame.activityOpacity) && frame.activityStartFraction >= 0.0 &&
         frame.activityStartFraction < frame.activityEndFraction &&
         frame.activityStartFraction >= frame.progressFillFraction &&
         frame.activityEndFraction <= 1.0 && frame.activityOpacity >= 0.0F &&
         frame.activityOpacity <= 1.0F);
    if (frame.statusEllipsisCount > 3 || frame.nextTickMilliseconds == 0 || !validProgress ||
        !validActivity) {
        return Result<void>::Err(
            InvalidCompositorData("Startup compositor received an invalid animation frame"));
    }
    return Result<void>::Ok();
}

} // namespace

struct StartupWindowCompositorReconfiguration::Impl final {
    StartupPhysicalLayout layout{};
    PixelSize backgroundPixels{};
    std::unique_ptr<StartupBackgroundImage> backgroundImage;
};

struct StartupWindowCompositor::Impl final {
    Impl(HWND nativeWindow, const StartupSplashSpec& startupSpec,
         StartupPhysicalLayout physicalLayout)
        : window(nativeWindow), spec(startupSpec), layout(physicalLayout) {}

    [[nodiscard]] auto Initialize() -> Result<void> {
        auto selected = FindBackground(spec, layout.backgroundScalePercent);
        if (selected.IsErr()) {
            return Result<void>::Err(std::move(selected).TakeError());
        }
        const StartupImageVariant& selectedVariant = selected.Unwrap();
        auto decoded = StartupBackgroundImage::Decode(selectedVariant);
        if (decoded.IsErr()) {
            return Result<void>::Err(std::move(decoded).TakeError());
        }
        backgroundImage = std::move(decoded).Unwrap();
        backgroundPixels = selectedVariant.expectedPixels;

        auto createdText = StartupTextRenderer::Create(spec.style);
        if (createdText.IsErr()) {
            return Result<void>::Err(std::move(createdText).TakeError());
        }
        textRenderer = std::move(createdText).Unwrap();

        const HRESULT result = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                                 d2dFactory.ReleaseAndGetAddressOf());
        if (FAILED(result)) {
            return Result<void>::Err(MakeHResultError("D2D1CreateFactory", result));
        }
        return CreateDeviceResources();
    }

    [[nodiscard]] auto Draw(const StartupSplashSnapshot& snapshot,
                            const StartupAnimationFrame& animation, StartupRedrawScope scope)
        -> Result<void> {
        auto animationValidation = ValidateAnimationFrame(animation);
        if (animationValidation.IsErr()) {
            return animationValidation;
        }
        auto preparedText = textRenderer->Prepare(snapshot, animation.statusEllipsisCount);
        if (preparedText.IsErr()) {
            return Result<void>::Err(std::move(preparedText).TakeError());
        }

        HRESULT result = DrawOnce(preparedText.Unwrap(), animation, scope);
        if (result != D2DERR_RECREATE_TARGET) {
            if (FAILED(result)) {
                return Result<void>::Err(MakeHResultError("ID2D1RenderTarget::EndDraw", result));
            }
            return Result<void>::Ok();
        }

        DiscardDeviceResources();
        auto recreate = CreateDeviceResources();
        if (recreate.IsErr()) {
            return recreate;
        }

        // Recreated targets have no retained contents, so the single bounded retry is full-frame.
        result = DrawOnce(preparedText.Unwrap(), animation, StartupRedrawScope::Full);
        if (FAILED(result)) {
            return Result<void>::Err(
                MakeHResultError("ID2D1RenderTarget::EndDraw(after recreate)", result));
        }
        return Result<void>::Ok();
    }

    void InjectEndDrawRecreateFailuresForTest(std::uint32_t count) noexcept {
        injectedRecreateFailures = count;
    }

    [[nodiscard]] auto QueryValidatedClientSize(const StartupPhysicalLayout& expectedLayout)
        -> Result<D2D1_SIZE_U> {
        RECT client{};
        if (!GetClientRect(window, &client)) {
            return Result<D2D1_SIZE_U>::Err(
                MakeWin32Error("GetClientRect(startup compositor)", GetLastError()));
        }
        const LONG width = client.right - client.left;
        const LONG height = client.bottom - client.top;
        if (width <= 0 || height <= 0 ||
            static_cast<std::uint32_t>(width) != expectedLayout.clientSize.width ||
            static_cast<std::uint32_t>(height) != expectedLayout.clientSize.height) {
            return Result<D2D1_SIZE_U>::Err(InvalidCompositorData(
                "Startup compositor client area does not match the resolved physical layout"));
        }
        return Result<D2D1_SIZE_U>::Ok(
            D2D1::SizeU(static_cast<UINT32>(width), static_cast<UINT32>(height)));
    }

    [[nodiscard]] auto CreateBitmapForImage(StartupBackgroundImage& image,
                                            ComPtr<ID2D1Bitmap>& destination) -> Result<void> {
        const D2D1_BITMAP_PROPERTIES bitmapProperties = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0F,
            96.0F);
        const HRESULT result = renderTarget->CreateBitmapFromWicBitmap(
            image.Bitmap(), &bitmapProperties, destination.ReleaseAndGetAddressOf());
        if (FAILED(result)) {
            return Result<void>::Err(
                MakeHResultError("ID2D1RenderTarget::CreateBitmapFromWicBitmap", result));
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto CreateDeviceResources() -> Result<void> {
        auto clientSize = QueryValidatedClientSize(layout);
        if (clientSize.IsErr()) {
            return Result<void>::Err(std::move(clientSize).TakeError());
        }

        const D2D1_RENDER_TARGET_PROPERTIES targetProperties = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0F, 96.0F);
        const D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProperties = D2D1::HwndRenderTargetProperties(
            window, clientSize.Unwrap(), D2D1_PRESENT_OPTIONS_RETAIN_CONTENTS);

        HRESULT result =
            d2dFactory->CreateHwndRenderTarget(targetProperties, hwndProperties, &renderTarget);
        if (FAILED(result)) {
            return Result<void>::Err(
                MakeHResultError("ID2D1Factory::CreateHwndRenderTarget", result));
        }

        auto bitmap = CreateBitmapForImage(*backgroundImage, backgroundBitmap);
        if (bitmap.IsErr()) {
            DiscardDeviceResources();
            return bitmap;
        }
        auto brushes = CreateBrushes();
        if (brushes.IsErr()) {
            DiscardDeviceResources();
            return brushes;
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto
    CommitReconfiguration(StartupPhysicalLayout nextLayout,
                          std::unique_ptr<StartupBackgroundImage> replacementBackgroundImage,
                          PixelSize replacementBackgroundPixels,
                          const StartupSplashSnapshot& snapshot,
                          const StartupAnimationFrame& animation) -> Result<void> {
        if (renderTarget == nullptr || backgroundImage == nullptr || backgroundBitmap == nullptr) {
            return Result<void>::Err(
                MakeStateError("Startup compositor cannot reconfigure without live resources"));
        }

        auto clientSize = QueryValidatedClientSize(nextLayout);
        if (clientSize.IsErr()) {
            return Result<void>::Err(std::move(clientSize).TakeError());
        }
        if (nextLayout.clientSize != layout.clientSize) {
            const D2D1_SIZE_U nextClientSize = clientSize.Unwrap();
            const HRESULT resized = renderTarget->Resize(&nextClientSize);
            if (FAILED(resized)) {
                return Result<void>::Err(
                    MakeHResultError("ID2D1HwndRenderTarget::Resize(DPI change)", resized));
            }
        }

        ComPtr<ID2D1Bitmap> replacementBitmap;
        if (replacementBackgroundImage != nullptr) {
            auto bitmap = CreateBitmapForImage(*replacementBackgroundImage, replacementBitmap);
            if (bitmap.IsErr()) {
                return bitmap;
            }
        }

        layout = nextLayout;
        if (replacementBackgroundImage != nullptr) {
            backgroundImage.swap(replacementBackgroundImage);
            backgroundPixels = replacementBackgroundPixels;
            std::swap(backgroundBitmap, replacementBitmap);
        }
        // The replaced image/bitmap stay alive in the local staging owners through the first full
        // draw. They are released only when this commit returns.
        return Draw(snapshot, animation, StartupRedrawScope::Full);
    }

    [[nodiscard]] auto CreateBrushes() -> Result<void> {
        struct BrushRequest final {
            const RgbaColor* color;
            ComPtr<ID2D1SolidColorBrush>* destination;
            std::string_view operation;
        };
        const std::array requests = {
            BrushRequest{&spec.style.textPrimary, &primaryBrush,
                         "CreateSolidColorBrush(text primary)"},
            BrushRequest{&spec.style.textSecondary, &secondaryBrush,
                         "CreateSolidColorBrush(text secondary)"},
            BrushRequest{&spec.style.progressTrack, &progressTrackBrush,
                         "CreateSolidColorBrush(progress track)"},
            BrushRequest{&spec.style.progressFill, &progressFillBrush,
                         "CreateSolidColorBrush(progress fill)"},
            BrushRequest{&spec.style.progressFill, &activityFillBrush,
                         "CreateSolidColorBrush(activity fill)"},
        };
        for (const BrushRequest& request : requests) {
            const HRESULT result = renderTarget->CreateSolidColorBrush(
                ToD2DColor(*request.color), request.destination->ReleaseAndGetAddressOf());
            if (FAILED(result)) {
                return Result<void>::Err(MakeHResultError(request.operation, result));
            }
        }
        return Result<void>::Ok();
    }

    void DiscardDeviceResources() noexcept {
        activityFillBrush.Reset();
        progressFillBrush.Reset();
        progressTrackBrush.Reset();
        secondaryBrush.Reset();
        primaryBrush.Reset();
        backgroundBitmap.Reset();
        renderTarget.Reset();
    }

    void DrawBackground() const noexcept {
        const D2D1_RECT_F destination =
            D2D1::RectF(0.0F, 0.0F, static_cast<float>(layout.clientSize.width),
                        static_cast<float>(layout.clientSize.height));
        const D2D1_RECT_F source =
            D2D1::RectF(0.0F, 0.0F, static_cast<float>(backgroundPixels.width),
                        static_cast<float>(backgroundPixels.height));
        renderTarget->DrawBitmap(backgroundBitmap.Get(), destination, 1.0F,
                                 D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, source);
    }

    void DrawBackgroundWithin(const DipRect& dirtyRect) const noexcept {
        const StartupPhysicalRect physical = TransformStartupDipRect(dirtyRect, layout);
        renderTarget->PushAxisAlignedClip(ToD2DRect(physical), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        DrawBackground();
        renderTarget->PopAxisAlignedClip();
    }

    void DrawOverlay(const PreparedStartupText& preparedText,
                     const StartupAnimationFrame& animation) const noexcept {
        textRenderer->Draw(*renderTarget.Get(), preparedText, spec.layout, *primaryBrush.Get(),
                           *secondaryBrush.Get());

        const D2D1_RECT_F track = ToD2DRect(spec.layout.progress);
        renderTarget->FillRectangle(track, progressTrackBrush.Get());
        if (animation.activityVisible) {
            D2D1_RECT_F activity = track;
            activity.left +=
                static_cast<float>(animation.activityStartFraction * spec.layout.progress.width);
            activity.right = track.left + static_cast<float>(animation.activityEndFraction *
                                                             spec.layout.progress.width);
            activityFillBrush->SetOpacity(animation.activityOpacity);
            renderTarget->FillRectangle(activity, activityFillBrush.Get());
        }

        D2D1_RECT_F fill = track;
        fill.right = fill.left + static_cast<float>(animation.progressFillFraction *
                                                    spec.layout.progress.width);
        if (fill.right > fill.left) {
            renderTarget->FillRectangle(fill, progressFillBrush.Get());
        }
    }

    [[nodiscard]] auto DrawOnce(const PreparedStartupText& preparedText,
                                const StartupAnimationFrame& animation,
                                StartupRedrawScope scope) noexcept -> HRESULT {
        renderTarget->BeginDraw();
        renderTarget->SetTransform(D2D1::Matrix3x2F::Identity());
        if (scope == StartupRedrawScope::Full) {
            renderTarget->Clear(D2D1::ColorF(0.0F, 0.0F, 0.0F, 1.0F));
            DrawBackground();
        } else {
            DrawBackgroundWithin(spec.layout.brand);
            DrawBackgroundWithin(spec.layout.action);
            DrawBackgroundWithin(spec.layout.subject);
            DrawBackgroundWithin(spec.layout.status);
            DrawBackgroundWithin(spec.layout.version);
            DrawBackgroundWithin(spec.layout.progress);
        }
        const float designScale = static_cast<float>(layout.designScaleGridQ) /
                                  static_cast<float>(kStartupBaseDesignGridQ);
        renderTarget->SetTransform(D2D1::Matrix3x2F::Scale(designScale, designScale));
        DrawOverlay(preparedText, animation);
        renderTarget->SetTransform(D2D1::Matrix3x2F::Identity());
        const HRESULT actual = renderTarget->EndDraw();
        if (FAILED(actual)) {
            return actual;
        }
        if (injectedRecreateFailures > 0) {
            --injectedRecreateFailures;
            return D2DERR_RECREATE_TARGET;
        }
        return actual;
    }

    HWND window = nullptr;
    StartupSplashSpec spec;
    StartupPhysicalLayout layout{};
    PixelSize backgroundPixels{};
    std::unique_ptr<StartupBackgroundImage> backgroundImage;
    std::unique_ptr<StartupTextRenderer> textRenderer;
    ComPtr<ID2D1Factory> d2dFactory;
    ComPtr<ID2D1HwndRenderTarget> renderTarget;
    ComPtr<ID2D1Bitmap> backgroundBitmap;
    ComPtr<ID2D1SolidColorBrush> primaryBrush;
    ComPtr<ID2D1SolidColorBrush> secondaryBrush;
    ComPtr<ID2D1SolidColorBrush> progressTrackBrush;
    ComPtr<ID2D1SolidColorBrush> progressFillBrush;
    ComPtr<ID2D1SolidColorBrush> activityFillBrush;
    std::uint32_t injectedRecreateFailures = 0;
};

auto StartupWindowCompositor::Create(HWND window, const StartupSplashSpec& spec,
                                     StartupPhysicalLayout layout)
    -> Result<std::unique_ptr<StartupWindowCompositor>> {
    if (window == nullptr) {
        return Result<std::unique_ptr<StartupWindowCompositor>>::Err(
            MakeStateError("Startup compositor requires a valid HWND"));
    }

    try {
        auto impl = std::make_unique<Impl>(window, spec, layout);
        auto initialize = impl->Initialize();
        if (initialize.IsErr()) {
            return Result<std::unique_ptr<StartupWindowCompositor>>::Err(
                std::move(initialize).TakeError());
        }
        return Result<std::unique_ptr<StartupWindowCompositor>>::Ok(
            std::unique_ptr<StartupWindowCompositor>(new StartupWindowCompositor(std::move(impl))));
    } catch (const std::bad_alloc&) {
        return Result<std::unique_ptr<StartupWindowCompositor>>::Err(
            ErrorCode::OutOfMemory, "Unable to allocate startup compositor resources",
            ErrorSubsystem::Platform);
    }
}

StartupWindowCompositor::StartupWindowCompositor(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl)) {}

StartupWindowCompositor::~StartupWindowCompositor() = default;

StartupWindowCompositorReconfiguration::StartupWindowCompositorReconfiguration(
    std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl)) {}

StartupWindowCompositorReconfiguration::StartupWindowCompositorReconfiguration(
    StartupWindowCompositorReconfiguration&&) noexcept = default;

auto StartupWindowCompositorReconfiguration::operator=(
    StartupWindowCompositorReconfiguration&&) noexcept
    -> StartupWindowCompositorReconfiguration& = default;

StartupWindowCompositorReconfiguration::~StartupWindowCompositorReconfiguration() = default;

auto StartupWindowCompositor::Draw(const StartupSplashSnapshot& snapshot,
                                   const StartupAnimationFrame& animation, StartupRedrawScope scope)
    -> Result<void> {
    try {
        return impl_->Draw(snapshot, animation, scope);
    } catch (const std::bad_alloc&) {
        return Result<void>::Err(ErrorCode::OutOfMemory,
                                 "Unable to allocate startup compositor failure diagnostics",
                                 ErrorSubsystem::Platform);
    }
}

auto StartupWindowCompositor::PrepareReconfiguration(StartupPhysicalLayout nextLayout)
    -> Result<StartupWindowCompositorReconfiguration> {
    try {
        if (nextLayout.clientSize.width == 0 || nextLayout.clientSize.height == 0 ||
            nextLayout.designScaleGridQ == 0 || nextLayout.backgroundScalePercent == 0) {
            return Result<StartupWindowCompositorReconfiguration>::Err(
                InvalidCompositorData("Startup compositor received an invalid reconfiguration"));
        }

        auto staged = std::make_unique<StartupWindowCompositorReconfiguration::Impl>();
        staged->layout = nextLayout;
        if (nextLayout.backgroundScalePercent != impl_->layout.backgroundScalePercent) {
            auto selected = FindBackground(impl_->spec, nextLayout.backgroundScalePercent);
            if (selected.IsErr()) {
                return Result<StartupWindowCompositorReconfiguration>::Err(
                    std::move(selected).TakeError());
            }
            const StartupImageVariant& selectedVariant = selected.Unwrap();
            auto decoded = StartupBackgroundImage::Decode(selectedVariant);
            if (decoded.IsErr()) {
                return Result<StartupWindowCompositorReconfiguration>::Err(
                    std::move(decoded).TakeError());
            }
            staged->backgroundPixels = selectedVariant.expectedPixels;
            staged->backgroundImage = std::move(decoded).Unwrap();
        }
        return Result<StartupWindowCompositorReconfiguration>::Ok(
            StartupWindowCompositorReconfiguration(std::move(staged)));
    } catch (const std::bad_alloc&) {
        return Result<StartupWindowCompositorReconfiguration>::Err(
            ErrorCode::OutOfMemory,
            "Unable to allocate startup compositor reconfiguration resources",
            ErrorSubsystem::Platform);
    }
}

auto StartupWindowCompositor::CommitReconfiguration(
    StartupWindowCompositorReconfiguration&& reconfiguration, const StartupSplashSnapshot& snapshot,
    const StartupAnimationFrame& animation) -> Result<void> {
    if (reconfiguration.impl_ == nullptr) {
        return Result<void>::Err(
            MakeStateError("Startup compositor reconfiguration was already consumed"));
    }
    try {
        auto staged = std::move(reconfiguration.impl_);
        return impl_->CommitReconfiguration(staged->layout, std::move(staged->backgroundImage),
                                            staged->backgroundPixels, snapshot, animation);
    } catch (const std::bad_alloc&) {
        return Result<void>::Err(
            ErrorCode::OutOfMemory,
            "Unable to allocate startup compositor reconfiguration diagnostics",
            ErrorSubsystem::Platform);
    }
}

void StartupWindowCompositor::InjectEndDrawRecreateFailuresForTest(std::uint32_t count) noexcept {
    impl_->InjectEndDrawRecreateFailuresForTest(count);
}

} // namespace duct::startup_presentation::detail::win32

#endif
