#include "engine/ui/imgui_backend/imgui_font_registry.h"

#include "engine/core/error/error_code.h"

#include <imgui.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <limits>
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
                               const FontAssetDesc& desc) noexcept -> bool {
    return entry.family == desc.family && entry.style == desc.style &&
           SizesMatch(entry.sizePx, desc.sizePx);
}

[[nodiscard]] auto SameFontKey(const FontAssetDesc& lhs, const FontAssetDesc& rhs) noexcept
    -> bool {
    return lhs.family == rhs.family && lhs.style == rhs.style && SizesMatch(lhs.sizePx, rhs.sizePx);
}

[[nodiscard]] auto ValidateFontFile(const std::filesystem::path& path) -> Result<void> {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return Result<void>::Err(ErrorCode::FileNotFound,
                                 "ImGuiFontRegistry: font file does not exist: " + path.string(),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (ec) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGuiFontRegistry: failed to query font file: " + path.string() +
                                     ": " + ec.message(),
                                 duct::ErrorSubsystem::Editor);
    }
    if (!std::filesystem::is_regular_file(path, ec)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGuiFontRegistry: font path is not a regular file: " +
                                     path.string(),
                                 duct::ErrorSubsystem::Editor);
    }
    if (ec) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGuiFontRegistry: failed to inspect font file: " +
                                     path.string() + ": " + ec.message(),
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto ImGuiFontRegistry::AddFontAssets(ImGuiContext* ctx, std::span<const FontAssetDesc> fonts)
    -> Result<void> {
    if (ctx == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "ImGuiFontRegistry: null ImGui context",
                                 duct::ErrorSubsystem::Editor);
    }

    for (std::size_t i = 0; i < fonts.size(); ++i) {
        const auto& desc = fonts[i];
        if (desc.family.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ImGuiFontRegistry: font family is empty",
                                     duct::ErrorSubsystem::Editor);
        }
        if (desc.style.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ImGuiFontRegistry: font style is empty",
                                     duct::ErrorSubsystem::Editor);
        }
        if (!std::isfinite(desc.sizePx) || desc.sizePx <= 0.0F ||
            !std::isfinite(desc.rasterizerDensity) || desc.rasterizerDensity <= 0.0F ||
            desc.rasterizerDensity > 8.0F) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ImGuiFontRegistry: font size and rasterizer density must be "
                                     "finite and positive",
                                     duct::ErrorSubsystem::Editor);
        }
        switch (desc.glyphCoverage) {
        case FontGlyphCoverage::DefaultLatin:
        case FontGlyphCoverage::SimplifiedChineseCommon:
            break;
        default:
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ImGuiFontRegistry: invalid glyph coverage",
                                     duct::ErrorSubsystem::Editor);
        }
        auto fileResult = ValidateFontFile(desc.path);
        if (fileResult.IsErr()) {
            return fileResult;
        }
        for (const auto& entry : entries_) {
            if (SameFontKey(entry, desc)) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "ImGuiFontRegistry: duplicate font registration: " +
                                             desc.family + "/" + desc.style,
                                         duct::ErrorSubsystem::Editor);
            }
        }
        for (std::size_t j = i + 1; j < fonts.size(); ++j) {
            if (SameFontKey(desc, fonts[j])) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "ImGuiFontRegistry: duplicate font registration: " +
                                             desc.family + "/" + desc.style,
                                         duct::ErrorSubsystem::Editor);
            }
        }
    }

    ImGui::SetCurrentContext(ctx);
    ImGuiIO& io = ImGui::GetIO();
    if (io.Fonts == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "ImGuiFontRegistry: missing font atlas",
                                 duct::ErrorSubsystem::Editor);
    }

    std::vector<ui_theme::FontHandle> handles;
    handles.reserve(fonts.size());
    for (std::size_t i = 0; i < fonts.size(); ++i) {
        auto handle = AcquireSlot();
        if (handle.IsErr()) {
            for (const auto allocated : handles) {
                ReleaseSlot(allocated);
            }
            return Result<void>::Err(std::move(handle).TakeError());
        }
        handles.push_back(handle.Unwrap());
    }

    std::vector<ImGuiFontRegistryEntry> newEntries;
    newEntries.reserve(fonts.size());
    for (std::size_t i = 0; i < fonts.size(); ++i) {
        const auto& desc = fonts[i];
        const std::string path = desc.path.string();
        ImFontConfig config{};
        const std::string fontKey = ui_theme::FontHandleKey(handles[i]);
        const int nameLength =
            std::snprintf(config.Name, sizeof(config.Name), "%s", fontKey.c_str());
        if (nameLength < 0 || static_cast<std::size_t>(nameLength) >= sizeof(config.Name)) {
            for (const auto allocated : handles) {
                ReleaseSlot(allocated);
            }
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ImGuiFontRegistry: logical font key does not fit native config",
                duct::ErrorSubsystem::Editor);
        }
        // FreeType hinting remains enabled. A small coverage lift keeps Inter's 12-17 px
        // strokes crisp on dark editor surfaces without changing metrics or layout.
        config.RasterizerMultiply = 1.10F;
        config.RasterizerDensity = desc.rasterizerDensity;
        switch (desc.glyphCoverage) {
        case FontGlyphCoverage::DefaultLatin: {
            static constexpr ImWchar kLatinAndPunctuation[]{0x0020, 0x00FF, 0x2010, 0x2027, 0};
            config.GlyphRanges = kLatinAndPunctuation;
            break;
        }
        case FontGlyphCoverage::SimplifiedChineseCommon:
            config.GlyphRanges = io.Fonts->GetGlyphRangesChineseSimplifiedCommon();
            break;
        }
        ImFont* font = io.Fonts->AddFontFromFileTTF(path.c_str(), desc.sizePx, &config);
        if (font == nullptr) {
            for (const auto allocated : handles) {
                ReleaseSlot(allocated);
            }
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ImGuiFontRegistry: AddFontFromFileTTF failed for " + path,
                                     duct::ErrorSubsystem::Editor);
        }
        newEntries.push_back(ImGuiFontRegistryEntry{
            .family = desc.family,
            .style = desc.style,
            .sizePx = desc.sizePx,
            .handle = handles[i],
            .font = font,
        });
    }

    entries_.insert(entries_.end(), newEntries.begin(), newEntries.end());
    return Result<void>::Ok();
}

auto ImGuiFontRegistry::ResolveFont(const ui_theme::FontSpec& spec)
    -> Result<ui_theme::FontBinding> {
    for (std::size_t entryIndex = 0; entryIndex < entries_.size(); ++entryIndex) {
        const auto& entry = entries_[entryIndex];
        if (entry.family == spec.family && entry.style == spec.style &&
            SizesMatch(entry.sizePx, spec.sizePx)) {
            if (entry.font == nullptr) {
                return Result<ui_theme::FontBinding>::Err(
                    ErrorCode::InvalidData, "ImGuiFontRegistry: matched font has null font",
                    duct::ErrorSubsystem::Editor);
            }
            return Result<ui_theme::FontBinding>::Ok(ui_theme::FontBinding{
                .handle = entry.handle,
                .sizePx = spec.sizePx,
            });
        }
    }
    return Result<ui_theme::FontBinding>::Err(ErrorCode::InvalidData,
                                              "ImGuiFontRegistry: unknown font " + spec.family +
                                                  "/" + spec.style + " size " +
                                                  std::to_string(spec.sizePx),
                                              duct::ErrorSubsystem::Editor);
}

void ImGuiFontRegistry::Clear() noexcept {
    for (const auto& entry : entries_) {
        ReleaseSlot(entry.handle);
    }
    entries_.clear();
}

auto ImGuiFontRegistry::AcquireSlot() -> Result<ui_theme::FontHandle> {
    for (std::size_t index = 0; index < slots_.size(); ++index) {
        auto& slot = slots_[index];
        if (!slot.occupied && slot.generation != std::numeric_limits<std::uint32_t>::max()) {
            slot.occupied = true;
            return Result<ui_theme::FontHandle>::Ok(ui_theme::FontHandle{
                .slot = static_cast<std::uint32_t>(index + 1),
                .generation = slot.generation,
            });
        }
    }
    if (slots_.size() >= std::numeric_limits<std::uint32_t>::max()) {
        return Result<ui_theme::FontHandle>::Err(
            ErrorCode::InvalidData, "ImGuiFontRegistry: logical font slot space exhausted",
            duct::ErrorSubsystem::Editor);
    }
    slots_.push_back(SlotState{});
    const auto slot = static_cast<std::uint32_t>(slots_.size());
    slots_.back().occupied = true;
    return Result<ui_theme::FontHandle>::Ok(ui_theme::FontHandle{
        .slot = slot,
        .generation = slots_.back().generation,
    });
}

void ImGuiFontRegistry::ReleaseSlot(ui_theme::FontHandle handle) noexcept {
    if (!handle.IsValid() || handle.slot > slots_.size()) {
        return;
    }
    auto& slot = slots_[handle.slot - 1];
    if (!slot.occupied || slot.generation != handle.generation) {
        return;
    }
    slot.occupied = false;
    if (slot.generation < std::numeric_limits<std::uint32_t>::max()) {
        ++slot.generation;
    }
}

} // namespace duct::imgui_backend
