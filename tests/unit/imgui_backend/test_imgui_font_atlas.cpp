// Unit tests for ImGuiFontAtlas (spec §E1 "Font atlas upload") and
// ImGuiContextOwner (spec §E1 "ImGui context").

#include "engine/ui/imgui_backend/imgui_context.h"
#include "engine/ui/imgui_backend/imgui_font_assets.h"
#include "engine/ui/imgui_backend/imgui_font_atlas.h"
#include "engine/ui/imgui_backend/imgui_font_registry.h"
#include "engine/ui/imgui_backend/imgui_icon_atlas.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include "engine/core/io/vfs.h"

#include "tests/shared/rendering/mock_rhi_device.h"

#include <imgui.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <span>
#include <string_view>

#ifndef DUCT_REPO_ROOT
#error "DUCT_REPO_ROOT must identify the source checkout used by this repo-run test"
#endif

namespace {

using duct::imgui_backend::FontAssetDesc;
using duct::imgui_backend::FontGlyphCoverage;
using duct::imgui_backend::ImGuiContextOwner;
using duct::imgui_backend::ImGuiFontAtlas;
using duct::imgui_backend::ImGuiFontRegistry;
using duct::imgui_backend::ImGuiIconAtlas;
using duct::tests::rendering::MockDevice;

auto RepoRoot() -> std::filesystem::path {
    return std::filesystem::path{DUCT_REPO_ROOT};
}

auto RepoFontPath(std::string_view fileName) -> std::filesystem::path {
    return RepoRoot() / "resources/engine/ui/fonts" / fileName;
}

TEST(ImGuiContextOwner, CreateConfiguresDockingAndDisablesViewports) {
    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());
    ASSERT_TRUE(owner.IsCreated());

    ImGui::SetCurrentContext(owner.Get());
    const ImGuiIO& io = ImGui::GetIO();
    EXPECT_TRUE((io.ConfigFlags & ImGuiConfigFlags_DockingEnable) != 0);
    EXPECT_FALSE((io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) != 0);
    // We rely on the legacy single-atlas path: RendererHasTextures must be OFF.
    EXPECT_FALSE((io.BackendFlags & ImGuiBackendFlags_RendererHasTextures) != 0);

    owner.Destroy();
    EXPECT_FALSE(owner.IsCreated());
}

TEST(ImGuiContextOwner, DoubleCreateFails) {
    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());
    EXPECT_TRUE(owner.Create().IsErr());
    owner.Destroy();
}

TEST(ImGuiFontAtlas, BuildUploadsRgbaTextureAndSampler) {
    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());
    ImGui::SetCurrentContext(owner.Get());
    ImGui::GetIO().Fonts->AddFontDefault();

    MockDevice device;
    ImGuiFontAtlas atlas;
    auto result = atlas.Build(device, owner.Get());
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();

    EXPECT_GT(atlas.GetWidth(), 0u);
    EXPECT_GT(atlas.GetHeight(), 0u);
    EXPECT_TRUE(atlas.GetTexture().IsValid());
    EXPECT_TRUE(atlas.GetSampler().IsValid());

    // The copy landed: texture storage size == width*height*4.
    const auto& storage = device.GetTextureStorage(atlas.GetTexture());
    const std::size_t expected =
        static_cast<std::size_t>(atlas.GetWidth()) * atlas.GetHeight() * 4U;
    EXPECT_EQ(storage.size(), expected);

    atlas.Shutdown();
    owner.Destroy();
}

TEST(ImGuiFontAtlas, BuildReportsWriteFailure) {
    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());
    ImGui::SetCurrentContext(owner.Get());
    ImGui::GetIO().Fonts->AddFontDefault();

    MockDevice device;
    device.SetFailNextWriteBuffer(true); // staging upload fails

    ImGuiFontAtlas atlas;
    EXPECT_TRUE(atlas.Build(device, owner.Get()).IsErr()); // no silent fallback
    owner.Destroy();
}

TEST(ImGuiFontRegistry, MissingFontFileReturnsErr) {
    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());

    ImGuiFontRegistry registry;
    const FontAssetDesc font{
        .family = "Inter",
        .style = "Regular",
        .path = RepoFontPath("missing.ttf"),
        .sizePx = 14.0F,
    };

    auto result = registry.AddFontAssets(owner.Get(), std::span<const FontAssetDesc>{&font, 1});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::FileNotFound);
    owner.Destroy();
}

TEST(ImGuiFontRegistry, ExplicitSimplifiedChineseCoverageBakesImeProbeGlyphs) {
    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());

    ImGuiFontRegistry registry;
    const FontAssetDesc font{
        .family = "Duct IME Probe",
        .style = "Regular",
        .path = RepoFontPath("DuctImeProbe-Regular.otf"),
        .sizePx = 14.0F,
        .glyphCoverage = FontGlyphCoverage::SimplifiedChineseCommon,
    };
    ASSERT_TRUE(
        registry.AddFontAssets(owner.Get(), std::span<const FontAssetDesc>{&font, 1}).IsOk());

    ImGui::SetCurrentContext(owner.Get());
    ImGuiIO& io = ImGui::GetIO();
    ASSERT_EQ(io.Fonts->Fonts.Size, 1);
    ASSERT_EQ(io.Fonts->Fonts[0]->Sources.Size, 1);
    EXPECT_EQ(io.Fonts->Fonts[0]->Sources[0]->GlyphRanges,
              io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
    ASSERT_TRUE(io.Fonts->Build());
    ImFontBaked* baked = io.Fonts->Fonts[0]->GetFontBaked(font.sizePx);
    ASSERT_NE(baked, nullptr);

    constexpr ImWchar kChineseCharacter = 0x4E2D;
    EXPECT_NE(baked->FindGlyphNoFallback(kChineseCharacter), nullptr);

    owner.Destroy();
}

TEST(ImGuiFontRegistry, DefaultLatinBakesProfilerPunctuationInEveryInterStyle) {
    for (const auto style : {"Regular", "Medium", "SemiBold"}) {
        SCOPED_TRACE(style);
        ImGuiContextOwner owner;
        ASSERT_TRUE(owner.Create().IsOk());
        ImGuiFontRegistry registry;
        const FontAssetDesc font{.family = "Inter",
                                 .style = style,
                                 .path = RepoFontPath(std::string("Inter-") + style + ".ttf"),
                                 .sizePx = 11};
        ASSERT_TRUE(registry.AddFontAssets(owner.Get(), std::span{&font, 1}).IsOk());
        ImGui::SetCurrentContext(owner.Get());
        auto& io = ImGui::GetIO();
        ASSERT_TRUE(io.Fonts->Build());
        auto* baked = io.Fonts->Fonts[0]->GetFontBaked(font.sizePx);
        ASSERT_NE(baked, nullptr);
        for (const ImWchar character : {0x00B7, 0x00D7, 0x2013, 0x2014, 0x2026})
            EXPECT_NE(baked->FindGlyphNoFallback(character), nullptr) << character;
        owner.Destroy();
    }
}

TEST(ImGuiFontRegistry, DuplicateFamilyStyleSizeReturnsErr) {
    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());

    ImGuiFontRegistry registry;
    const FontAssetDesc fonts[]{
        FontAssetDesc{
            .family = "Inter",
            .style = "Regular",
            .path = RepoFontPath("Inter-Regular.ttf"),
            .sizePx = 14.0F,
        },
        FontAssetDesc{
            .family = "Inter",
            .style = "Regular",
            .path = RepoFontPath("Inter-Regular.ttf"),
            .sizePx = 14.0F,
        },
    };

    auto result = registry.AddFontAssets(owner.Get(), fonts);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    owner.Destroy();
}

TEST(ImGuiFontRegistry, ResolveUnknownFamilyStyleOrSizeReturnsErr) {
    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());

    ImGuiFontRegistry registry;
    const FontAssetDesc font{
        .family = "Inter",
        .style = "Regular",
        .path = RepoFontPath("Inter-Regular.ttf"),
        .sizePx = 14.0F,
    };
    ASSERT_TRUE(
        registry.AddFontAssets(owner.Get(), std::span<const FontAssetDesc>{&font, 1}).IsOk());

    EXPECT_TRUE(registry
                    .ResolveFont(duct::ui_theme::FontSpec{
                        .family = "Missing",
                        .style = "Regular",
                        .sizePx = 14.0F,
                    })
                    .IsErr());
    EXPECT_TRUE(registry
                    .ResolveFont(duct::ui_theme::FontSpec{
                        .family = "Inter",
                        .style = "Missing",
                        .sizePx = 14.0F,
                    })
                    .IsErr());
    EXPECT_TRUE(registry
                    .ResolveFont(duct::ui_theme::FontSpec{
                        .family = "Inter",
                        .style = "Regular",
                        .sizePx = 15.0F,
                    })
                    .IsErr());
    owner.Destroy();
}

TEST(ImGuiFontRegistry, ClearReusesLogicalSlotWithNewGeneration) {
    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());

    ImGuiFontRegistry registry;
    const FontAssetDesc font{
        .family = "Inter",
        .style = "Regular",
        .path = RepoFontPath("Inter-Regular.ttf"),
        .sizePx = 14.0F,
    };
    ASSERT_TRUE(
        registry.AddFontAssets(owner.Get(), std::span<const FontAssetDesc>{&font, 1}).IsOk());
    auto first = registry.ResolveFont(duct::ui_theme::FontSpec{
        .family = "Inter",
        .style = "Regular",
        .sizePx = 14.0F,
    });
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();

    registry.Clear();

    ASSERT_TRUE(
        registry.AddFontAssets(owner.Get(), std::span<const FontAssetDesc>{&font, 1}).IsOk());
    auto second = registry.ResolveFont(duct::ui_theme::FontSpec{
        .family = "Inter",
        .style = "Regular",
        .sizePx = 14.0F,
    });
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();

    EXPECT_EQ(second.Unwrap().handle.slot, first.Unwrap().handle.slot);
    EXPECT_EQ(second.Unwrap().handle.generation, first.Unwrap().handle.generation + 1U);
    owner.Destroy();
}

TEST(ImGuiFontRegistry, RebuiltFramebufferDensityKeepsLogicalTextMeasurable) {
    duct::io::VFS vfs;
    ASSERT_TRUE(vfs.Mount({"/engine", RepoRoot() / "resources/engine", 0}).IsOk());

    ImGuiFontRegistry registry;
    for (const float framebufferDensity : {1.5F, 1.0F}) {
        ImGuiContextOwner owner;
        ASSERT_TRUE(owner.Create().IsOk());
        auto fonts = duct::imgui_backend::BuildGraphiteFontAssets(vfs, 1.0F, framebufferDensity);
        ASSERT_TRUE(fonts.IsOk()) << fonts.GetError().Message();
        ASSERT_TRUE(registry.AddFontAssets(owner.Get(), fonts.Unwrap()).IsOk());

        ImGui::SetCurrentContext(owner.Get());
        unsigned char* pixels = nullptr;
        int width = 0;
        int height = 0;
        ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        ASSERT_NE(pixels, nullptr);

        auto binding = registry.ResolveFont(duct::ui_theme::FontSpec{
            .family = "Inter",
            .style = "Regular",
            .sizePx = 11.0F,
        });
        ASSERT_TRUE(binding.IsOk()) << binding.GetError().Message();
        const std::string key = duct::ui_theme::FontHandleKey(binding.Unwrap().handle);
        ImFont* nativeFont = nullptr;
        for (ImFont* font : ImGui::GetIO().Fonts->Fonts) {
            if (font != nullptr && key == font->GetDebugName()) {
                nativeFont = font;
                break;
            }
        }
        ASSERT_NE(nativeFont, nullptr);
        const ImVec2 measured =
            nativeFont->CalcTextSizeA(binding.Unwrap().sizePx, FLT_MAX, 0.0F, "Settings");
        EXPECT_GT(measured.x, 0.0F);
        EXPECT_GT(measured.y, 0.0F);

        registry.Clear();
        owner.Destroy();
    }
}

TEST(BuildDuctGraphiteFontAssets, SeparatesLogicalSizeFromFramebufferDensity) {
    duct::io::VFS vfs;
    ASSERT_TRUE(vfs.Mount({"/engine", RepoRoot() / "resources/engine", 0}).IsOk());

    auto fonts = duct::imgui_backend::BuildGraphiteFontAssets(vfs, 1.25F, 1.5F);

    ASSERT_TRUE(fonts.IsOk()) << fonts.GetError().Message();
    ASSERT_EQ(fonts.Unwrap().size(), 11u);
    EXPECT_EQ(fonts.Unwrap()[0].family, "Inter");
    EXPECT_EQ(fonts.Unwrap()[0].style, "SemiBold");
    EXPECT_FLOAT_EQ(fonts.Unwrap()[0].sizePx, 35.0F);
    EXPECT_FLOAT_EQ(fonts.Unwrap()[0].rasterizerDensity, 1.5F);
    EXPECT_EQ(fonts.Unwrap()[4].family, "JetBrains Mono");
    EXPECT_EQ(fonts.Unwrap()[4].style, "Regular");
    EXPECT_FLOAT_EQ(fonts.Unwrap()[4].sizePx, 16.25F);
    EXPECT_EQ(fonts.Unwrap()[5].family, "Inter");
    EXPECT_EQ(fonts.Unwrap()[5].style, "Medium");
    EXPECT_FLOAT_EQ(fonts.Unwrap()[5].sizePx, 20.0F);
    EXPECT_EQ(fonts.Unwrap()[8].family, "Inter");
    EXPECT_EQ(fonts.Unwrap()[8].style, "SemiBold");
    EXPECT_FLOAT_EQ(fonts.Unwrap()[8].sizePx, 15.0F);
    EXPECT_EQ(fonts.Unwrap()[10].family, "Inter");
    EXPECT_EQ(fonts.Unwrap()[10].style, "Regular");
    EXPECT_FLOAT_EQ(fonts.Unwrap()[10].sizePx, 12.5F);
}

TEST(BuildDuctGraphiteFontAssets, InvalidDpiReturnsErr) {
    duct::io::VFS vfs;
    ASSERT_TRUE(vfs.Mount({"/engine", RepoRoot() / "resources/engine", 0}).IsOk());

    auto fonts = duct::imgui_backend::BuildGraphiteFontAssets(vfs, 0.0F, 1.0F);

    ASSERT_TRUE(fonts.IsErr());
    EXPECT_EQ(fonts.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ImGuiIconAtlas, LoadUploadsPngTextureAndSampler) {
    MockDevice device;
    ImGuiIconAtlas atlas;

    auto result =
        atlas.Load(device, RepoRoot() / "resources/engine/ui/icons/duct_editor_icons.png");

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    // The atlas height tracks how the packer lays out the icon set, so it moves
    // whenever roles are added or removed. Assert the invariant (RGBA8 storage
    // matches the decoded extent) rather than a literal that goes stale.
    EXPECT_EQ(atlas.GetWidth(), 512u);
    EXPECT_GT(atlas.GetHeight(), 0u);
    EXPECT_TRUE(atlas.GetTexture().IsValid());
    EXPECT_TRUE(atlas.GetSampler().IsValid());

    const auto& storage = device.GetTextureStorage(atlas.GetTexture());
    EXPECT_EQ(storage.size(), atlas.GetWidth() * atlas.GetHeight() * 4u);

    atlas.Shutdown();
}

TEST(ImGuiIconAtlas, MissingFileReturnsErr) {
    MockDevice device;
    ImGuiIconAtlas atlas;

    auto result = atlas.Load(device, "resources/engine/ui/icons/missing.png");

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::FileNotFound);
}

} // namespace
