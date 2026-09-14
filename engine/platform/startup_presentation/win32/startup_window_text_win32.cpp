#include "engine/platform/startup_presentation/win32/startup_window_text_win32.h"

#include "engine/core/error/error_code.h"
#include "engine/platform/startup_presentation/win32/startup_window_win32_internal.h"

#if defined(DUCT_PLATFORM_WINDOWS)

#include <d2d1.h>
#include <dwrite_3.h>
#include <wrl/client.h>

#include <climits>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <string>
#include <string_view>
#include <utility>

namespace duct::startup_presentation::detail::win32 {
namespace {

using Microsoft::WRL::ComPtr;

struct PrivateFont final {
    ComPtr<IDWriteFontCollection1> collection;
    std::wstring familyName;
};

struct TextStyle final {
    ComPtr<IDWriteTextFormat> format;
    ComPtr<IDWriteInlineObject> trimmingSign;
};

[[nodiscard]] auto ToD2DRect(const DipRect& rect) noexcept -> D2D1_RECT_F {
    return D2D1::RectF(rect.x, rect.y, rect.x + rect.width, rect.y + rect.height);
}

[[nodiscard]] auto Utf8ToWide(std::string_view value, std::string_view field)
    -> Result<std::wstring> {
    if (value.empty()) {
        return Result<std::wstring>::Ok({});
    }
    if (value.size() > static_cast<std::size_t>(INT_MAX)) {
        return Result<std::wstring>::Err(Error(
            ErrorCode::InvalidData, std::string(field) + " exceeds Win32 UTF-8 conversion limits",
            ErrorSubsystem::Platform));
    }

    const int sourceLength = static_cast<int>(value.size());
    const int required =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), sourceLength, nullptr, 0);
    if (required == 0) {
        return Result<std::wstring>::Err(MakeWin32Error(
            std::string("MultiByteToWideChar(size, ") + std::string(field) + ')', GetLastError()));
    }

    std::wstring converted(static_cast<std::size_t>(required), L'\0');
    const int written = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                                            sourceLength, converted.data(), required);
    if (written != required) {
        const DWORD nativeCode = written == 0 ? GetLastError() : ERROR_INVALID_DATA;
        return Result<std::wstring>::Err(MakeWin32Error(
            std::string("MultiByteToWideChar(write, ") + std::string(field) + ')', nativeCode));
    }
    return Result<std::wstring>::Ok(std::move(converted));
}

[[nodiscard]] auto LocalizedFamilyName(IDWriteFontCollection1& collection) -> Result<std::wstring> {
    if (collection.GetFontFamilyCount() == 0) {
        return Result<std::wstring>::Err(Error(ErrorCode::InvalidData,
                                               "DirectWrite private font collection is empty",
                                               ErrorSubsystem::Platform));
    }

    ComPtr<IDWriteFontFamily1> family;
    HRESULT result = collection.GetFontFamily(0, &family);
    if (FAILED(result)) {
        return Result<std::wstring>::Err(
            MakeHResultError("IDWriteFontCollection1::GetFontFamily", result));
    }

    ComPtr<IDWriteLocalizedStrings> names;
    result = family->GetFamilyNames(&names);
    if (FAILED(result)) {
        return Result<std::wstring>::Err(
            MakeHResultError("IDWriteFontFamily::GetFamilyNames", result));
    }
    if (names->GetCount() == 0) {
        return Result<std::wstring>::Err(Error(ErrorCode::InvalidData,
                                               "DirectWrite font has no family name",
                                               ErrorSubsystem::Platform));
    }

    UINT32 nameIndex = 0;
    BOOL localeExists = FALSE;
    result = names->FindLocaleName(L"en-us", &nameIndex, &localeExists);
    if (FAILED(result)) {
        return Result<std::wstring>::Err(
            MakeHResultError("IDWriteLocalizedStrings::FindLocaleName", result));
    }
    if (localeExists == FALSE) {
        nameIndex = 0;
    }

    UINT32 length = 0;
    result = names->GetStringLength(nameIndex, &length);
    if (FAILED(result)) {
        return Result<std::wstring>::Err(
            MakeHResultError("IDWriteLocalizedStrings::GetStringLength", result));
    }
    if (length == std::numeric_limits<UINT32>::max()) {
        return Result<std::wstring>::Err(Error(ErrorCode::InvalidData,
                                               "DirectWrite font family name is too large",
                                               ErrorSubsystem::Platform));
    }

    std::wstring name(static_cast<std::size_t>(length) + 1U, L'\0');
    result = names->GetString(nameIndex, name.data(), length + 1U);
    if (FAILED(result)) {
        return Result<std::wstring>::Err(
            MakeHResultError("IDWriteLocalizedStrings::GetString", result));
    }
    name.resize(length);
    return Result<std::wstring>::Ok(std::move(name));
}

[[nodiscard]] auto CreatePrivateFont(IDWriteFactory3& factory, const std::filesystem::path& path)
    -> Result<PrivateFont> {
    ComPtr<IDWriteFontFile> fontFile;
    HRESULT result = factory.CreateFontFileReference(path.c_str(), nullptr, &fontFile);
    if (FAILED(result)) {
        return Result<PrivateFont>::Err(
            MakeHResultError("IDWriteFactory::CreateFontFileReference", result));
    }

    BOOL supported = FALSE;
    DWRITE_FONT_FILE_TYPE fileType = DWRITE_FONT_FILE_TYPE_UNKNOWN;
    DWRITE_FONT_FACE_TYPE faceType = DWRITE_FONT_FACE_TYPE_UNKNOWN;
    UINT32 faceCount = 0;
    result = fontFile->Analyze(&supported, &fileType, &faceType, &faceCount);
    if (FAILED(result)) {
        return Result<PrivateFont>::Err(MakeHResultError("IDWriteFontFile::Analyze", result));
    }
    if (supported == FALSE || faceCount == 0) {
        return Result<PrivateFont>::Err(
            Error(ErrorCode::InvalidData,
                  "Startup font is not a supported DirectWrite font: " + path.string(),
                  ErrorSubsystem::Platform));
    }

    ComPtr<IDWriteFontFaceReference> faceReference;
    result = factory.CreateFontFaceReference(fontFile.Get(), 0, DWRITE_FONT_SIMULATIONS_NONE,
                                             &faceReference);
    if (FAILED(result)) {
        return Result<PrivateFont>::Err(
            MakeHResultError("IDWriteFactory3::CreateFontFaceReference", result));
    }

    ComPtr<IDWriteFontSetBuilder> builder;
    result = factory.CreateFontSetBuilder(&builder);
    if (FAILED(result)) {
        return Result<PrivateFont>::Err(
            MakeHResultError("IDWriteFactory3::CreateFontSetBuilder", result));
    }
    result = builder->AddFontFaceReference(faceReference.Get());
    if (FAILED(result)) {
        return Result<PrivateFont>::Err(
            MakeHResultError("IDWriteFontSetBuilder::AddFontFaceReference", result));
    }

    ComPtr<IDWriteFontSet> fontSet;
    result = builder->CreateFontSet(&fontSet);
    if (FAILED(result)) {
        return Result<PrivateFont>::Err(
            MakeHResultError("IDWriteFontSetBuilder::CreateFontSet", result));
    }

    ComPtr<IDWriteFontCollection1> collection;
    result = factory.CreateFontCollectionFromFontSet(fontSet.Get(), &collection);
    if (FAILED(result)) {
        return Result<PrivateFont>::Err(
            MakeHResultError("IDWriteFactory3::CreateFontCollectionFromFontSet", result));
    }

    return LocalizedFamilyName(*collection.Get()).Map([&](auto familyName) {
        return PrivateFont{
            .collection = std::move(collection),
            .familyName = std::move(familyName),
        };
    });
}

[[nodiscard]] auto CreateTextStyle(IDWriteFactory3& factory, const PrivateFont& font,
                                   const DipTypography& typography) -> Result<TextStyle> {
    ComPtr<IDWriteTextFormat> format;
    HRESULT result = factory.CreateTextFormat(font.familyName.c_str(), font.collection.Get(),
                                              DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                              DWRITE_FONT_STRETCH_NORMAL, typography.fontSize,
                                              L"en-us", &format);
    if (FAILED(result)) {
        return Result<TextStyle>::Err(MakeHResultError("IDWriteFactory::CreateTextFormat", result));
    }

    result = format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    if (FAILED(result)) {
        return Result<TextStyle>::Err(
            MakeHResultError("IDWriteTextFormat::SetWordWrapping", result));
    }
    result = format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    if (FAILED(result)) {
        return Result<TextStyle>::Err(
            MakeHResultError("IDWriteTextFormat::SetParagraphAlignment", result));
    }
    const DWRITE_TEXT_ALIGNMENT alignment = typography.alignment == TextAlignment::Trailing
                                                ? DWRITE_TEXT_ALIGNMENT_TRAILING
                                                : DWRITE_TEXT_ALIGNMENT_LEADING;
    result = format->SetTextAlignment(alignment);
    if (FAILED(result)) {
        return Result<TextStyle>::Err(
            MakeHResultError("IDWriteTextFormat::SetTextAlignment", result));
    }

    ComPtr<IDWriteInlineObject> trimmingSign;
    result = factory.CreateEllipsisTrimmingSign(format.Get(), &trimmingSign);
    if (FAILED(result)) {
        return Result<TextStyle>::Err(
            MakeHResultError("IDWriteFactory::CreateEllipsisTrimmingSign", result));
    }
    constexpr DWRITE_TRIMMING kTrimming{
        .granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER,
        .delimiter = 0,
        .delimiterCount = 0,
    };
    result = format->SetTrimming(&kTrimming, trimmingSign.Get());
    if (FAILED(result)) {
        return Result<TextStyle>::Err(MakeHResultError("IDWriteTextFormat::SetTrimming", result));
    }
    return Result<TextStyle>::Ok(
        TextStyle{.format = std::move(format), .trimmingSign = std::move(trimmingSign)});
}

} // namespace

struct StartupTextRenderer::Impl final {
    [[nodiscard]] auto Initialize(const SplashStyle& style) -> Result<void> {
        HRESULT result =
            DWriteCreateFactory(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory3),
                                reinterpret_cast<IUnknown**>(factory.ReleaseAndGetAddressOf()));
        if (FAILED(result)) {
            return Result<void>::Err(MakeHResultError("DWriteCreateFactory(isolated)", result));
        }

        auto monoResult = CreatePrivateFont(*factory.Get(), style.monoFont);
        if (monoResult.IsErr()) {
            return Result<void>::Err(std::move(monoResult).TakeError());
        }
        monoFont = std::move(monoResult).Unwrap();
        auto subjectResult = CreatePrivateFont(*factory.Get(), style.subjectFont);
        if (subjectResult.IsErr()) {
            return Result<void>::Err(std::move(subjectResult).TakeError());
        }
        subjectFont = std::move(subjectResult).Unwrap();

        auto createStyle = [this](const PrivateFont& font, const DipTypography& typography,
                                  TextStyle& destination) -> Result<void> {
            auto created = CreateTextStyle(*factory.Get(), font, typography);
            if (created.IsErr()) {
                return Result<void>::Err(std::move(created).TakeError());
            }
            destination = std::move(created).Unwrap();
            return Result<void>::Ok();
        };
        if (auto created = createStyle(monoFont, style.brandTypography, brandStyle);
            created.IsErr()) {
            return created;
        }
        if (auto created = createStyle(monoFont, style.actionTypography, actionStyle);
            created.IsErr()) {
            return created;
        }
        if (auto created = createStyle(subjectFont, style.subjectTypography, subjectStyle);
            created.IsErr()) {
            return created;
        }
        if (auto created = createStyle(monoFont, style.statusTypography, statusStyle);
            created.IsErr()) {
            return created;
        }
        return createStyle(monoFont, style.versionTypography, versionStyle);
    }

    static void DrawText(ID2D1RenderTarget& renderTarget, const std::wstring& text,
                         const DipRect& rect, const TextStyle& style, ID2D1Brush& brush) noexcept {
        if (text.empty()) {
            return;
        }
        renderTarget.DrawTextW(text.data(), static_cast<UINT32>(text.size()), style.format.Get(),
                               ToD2DRect(rect), &brush, D2D1_DRAW_TEXT_OPTIONS_CLIP,
                               DWRITE_MEASURING_MODE_NATURAL);
    }

    ComPtr<IDWriteFactory3> factory;
    PrivateFont monoFont;
    PrivateFont subjectFont;
    TextStyle brandStyle;
    TextStyle actionStyle;
    TextStyle subjectStyle;
    TextStyle statusStyle;
    TextStyle versionStyle;
};

auto StartupTextRenderer::Create(const SplashStyle& style)
    -> Result<std::unique_ptr<StartupTextRenderer>> {
    try {
        auto impl = std::make_unique<Impl>();
        auto initialize = impl->Initialize(style);
        if (initialize.IsErr()) {
            return Result<std::unique_ptr<StartupTextRenderer>>::Err(
                std::move(initialize).TakeError());
        }
        return Result<std::unique_ptr<StartupTextRenderer>>::Ok(
            std::unique_ptr<StartupTextRenderer>(new StartupTextRenderer(std::move(impl))));
    } catch (const std::bad_alloc&) {
        return Result<std::unique_ptr<StartupTextRenderer>>::Err(
            ErrorCode::OutOfMemory, "Unable to allocate startup DirectWrite resources",
            ErrorSubsystem::Platform);
    }
}

StartupTextRenderer::StartupTextRenderer(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl)) {}

StartupTextRenderer::~StartupTextRenderer() = default;

auto StartupTextRenderer::Prepare(const SplashSnapshot& snapshot,
                                  std::uint8_t statusEllipsisCount) const
    -> Result<PreparedStartupText> {
    try {
        auto brand = Utf8ToWide(snapshot.brand, "brand");
        if (brand.IsErr()) {
            return Result<PreparedStartupText>::Err(std::move(brand).TakeError());
        }
        auto action = Utf8ToWide(snapshot.action, "action");
        if (action.IsErr()) {
            return Result<PreparedStartupText>::Err(std::move(action).TakeError());
        }
        auto subject = Utf8ToWide(snapshot.subject, "subject");
        if (subject.IsErr()) {
            return Result<PreparedStartupText>::Err(std::move(subject).TakeError());
        }
        auto status = Utf8ToWide(snapshot.status, "status");
        if (status.IsErr()) {
            return Result<PreparedStartupText>::Err(std::move(status).TakeError());
        }
        std::wstring animatedStatus = std::move(status).Unwrap();
        if (!animatedStatus.empty()) {
            animatedStatus.append(statusEllipsisCount, L'.');
        }
        auto version = Utf8ToWide(snapshot.version, "version");
        if (version.IsErr()) {
            return Result<PreparedStartupText>::Err(std::move(version).TakeError());
        }
        return Result<PreparedStartupText>::Ok(PreparedStartupText{
            .brand = std::move(brand).Unwrap(),
            .action = std::move(action).Unwrap(),
            .subject = std::move(subject).Unwrap(),
            .status = std::move(animatedStatus),
            .version = std::move(version).Unwrap(),
        });
    } catch (const std::bad_alloc&) {
        return Result<PreparedStartupText>::Err(
            ErrorCode::OutOfMemory, "Unable to allocate startup compositor text resources",
            ErrorSubsystem::Platform);
    }
}

void StartupTextRenderer::Draw(ID2D1RenderTarget& renderTarget, const PreparedStartupText& text,
                               const SplashLayout& layout, ID2D1Brush& primaryBrush,
                               ID2D1Brush& secondaryBrush) const noexcept {
    Impl::DrawText(renderTarget, text.brand, layout.brand, impl_->brandStyle, primaryBrush);
    Impl::DrawText(renderTarget, text.action, layout.action, impl_->actionStyle, secondaryBrush);
    Impl::DrawText(renderTarget, text.subject, layout.subject, impl_->subjectStyle, primaryBrush);
    Impl::DrawText(renderTarget, text.status, layout.status, impl_->statusStyle, secondaryBrush);
    Impl::DrawText(renderTarget, text.version, layout.version, impl_->versionStyle, secondaryBrush);
}

} // namespace duct::startup_presentation::detail::win32

#endif
