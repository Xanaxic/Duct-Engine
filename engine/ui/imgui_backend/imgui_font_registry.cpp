#include "engine/ui/imgui_backend/imgui_font_registry.h"

#include "engine/core/error/error_code.h"

#include <imgui.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace duct::imgui_backend {

namespace {

constexpr float kFontSizeEpsilon = 0.01F;

[[nodiscard]] auto SizesMatch(float lhs, float rhs) noexcept -> bool {
    return std::fabs(lhs - rhs) <= kFontSizeEpsilon;
}

[[nodiscard]] auto SameFontKey(const ImGuiFontRegistryEntry& entry,
                               const UiFontAssetDesc& desc) noexcept -> bool {
    return entry.family == desc.family && entry.style == desc.style &&
           SizesMatch(entry.sizePx, desc.sizePx);
}

[[nodiscard]] auto SameFontKey(const UiFontAssetDesc& lhs, const UiFontAssetDesc& rhs) noexcept
    -> bool {
    return lhs.family == rhs.family && lhs.style == rhs.style && SizesMatch(lhs.sizePx, rhs.sizePx);
}

[[nodiscard]] auto ValidateFontFile(const std::filesystem::path& path) -> Result<void> {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return Result<void>::Err(ErrorCode::FileNotFound,
                                 "ImGuiFontRegistry: font file does not exist: " + path.string());
    }
    if (ec) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGuiFontRegistry: failed to query font file: " + path.string() +
                                     ": " + ec.message());
    }
    if (!std::filesystem::is_regular_file(path, ec)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGuiFontRegistry: font path is not a regular file: " +
                                     path.string());
    }
    if (ec) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGuiFontRegistry: failed to inspect font file: " +
                                     path.string() + ": " + ec.message());
    }
    return Result<void>::Ok();
}

} // namespace

auto ImGuiFontRegistry::AddFontAssets(ImGuiContext* ctx, std::span<const UiFontAssetDesc> fonts)
    -> Result<void> {
    if (ctx == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "ImGuiFontRegistry: null ImGui context");
    }

    for (std::size_t i = 0; i < fonts.size(); ++i) {
        const auto& desc = fonts[i];
        if (desc.family.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ImGuiFontRegistry: font family is empty");
        }
        if (desc.style.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ImGuiFontRegistry: font style is empty");
        }
        if (desc.sizePx <= 0.0F) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ImGuiFontRegistry: font size must be positive");
        }
        auto fileResult = ValidateFontFile(desc.path);
        if (fileResult.IsErr()) {
            return fileResult;
        }
        for (const auto& entry : entries_) {
            if (SameFontKey(entry, desc)) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "ImGuiFontRegistry: duplicate font registration: " +
                                             desc.family + "/" + desc.style);
            }
        }
        for (std::size_t j = i + 1; j < fonts.size(); ++j) {
            if (SameFontKey(desc, fonts[j])) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "ImGuiFontRegistry: duplicate font registration: " +
                                             desc.family + "/" + desc.style);
            }
        }
    }

    ImGui::SetCurrentContext(ctx);
    ImGuiIO& io = ImGui::GetIO();
    if (io.Fonts == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "ImGuiFontRegistry: missing font atlas");
    }

    std::vector<ImGuiFontRegistryEntry> newEntries;
    newEntries.reserve(fonts.size());
    for (const auto& desc : fonts) {
        const std::string path = desc.path.string();
        ImFontConfig config{};
        // FreeType hinting remains enabled. A small coverage lift keeps Inter's 12-17 px
        // strokes crisp on dark editor surfaces without changing metrics or layout.
        config.RasterizerMultiply = 1.10F;
        ImFont* font = io.Fonts->AddFontFromFileTTF(path.c_str(), desc.sizePx, &config);
        if (font == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ImGuiFontRegistry: AddFontFromFileTTF failed for " + path);
        }
        newEntries.push_back(ImGuiFontRegistryEntry{
            .family = desc.family,
            .style = desc.style,
            .sizePx = desc.sizePx,
            .font = font,
        });
    }

    entries_.insert(entries_.end(), newEntries.begin(), newEntries.end());
    return Result<void>::Ok();
}

auto ImGuiFontRegistry::ResolveFont(const ui_theme::UiFontSpec& spec)
    -> Result<ui_theme::UiFontBinding> {
    for (std::size_t entryIndex = 0; entryIndex < entries_.size(); ++entryIndex) {
        const auto& entry = entries_[entryIndex];
        if (entry.family == spec.family && entry.style == spec.style &&
            SizesMatch(entry.sizePx, spec.sizePx)) {
            if (entry.font == nullptr) {
                return Result<ui_theme::UiFontBinding>::Err(
                    ErrorCode::InvalidData, "ImGuiFontRegistry: matched font has null font");
            }
            if (ImGui::GetCurrentContext() == nullptr || ImGui::GetIO().Fonts == nullptr) {
                return Result<ui_theme::UiFontBinding>::Err(
                    ErrorCode::InvalidData, "ImGuiFontRegistry: font atlas is unavailable");
            }
            ImGuiIO& io = ImGui::GetIO();
            std::size_t atlasIndex = 0;
            while (atlasIndex < static_cast<std::size_t>(io.Fonts->Fonts.Size) &&
                   io.Fonts->Fonts[static_cast<int>(atlasIndex)] != entry.font) {
                ++atlasIndex;
            }
            if (atlasIndex >= static_cast<std::size_t>(io.Fonts->Fonts.Size)) {
                return Result<ui_theme::UiFontBinding>::Err(
                    ErrorCode::InvalidData, "ImGuiFontRegistry: matched font is not in the atlas");
            }
            return Result<ui_theme::UiFontBinding>::Ok(ui_theme::UiFontBinding{
                .handle = ui_theme::UiFontHandle{.value = atlasIndex + 1},
                .sizePx = spec.sizePx,
            });
        }
    }
    return Result<ui_theme::UiFontBinding>::Err(
        ErrorCode::InvalidData, "ImGuiFontRegistry: unknown font " + spec.family + "/" +
                                    spec.style + " size " + std::to_string(spec.sizePx));
}

void ImGuiFontRegistry::Clear() noexcept {
    entries_.clear();
}

} // namespace duct::imgui_backend
