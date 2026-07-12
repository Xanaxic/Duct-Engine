#include "engine/ui/imgui_backend/imgui_font_assets.h"

#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::imgui_backend {

namespace {

[[nodiscard]] auto ResolveFontAsset(io::VFS& vfs, std::string_view virtualPath)
    -> Result<std::filesystem::path> {
    auto resolved = vfs.Resolve(virtualPath);
    if (resolved.IsErr()) {
        return Result<std::filesystem::path>::Err(
            resolved.GetError(), "Duct Graphite font asset: " + std::string(resolved.GetMessage()));
    }
    return Result<std::filesystem::path>::Ok(resolved.Unwrap());
}

} // namespace

auto BuildDuctGraphiteFontAssets(io::VFS& vfs, float dpiScale)
    -> Result<std::vector<UiFontAssetDesc>> {
    if (dpiScale <= 0.0F) {
        return Result<std::vector<UiFontAssetDesc>>::Err(
            ErrorCode::InvalidData, "Duct Graphite font dpiScale must be positive");
    }

    auto interRegular = ResolveFontAsset(vfs, "/engine/ui/fonts/Inter-Regular.ttf");
    if (interRegular.IsErr()) {
        return Result<std::vector<UiFontAssetDesc>>::Err(interRegular.GetError(),
                                                            std::string(interRegular.GetMessage()));
    }
    auto interMedium = ResolveFontAsset(vfs, "/engine/ui/fonts/Inter-Medium.ttf");
    if (interMedium.IsErr()) {
        return Result<std::vector<UiFontAssetDesc>>::Err(interMedium.GetError(),
                                                            std::string(interMedium.GetMessage()));
    }
    auto interSemiBold = ResolveFontAsset(vfs, "/engine/ui/fonts/Inter-SemiBold.ttf");
    if (interSemiBold.IsErr()) {
        return Result<std::vector<UiFontAssetDesc>>::Err(
            interSemiBold.GetError(), std::string(interSemiBold.GetMessage()));
    }
    auto jetBrainsMono = ResolveFontAsset(vfs, "/engine/ui/fonts/JetBrainsMono-Regular.ttf");
    if (jetBrainsMono.IsErr()) {
        return Result<std::vector<UiFontAssetDesc>>::Err(
            jetBrainsMono.GetError(), std::string(jetBrainsMono.GetMessage()));
    }

    std::vector<UiFontAssetDesc> fonts;
    fonts.reserve(8);
    fonts.push_back(UiFontAssetDesc{
        .family = "Inter",
        .style = "SemiBold",
        .path = interSemiBold.Unwrap(),
        .sizePx = 28.0F * dpiScale,
    });
    fonts.push_back(UiFontAssetDesc{
        .family = "Inter",
        .style = "SemiBold",
        .path = interSemiBold.Unwrap(),
        .sizePx = 22.0F * dpiScale,
    });
    fonts.push_back(UiFontAssetDesc{
        .family = "Inter",
        .style = "Medium",
        .path = interMedium.Unwrap(),
        .sizePx = 15.0F * dpiScale,
    });
    fonts.push_back(UiFontAssetDesc{
        .family = "Inter",
        .style = "Regular",
        .path = interRegular.Unwrap(),
        .sizePx = 14.0F * dpiScale,
    });
    fonts.push_back(UiFontAssetDesc{
        .family = "Inter",
        .style = "Regular",
        .path = interRegular.Unwrap(),
        .sizePx = 12.0F * dpiScale,
    });
    // Product surfaces may use these larger typography steps directly. Keep them as
    // independently baked fonts: scaling a smaller static-atlas glyph makes the whole UI soft.
    fonts.push_back(UiFontAssetDesc{
        .family = "Inter",
        .style = "Medium",
        .path = interMedium.Unwrap(),
        .sizePx = 24.0F * dpiScale,
    });
    fonts.push_back(UiFontAssetDesc{
        .family = "Inter",
        .style = "Regular",
        .path = interRegular.Unwrap(),
        .sizePx = 19.0F * dpiScale,
    });
    fonts.push_back(UiFontAssetDesc{
        .family = "JetBrains Mono",
        .style = "Regular",
        .path = jetBrainsMono.Unwrap(),
        .sizePx = 13.0F * dpiScale,
    });
    return Result<std::vector<UiFontAssetDesc>>::Ok(std::move(fonts));
}

} // namespace duct::imgui_backend
