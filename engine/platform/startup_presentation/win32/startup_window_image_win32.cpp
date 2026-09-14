#include "engine/platform/startup_presentation/win32/startup_window_image_win32.h"

#include "engine/core/error/error_code.h"
#include "engine/platform/startup_presentation/win32/startup_window_win32_internal.h"

#if defined(DUCT_PLATFORM_WINDOWS)

#include <wincodec.h>
#include <wrl/client.h>

#include <new>
#include <string>
#include <utility>

namespace duct::startup_presentation::detail::win32 {
namespace {

using Microsoft::WRL::ComPtr;

} // namespace

struct StartupBackgroundImage::Impl final {
    [[nodiscard]] auto Decode(const ImageVariant& selectedVariant) -> Result<void> {
        HRESULT result = CoCreateInstance(CLSID_WICImagingFactory2, nullptr, CLSCTX_INPROC_SERVER,
                                          IID_PPV_ARGS(&factory));
        if (FAILED(result)) {
            return Result<void>::Err(MakeHResultError("CoCreateInstance(WIC factory)", result));
        }

        ComPtr<IWICBitmapDecoder> decoder;
        result = factory->CreateDecoderFromFilename(selectedVariant.physicalPath.c_str(), nullptr,
                                                    GENERIC_READ, WICDecodeMetadataCacheOnLoad,
                                                    &decoder);
        if (FAILED(result)) {
            return Result<void>::Err(
                MakeHResultError("IWICImagingFactory::CreateDecoderFromFilename", result));
        }

        GUID containerFormat{};
        result = decoder->GetContainerFormat(&containerFormat);
        if (FAILED(result)) {
            return Result<void>::Err(
                MakeHResultError("IWICBitmapDecoder::GetContainerFormat", result));
        }
        if (!IsEqualGUID(containerFormat, GUID_ContainerFormatPng) &&
            !IsEqualGUID(containerFormat, GUID_ContainerFormatJpeg)) {
            return Result<void>::Err(Error(ErrorCode::InvalidData,
                                           "Startup background must be a WIC PNG or JPEG container",
                                           ErrorSubsystem::Platform));
        }

        UINT frameCount = 0;
        result = decoder->GetFrameCount(&frameCount);
        if (FAILED(result)) {
            return Result<void>::Err(MakeHResultError("IWICBitmapDecoder::GetFrameCount", result));
        }
        if (frameCount == 0) {
            return Result<void>::Err(Error(ErrorCode::InvalidData,
                                           "Startup background contains no image frame",
                                           ErrorSubsystem::Platform));
        }

        ComPtr<IWICBitmapFrameDecode> frame;
        result = decoder->GetFrame(0, &frame);
        if (FAILED(result)) {
            return Result<void>::Err(MakeHResultError("IWICBitmapDecoder::GetFrame", result));
        }

        UINT width = 0;
        UINT height = 0;
        result = frame->GetSize(&width, &height);
        if (FAILED(result)) {
            return Result<void>::Err(MakeHResultError("IWICBitmapFrameDecode::GetSize", result));
        }
        if (width != selectedVariant.expectedPixels.width ||
            height != selectedVariant.expectedPixels.height) {
            return Result<void>::Err(Error(
                ErrorCode::InvalidData,
                "Decoded startup background dimensions do not match selected density metadata",
                ErrorSubsystem::Platform));
        }

        ComPtr<IWICFormatConverter> converter;
        result = factory->CreateFormatConverter(&converter);
        if (FAILED(result)) {
            return Result<void>::Err(
                MakeHResultError("IWICImagingFactory::CreateFormatConverter", result));
        }
        result = converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
                                       WICBitmapDitherTypeNone, nullptr, 0.0,
                                       WICBitmapPaletteTypeCustom);
        if (FAILED(result)) {
            return Result<void>::Err(MakeHResultError("IWICFormatConverter::Initialize", result));
        }
        result = factory->CreateBitmapFromSource(converter.Get(), WICBitmapCacheOnLoad, &bitmap);
        if (FAILED(result)) {
            return Result<void>::Err(
                MakeHResultError("IWICImagingFactory::CreateBitmapFromSource", result));
        }
        return Result<void>::Ok();
    }

    ComPtr<IWICImagingFactory2> factory;
    ComPtr<IWICBitmap> bitmap;
};

auto StartupBackgroundImage::Decode(const ImageVariant& selectedVariant)
    -> Result<std::unique_ptr<StartupBackgroundImage>> {
    try {
        auto impl = std::make_unique<Impl>();
        auto decode = impl->Decode(selectedVariant);
        if (decode.IsErr()) {
            return Result<std::unique_ptr<StartupBackgroundImage>>::Err(
                std::move(decode).TakeError());
        }
        return Result<std::unique_ptr<StartupBackgroundImage>>::Ok(
            std::unique_ptr<StartupBackgroundImage>(new StartupBackgroundImage(std::move(impl))));
    } catch (const std::bad_alloc&) {
        return Result<std::unique_ptr<StartupBackgroundImage>>::Err(
            ErrorCode::OutOfMemory, "Unable to allocate startup background decode resources",
            ErrorSubsystem::Platform);
    }
}

StartupBackgroundImage::StartupBackgroundImage(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl)) {}

StartupBackgroundImage::~StartupBackgroundImage() = default;

auto StartupBackgroundImage::Bitmap() const noexcept -> IWICBitmap* {
    return impl_->bitmap.Get();
}

} // namespace duct::startup_presentation::detail::win32

#endif
