#include "engine/ui/imgui_backend/imgui_font_assets.h"

#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <cmath>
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

auto BuildDuctGraphiteFontAssets(io::VFS& vfs, float userScale, float framebufferScale)
    -> Result<std::vector<UiFontAssetDesc>> {
    if (!std::isfinite(userScale) || userScale <= 0.0F || userScale > 8.0F ||
        !std::isfinite(framebufferScale) || framebufferScale <= 0.0F || framebufferScale > 8.0F ||
        userScale * framebufferScale > 8.0F) {
        return Result<std::vector<UiFontAssetDesc>>::Err(
            ErrorCode::InvalidData,
            "Duct Graphite font user, framebuffer, and composite scales must be in (0,8]",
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

    const auto source = ui_theme::MakeEditorGraphiteSource();
    std::vector<UiFontAssetDesc> fonts;
    fonts.reserve(source.fonts.size());
    for (const auto& spec : source.fonts) {
        const std::filesystem::path* path = nullptr;
        if (spec.family == "Inter" && spec.style == "Regular") {
            path = &interRegular.Unwrap();
        } else if (spec.family == "Inter" && spec.style == "Medium") {
            path = &interMedium.Unwrap();
        } else if (spec.family == "Inter" && spec.style == "SemiBold") {
            path = &interSemiBold.Unwrap();
        } else if (spec.family == "JetBrains Mono" && spec.style == "Regular") {
            path = &jetBrainsMono.Unwrap();
        } else {
            return Result<std::vector<UiFontAssetDesc>>::Err(
                ErrorCode::InvalidData,
                "Duct Graphite theme references an unmapped font asset " + spec.family + "/" +
                    spec.style,
                duct::ErrorSubsystem::Editor);
        }

        const float logicalSize = spec.sizePx * userScale;
        const auto duplicate =
            std::find_if(fonts.begin(), fonts.end(), [&](const UiFontAssetDesc& existing) {
                return existing.family == spec.family && existing.style == spec.style &&
                       std::abs(existing.sizePx - logicalSize) <= 0.01F;
            });
        if (duplicate != fonts.end()) {
            continue;
        }
        fonts.push_back(UiFontAssetDesc{
            .family = spec.family,
            .style = spec.style,
            .path = *path,
            .sizePx = logicalSize,
            .rasterizerDensity = framebufferScale,
        });
    }
    return Result<std::vector<UiFontAssetDesc>>::Ok(std::move(fonts));
}

} // namespace duct::imgui_backend
