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
        return duct::PropagateError(std::move(resolved).TakeError(), "Duct Graphite font asset");
    }
    return Result<std::filesystem::path>::Ok(resolved.Unwrap());
}

} // namespace

auto BuildDuctGraphiteFontAssets(io::VFS& vfs, float dpiScale)
    -> Result<std::vector<UiFontAssetDesc>> {
    if (dpiScale <= 0.0F) {
        return Result<std::vector<UiFontAssetDesc>>::Err(
            ErrorCode::InvalidData, "Duct Graphite font dpiScale must be positive",
            duct::ErrorSubsystem::Editor);
    }

    auto interRegular = ResolveFontAsset(vfs, "/engine/ui/fonts/Inter-Regular.ttf");
    if (interRegular.IsErr()) {
        return Result<std::vector<UiFontAssetDesc>>::Err(std::move(interRegular).TakeError());
    }
    auto interMedium = ResolveFontAsset(vfs, "/engine/ui/fonts/Inter-Medium.ttf");
    if (interMedium.IsErr()) {
        return Result<std::vector<UiFontAssetDesc>>::Err(std::move(interMedium).TakeError());
    }
    auto interSemiBold = ResolveFontAsset(vfs, "/engine/ui/fonts/Inter-SemiBold.ttf");
    if (interSemiBold.IsErr()) {
        return Result<std::vector<UiFontAssetDesc>>::Err(std::move(interSemiBold).TakeError());
    }
    auto jetBrainsMono = ResolveFontAsset(vfs, "/engine/ui/fonts/JetBrainsMono-Regular.ttf");
    if (jetBrainsMono.IsErr()) {
        return Result<std::vector<UiFontAssetDesc>>::Err(std::move(jetBrainsMono).TakeError());
    }

    std::vector<UiFontAssetDesc> fonts;
    fonts.reserve(12);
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
        .sizePx = 13.0F * dpiScale,
    });
    fonts.push_back(UiFontAssetDesc{
        .family = "Inter",
        .style = "Regular",
        .path = interRegular.Unwrap(),
        .sizePx = 12.0F * dpiScale,
    });
    // Dense editor chrome needs body/annotation steps below the 12px launcher minimum.
    // These must exist as baked entries: the renderer does not advertise
    // ImGuiBackendFlags_RendererHasTextures, so the atlas is uploaded once and an
    // unbaked size would rasterise glyphs that never reach the GPU.
    fonts.push_back(UiFontAssetDesc{
        .family = "Inter",
        .style = "Regular",
        .path = interRegular.Unwrap(),
        .sizePx = 11.0F * dpiScale,
    });
    fonts.push_back(UiFontAssetDesc{
        .family = "Inter",
        .style = "Regular",
        .path = interRegular.Unwrap(),
        .sizePx = 10.0F * dpiScale,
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
    // Dense Context Deck foldout headings need a real semibold atlas entry.
    // Scaling a different static-atlas weight would not produce the intended hierarchy.
    fonts.push_back(UiFontAssetDesc{
        .family = "Inter",
        .style = "SemiBold",
        .path = interSemiBold.Unwrap(),
        .sizePx = 12.0F * dpiScale,
    });
    return Result<std::vector<UiFontAssetDesc>>::Ok(std::move(fonts));
}

} // namespace duct::imgui_backend
