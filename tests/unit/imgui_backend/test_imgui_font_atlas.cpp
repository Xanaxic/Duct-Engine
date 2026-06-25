// Unit tests for ImGuiFontAtlas (spec §E1 "Font atlas upload") and
// ImGuiContextOwner (spec §E1 "ImGui context").

#include "engine/ui/imgui_backend/imgui_context.h"
#include "engine/ui/imgui_backend/imgui_font_atlas.h"
#include "engine/ui/imgui_backend/imgui_icon_atlas.h"

#include "tests/shared/rendering/mock_rhi_device.h"

#include <imgui.h>

#include <gtest/gtest.h>

#include <filesystem>

namespace {

using duct::imgui_backend::ImGuiContextOwner;
using duct::imgui_backend::ImGuiFontAtlas;
using duct::imgui_backend::ImGuiIconAtlas;
using duct::tests::rendering::MockDevice;

auto RepoRoot() -> std::filesystem::path {
    return std::filesystem::path{__FILE__}.parent_path().parent_path().parent_path().parent_path();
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
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();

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

TEST(ImGuiIconAtlas, LoadUploadsPngTextureAndSampler) {
    MockDevice device;
    ImGuiIconAtlas atlas;

    auto result =
        atlas.Load(device, RepoRoot() / "resources/engine/ui/icons/duct_editor_icons.png");

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(atlas.GetWidth(), 512u);
    EXPECT_EQ(atlas.GetHeight(), 384u);
    EXPECT_TRUE(atlas.GetTexture().IsValid());
    EXPECT_TRUE(atlas.GetSampler().IsValid());

    const auto& storage = device.GetTextureStorage(atlas.GetTexture());
    EXPECT_EQ(storage.size(), 512u * 384u * 4u);

    atlas.Shutdown();
}

TEST(ImGuiIconAtlas, MissingFileReturnsErr) {
    MockDevice device;
    ImGuiIconAtlas atlas;

    auto result = atlas.Load(device, "resources/engine/ui/icons/missing.png");

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::FileNotFound);
}

} // namespace
