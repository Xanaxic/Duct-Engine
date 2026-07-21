#include "startup_window_fixture_win32.h"

#include "startup_window_test_support.h"

#if defined(DUCT_PLATFORM_WINDOWS)

#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <climits>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace duct::startup_presentation::test {
namespace {

using Microsoft::WRL::ComPtr;

class ScopedComApartment final {
  public:
    ScopedComApartment() noexcept : result_(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}

    ~ScopedComApartment() {
        if (SUCCEEDED(result_)) {
            CoUninitialize();
        }
    }

    ScopedComApartment(const ScopedComApartment&) = delete;
    auto operator=(const ScopedComApartment&) -> ScopedComApartment& = delete;

    [[nodiscard]] auto Result() const noexcept -> HRESULT { return result_; }

  private:
    HRESULT result_ = E_FAIL;
};

[[nodiscard]] auto HResultFailure(std::string operation, HRESULT result) -> std::string {
    return std::move(operation) + " failed with HRESULT " +
           std::to_string(static_cast<std::int64_t>(result));
}

[[nodiscard]] auto RepoRoot() -> std::filesystem::path {
    return std::filesystem::path{__FILE__}.parent_path().parent_path().parent_path().parent_path();
}

[[nodiscard]] auto EncodeFixtureImage(IWICImagingFactory& factory,
                                      const std::filesystem::path& path,
                                      const GUID& containerFormat, UINT width, UINT height)
    -> std::optional<std::string> {
    std::error_code removeError;
    (void)std::filesystem::remove(path, removeError);
    if (removeError) {
        return "Unable to replace startup image fixture: " + removeError.message();
    }

    ComPtr<IWICStream> stream;
    HRESULT result = factory.CreateStream(&stream);
    if (FAILED(result)) {
        return HResultFailure("IWICImagingFactory::CreateStream", result);
    }
    result = stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE);
    if (FAILED(result)) {
        return HResultFailure("IWICStream::InitializeFromFilename", result);
    }

    ComPtr<IWICBitmapEncoder> encoder;
    result = factory.CreateEncoder(containerFormat, nullptr, &encoder);
    if (FAILED(result)) {
        return HResultFailure("IWICImagingFactory::CreateEncoder", result);
    }
    result = encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache);
    if (FAILED(result)) {
        return HResultFailure("IWICBitmapEncoder::Initialize", result);
    }

    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> properties;
    result = encoder->CreateNewFrame(&frame, &properties);
    if (FAILED(result)) {
        return HResultFailure("IWICBitmapEncoder::CreateNewFrame", result);
    }
    result = frame->Initialize(properties.Get());
    if (FAILED(result)) {
        return HResultFailure("IWICBitmapFrameEncode::Initialize", result);
    }
    result = frame->SetSize(width, height);
    if (FAILED(result)) {
        return HResultFailure("IWICBitmapFrameEncode::SetSize", result);
    }
    result = frame->SetResolution(96.0, 96.0);
    if (FAILED(result)) {
        return HResultFailure("IWICBitmapFrameEncode::SetResolution", result);
    }

    WICPixelFormatGUID pixelFormat = GUID_WICPixelFormat24bppBGR;
    result = frame->SetPixelFormat(&pixelFormat);
    if (FAILED(result)) {
        return HResultFailure("IWICBitmapFrameEncode::SetPixelFormat", result);
    }
    if (!IsEqualGUID(pixelFormat, GUID_WICPixelFormat24bppBGR)) {
        return "WIC fixture encoder did not accept 24bpp BGR";
    }

    const std::uint64_t stride64 = static_cast<std::uint64_t>(width) * 3U;
    const std::uint64_t byteCount64 = stride64 * height;
    if (stride64 > UINT_MAX || byteCount64 > UINT_MAX) {
        return "Startup image fixture exceeds WIC encoder limits";
    }
    const UINT stride = static_cast<UINT>(stride64);
    const UINT byteCount = static_cast<UINT>(byteCount64);
    // Pixel content is irrelevant to these compositor contract tests. A constant, compressible
    // payload keeps per-process high-density fixture generation bounded and deterministic.
    std::vector<BYTE> pixels(byteCount, static_cast<BYTE>(24U));
    result = frame->WritePixels(height, stride, byteCount, pixels.data());
    if (FAILED(result)) {
        return HResultFailure("IWICBitmapFrameEncode::WritePixels", result);
    }
    result = frame->Commit();
    if (FAILED(result)) {
        return HResultFailure("IWICBitmapFrameEncode::Commit", result);
    }
    result = encoder->Commit();
    if (FAILED(result)) {
        return HResultFailure("IWICBitmapEncoder::Commit", result);
    }
    return std::nullopt;
}

[[nodiscard]] auto PrepareFixtureAssets() -> std::optional<std::string> {
    std::error_code directoryError;
    std::filesystem::create_directories(FixturePath("placeholder").parent_path(), directoryError);
    if (directoryError) {
        return "Unable to create startup presentation fixture directory: " +
               directoryError.message();
    }

    const std::filesystem::path fontRoot = RepoRoot() / "resources" / "engine" / "ui" / "fonts";
    const std::filesystem::path monoSource = fontRoot / "JetBrainsMono-Regular.ttf";
    const std::filesystem::path subjectSource = fontRoot / "Inter-Regular.ttf";
    for (const auto& [source, destination] : {
             std::pair{monoSource, FixturePath("JetBrainsMono-Regular.ttf")},
             std::pair{subjectSource, FixturePath("Inter-Regular.ttf")},
         }) {
        std::error_code copyError;
        std::filesystem::copy_file(source, destination,
                                   std::filesystem::copy_options::overwrite_existing, copyError);
        if (copyError) {
            return "Unable to copy startup font fixture: " + copyError.message();
        }
    }

    ScopedComApartment apartment;
    if (FAILED(apartment.Result()) && apartment.Result() != RPC_E_CHANGED_MODE) {
        return HResultFailure("CoInitializeEx(test fixture)", apartment.Result());
    }

    ComPtr<IWICImagingFactory> factory;
    HRESULT result = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&factory));
    if (FAILED(result)) {
        return HResultFailure("CoCreateInstance(WIC test fixture)", result);
    }

    if (auto failure = EncodeFixtureImage(*factory.Get(), FixturePath("background_1x.png"),
                                          GUID_ContainerFormatPng, 800, 450);
        failure.has_value()) {
        return failure;
    }
    if (auto failure = EncodeFixtureImage(*factory.Get(), FixturePath("background_2x.png"),
                                          GUID_ContainerFormatPng, 1600, 900);
        failure.has_value()) {
        return failure;
    }
    if (auto failure = EncodeFixtureImage(*factory.Get(), FixturePath("background_4x.png"),
                                          GUID_ContainerFormatPng, 3200, 1800);
        failure.has_value()) {
        return failure;
    }
    if (auto failure = EncodeFixtureImage(*factory.Get(), FixturePath("background_1x.jpg"),
                                          GUID_ContainerFormatJpeg, 800, 450);
        failure.has_value()) {
        return failure;
    }
    if (auto failure = EncodeFixtureImage(*factory.Get(), FixturePath("background_1x.bmp"),
                                          GUID_ContainerFormatBmp, 800, 450);
        failure.has_value()) {
        return failure;
    }
    if (auto failure = EncodeFixtureImage(*factory.Get(), FixturePath("background_wrong_size.png"),
                                          GUID_ContainerFormatPng, 799, 450);
        failure.has_value()) {
        return failure;
    }

    std::ofstream corrupt(FixturePath("corrupt.bin"), std::ios::binary | std::ios::trunc);
    if (!corrupt) {
        return "Unable to create corrupt startup fixture";
    }
    constexpr char kCorruptBytes[] = "not a valid image or font";
    corrupt.write(kCorruptBytes, sizeof(kCorruptBytes));
    if (!corrupt) {
        return "Unable to write corrupt startup fixture";
    }
    return std::nullopt;
}

} // namespace

void StartupWindowWin32Fixture::SetUpTestSuite() {
    const auto failure = PrepareFixtureAssets();
    ASSERT_FALSE(failure.has_value()) << *failure;
}

void StartupWindowWin32Fixture::TearDownTestSuite() {
    std::error_code cleanupError;
    std::filesystem::remove_all(FixturePath("placeholder").parent_path(), cleanupError);
    EXPECT_FALSE(cleanupError) << cleanupError.message();
}

} // namespace duct::startup_presentation::test

#endif
