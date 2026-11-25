#include "engine/ui/dgui/dgui_color.h"
#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_surfaces/editor_asset_browser_surface.h"
#include "engine/ui/ui_theme/ui_theme.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {

constexpr std::array kFolders{
    duct::editor::asset_browser::FolderModel{
        .stableId = "content",
        .label = "Content",
        .expandable = true,
        .expanded = true,
    },
    duct::editor::asset_browser::FolderModel{
        .stableId = "meshes",
        .label = "Meshes",
        .parentIndex = 0,
        .depth = 1,
    },
};

constexpr std::array kAssets{
    duct::editor::asset_browser::AssetModel{
        .stableId = "mesh.pipe",
        .parentFolderId = "content",
        .label = "SM_Pipe",
        .type = "Static Mesh",
        .extension = ".mesh",
        .size = "1 MB",
        .modified = "Today",
        .icon = duct::ui_theme::EditorIconRole::EditorMesh,
        .preview = duct::editor::asset_browser::PreviewKind::Mesh,
    },
};

struct AssetBrowserFixture : duct::tests::ui_draw::Context {
    duct::editor::asset_browser::Fonts fonts;
    auto Initialize(float userScale = 1.0F) -> duct::Result<void> {
        DUCT_TRY(duct::tests::ui_draw::Context::Initialize({.themeUserScale = userScale}));
        const auto* current = theme.Current();
        fonts = {
            .body = current->fonts[static_cast<std::size_t>(duct::ui_theme::FontRole::Body)],
            .annotation =
                current->fonts[static_cast<std::size_t>(duct::ui_theme::FontRole::Annotation)],
        };
        return duct::Result<void>::Ok();
    }
};

[[nodiscard]] auto DrawAssetBrowser(
    duct::dgui::Runtime& runtime, AssetBrowserFixture& fixture,
    duct::dgui::Rect rect = {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 1000.0F, .y = 400.0F}},
    float uiScale = 1.0F, const duct::editor::asset_browser::UiState& uiState = {},
    const duct::editor::asset_browser::Capabilities& capabilities = {},
    const duct::editor::asset_browser::Model* modelOverride = nullptr,
    std::optional<duct::dgui::DragDropPayload>* delivery = nullptr)
    -> duct::Result<duct::editor::asset_browser::DrawResult> {
    duct::dgui::test::ImGuiWindowScope window{"asset-browser", 1024.0F, 420.0F};
    auto ui = fixture.ui;
    auto scaleEnvironment = duct::ui_runtime::MakeScaleEnvironment(1.0F, uiScale);
    if (scaleEnvironment.IsErr()) {
        return duct::Result<duct::editor::asset_browser::DrawResult>::Err(
            std::move(scaleEnvironment).TakeError());
    }
    ui.scale = scaleEnvironment.Unwrap();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor::asset_browser::DrawResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor::asset_browser::DrawResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto input = duct::dgui::QueryInputState(frame.Context());
    if (input.IsErr()) {
        return duct::Result<duct::editor::asset_browser::DrawResult>::Err(
            std::move(input).TakeError());
    }
    duct::editor::asset_browser::Model model{
        .folders = kFolders,
        .assets = kAssets,
        .currentFolderId = "content",
        .selectedAssetId = "mesh.pipe",
    };
    if (modelOverride != nullptr) {
        model = *modelOverride;
    }
    auto result = duct::editor::asset_browser::Draw(canvas, frame.Context(),
                                                    {.rect = rect,
                                                     .model = std::move(model),
                                                     .uiState = uiState,
                                                     .fonts = fixture.fonts,
                                                     .style = {.canvas = 0xFF141414U,
                                                               .browser = 0xFF181818U,
                                                               .toolbar = 0xFF202020U,
                                                               .raised = 0xFF222222U,
                                                               .raisedHover = 0xFF2A2A2AU,
                                                               .control = 0xFF101010U,
                                                               .thumbnail = 0xFF080808U,
                                                               .popup = 0xFF242424U,
                                                               .border = 0xFF303030U,
                                                               .borderStrong = 0xFF484848U,
                                                               .divider = 0xFF282828U,
                                                               .text = 0xFFFFFFFFU,
                                                               .textSecondary = 0xFFB0B0B0U,
                                                               .textMuted = 0xFF707070U,
                                                               .accent = 0xFF0080FFU,
                                                               .accentHigh = 0xFF2090FFU,
                                                               .surfaceSelected = 0xFF3F3833U,
                                                               .folder = 0xFF49A4C9U,
                                                               .meshStrip = 0xFFC08050U,
                                                               .prefabStrip = 0xFFA0A050U,
                                                               .materialStrip = 0xFF704BA0U,
                                                               .textureStrip = 0xFF904050U,
                                                               .sceneStrip = 0xFF5080A0U},
                                                     .capabilities = capabilities,
                                                     .input = input.Unwrap()});
    if (delivery) {
        auto accepted =
            canvas.AcceptDragDrop({"scene.asset.drop"}, {{750.0F, 200.0F}, {950.0F, 350.0F}},
                                  duct::editor::kAssetDragPayloadType);
        if (accepted.IsErr())
            return duct::Result<duct::editor::asset_browser::DrawResult>::Err(
                std::move(accepted).TakeError());
        *delivery = std::move(accepted).Unwrap();
    }
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor::asset_browser::DrawResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

[[nodiscard]] auto FindOpenPopup() noexcept -> const ImGuiWindow* {
    if (GImGui == nullptr) {
        return nullptr;
    }
    for (const ImGuiWindow* window : GImGui->Windows) {
        if ((window->Flags & ImGuiWindowFlags_Popup) != 0) {
            return window;
        }
    }
    return nullptr;
}

void AbsorbAssetBrowserUiIntents(const duct::editor::asset_browser::DrawResult& result,
                                 duct::editor::asset_browser::UiState& uiState) {
    for (const auto& intent : result.intents) {
        if (const auto* menu =
                std::get_if<duct::editor::asset_browser::SetContextMenuIntent>(&intent)) {
            uiState.contextMenu = menu->session;
        }
    }
}

[[nodiscard]] auto AddMenuPopupOpen() noexcept -> bool {
    return GImGui != nullptr && GImGui->OpenPopupStack.Size > 0;
}

[[nodiscard]] auto OpenAddCommandMenu(duct::dgui::Runtime& runtime, AssetBrowserFixture& fixture)
    -> bool {
    if (DrawAssetBrowser(runtime, fixture).IsErr()) {
        return false;
    }
    duct::dgui::test::QueueMousePosition(44.0F, 25.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    if (!DrawAssetBrowser(runtime, fixture).IsOk()) {
        return false;
    }
    duct::dgui::test::QueueMousePosition(44.0F, 25.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    return DrawAssetBrowser(runtime, fixture).IsOk();
}

} // namespace

namespace duct::editor::test {

TEST(EditorAssetBrowserSurfaceContract, StoresOwningTypedIntents) {
    asset_browser::DrawResult result{
        .intents =
            {
                asset_browser::NavigateFolderIntent{.stableId = "meshes"},
                asset_browser::SetSearchIntent{.search = "pipe"},
                asset_browser::SelectAssetIntent{.stableId = "mesh.pipe"},
                asset_browser::SetSortIntent{.sort = asset_browser::Sort::Type},
            },
    };

    ASSERT_EQ(result.intents.size(), 4U);
    const auto* folder = std::get_if<asset_browser::NavigateFolderIntent>(&result.intents.front());
    ASSERT_NE(folder, nullptr);
    EXPECT_EQ(folder->stableId, "meshes");
    EXPECT_TRUE(std::holds_alternative<asset_browser::SetSearchIntent>(result.intents[1]));
    EXPECT_TRUE(std::holds_alternative<asset_browser::SelectAssetIntent>(result.intents[2]));
    EXPECT_TRUE(std::holds_alternative<asset_browser::SetSortIntent>(result.intents[3]));
}

TEST(EditorAssetBrowserSurfaceContract, DrawsThroughDguiWithoutOwningSessionState) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;

    auto drawn = DrawAssetBrowser(runtime, fixture);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(drawn.Unwrap().intents.empty());
}

TEST(EditorAssetBrowserSurfaceContract, FolderGridDrawsChromeOnlyOnHoverOrSelection) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    asset_browser::Model model{.folders = kFolders, .currentFolderId = "content"};
    const auto draw = [&] {
        return DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1.0F,
                                {.sourcesOpen = false}, {}, &model);
    };
    const auto hasColor = [](dgui::Color color) {
        const auto colors = dgui::test::WindowDrawListColors("asset-browser");
        return std::ranges::find(colors, color) != colors.end();
    };
    constexpr dgui::Color kWell = 0xFF080808U;
    constexpr dgui::Color kHovered = 0xFF2A2A2AU;
    constexpr dgui::Color kSelected = 0xFF3F3833U;
    dgui::test::QueueMousePosition(4, 4);
    ASSERT_TRUE(draw().IsOk());
    const auto icon = fixture.icons.Icon(ui_theme::EditorIconRole::EditorAssetFolderPreview);
    ASSERT_TRUE(icon.IsOk());
    const auto uv = icon.Unwrap().uv;
    const auto rect = dgui::test::FindWindowIconRect("asset-browser", {uv.u0, uv.v0, uv.u1, uv.v1});
    ASSERT_TRUE(rect);
    EXPECT_FLOAT_EQ(rect->max.x - rect->min.x, 54.0F);
    EXPECT_FLOAT_EQ(rect->max.y - rect->min.y, 54.0F);
    EXPECT_FALSE(hasColor(kWell));
    EXPECT_FALSE(hasColor(kHovered));
    EXPECT_FALSE(hasColor(kSelected));

    dgui::test::QueueMousePosition((rect->min.x + rect->max.x) * .5F,
                                   (rect->min.y + rect->max.y) * .5F);
    ASSERT_TRUE(draw().IsOk());
    EXPECT_TRUE(hasColor(kHovered));
    EXPECT_FALSE(hasColor(kWell));

    dgui::test::QueueMousePosition(4, 4);
    model.selectedFolderId = "meshes";
    ASSERT_TRUE(draw().IsOk());
    EXPECT_TRUE(hasColor(kSelected));
    EXPECT_FALSE(hasColor(kWell));
}

TEST(EditorAssetBrowserSurfaceContract, GridDrawsEveryPreviewKind) {
    constexpr std::array kKinds{
        std::pair{asset_browser::PreviewKind::Mesh, duct::ui_theme::EditorIconRole::EditorMesh},
        std::pair{asset_browser::PreviewKind::Prefab, duct::ui_theme::EditorIconRole::EditorObject},
        std::pair{asset_browser::PreviewKind::Material,
                  duct::ui_theme::EditorIconRole::EditorMaterial},
        std::pair{asset_browser::PreviewKind::Texture,
                  duct::ui_theme::EditorIconRole::EditorTexture},
        std::pair{asset_browser::PreviewKind::Scene,
                  duct::ui_theme::EditorIconRole::EditorSceneRoot},
        std::pair{asset_browser::PreviewKind::Generic,
                  duct::ui_theme::EditorIconRole::EditorObject},
    };
    for (const auto& [preview, icon] : kKinds) {
        dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
        AssetBrowserFixture fixture;
        auto fixtureInitialized = fixture.Initialize();
        ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
        dgui::Runtime runtime;
        const std::array assets{
            asset_browser::AssetModel{
                .stableId = "asset.preview",
                .parentFolderId = "content",
                .label = "Preview",
                .type = "File",
                .extension = ".bin",
                .icon = icon,
                .preview = preview,
            },
        };
        asset_browser::Model model{
            .folders = kFolders, .assets = assets, .currentFolderId = "content"};
        auto drawn =
            DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1.0F, {}, {}, &model);
        ASSERT_TRUE(drawn.IsOk()) << "preview=" << static_cast<int>(preview) << " "
                                  << drawn.GetError().Message();
    }
}

TEST(EditorAssetBrowserSurfaceContract, SelectedPathUsesHeaderWithoutContentOverlayAtNarrowWidth) {
    for (const bool selected : {false, true}) {
        dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
        AssetBrowserFixture fixture;
        auto fixtureInitialized = fixture.Initialize();
        ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
        dgui::Runtime runtime;
        auto assets = kAssets;
        assets[0].sourcePath = "Content/Scenes/Imported/LongAssetNameWithExtension.gltf";
        assets[0].diagnostic = "Source changed; reimport to update the asset.";
        asset_browser::Model model{.folders = kFolders,
                                   .assets = assets,
                                   .currentFolderId = "content",
                                   .selectedAssetId = selected ? "mesh.pipe" : ""};
        const auto drawn = DrawAssetBrowser(runtime, fixture, {{10, 10}, {300, 160}}, 1.0F,
                                            {.sourcesOpen = false}, {}, &model);
        ASSERT_TRUE(drawn.IsOk()) << "selected=" << selected << " " << drawn.GetError().Message();
        EXPECT_TRUE(drawn.Unwrap().intents.empty());
        const auto* window = ImGui::FindWindowByName("asset-browser");
        ASSERT_NE(window, nullptr);
        EXPECT_TRUE(std::ranges::none_of(window->DrawList->VtxBuffer, [](const auto& vertex) {
            return vertex.col == dgui::WithAlpha(0xFF242424U, 176);
        })) << "content must not draw an information overlay";
    }
}

TEST(EditorAssetBrowserSurfaceContract, SelectedPathDoesNotChangeContentScrollRange) {
    std::array<float, 2> scrollLimits{};
    for (std::size_t index = 0; index < scrollLimits.size(); ++index) {
        dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
        AssetBrowserFixture fixture;
        auto fixtureInitialized = fixture.Initialize();
        ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
        dgui::Runtime runtime;
        const asset_browser::Model model{.folders = kFolders,
                                         .assets = kAssets,
                                         .currentFolderId = "content",
                                         .selectedAssetId = index == 0 ? "" : "mesh.pipe"};
        auto drawn = DrawAssetBrowser(runtime, fixture, {{10, 10}, {300, 140}}, 1.0F,
                                      {.contentScroll = 1000.0F, .sourcesOpen = false}, {}, &model);
        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        const auto& intents = drawn.Unwrap().intents;
        const auto found = std::ranges::find_if(intents, [](const auto& intent) {
            return std::holds_alternative<asset_browser::SetContentScrollIntent>(intent);
        });
        ASSERT_NE(found, intents.end()) << "Requested scroll should be clamped to the content";
        scrollLimits[index] = std::get<asset_browser::SetContentScrollIntent>(*found).offset;
    }
    EXPECT_GT(scrollLimits[0], 0.0F);
    EXPECT_FLOAT_EQ(scrollLimits[0], scrollLimits[1]);
}

TEST(EditorAssetBrowserSurfaceInteraction, TreeRightClickSucceedsWhenSceneCardIsVisible) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    const std::array assets{
        asset_browser::AssetModel{
            .stableId = "asset:main",
            .parentFolderId = "content",
            .label = "Main",
            .type = "Scene",
            .extension = ".ductscene",
            .icon = duct::ui_theme::EditorIconRole::EditorSceneRoot,
            .preview = asset_browser::PreviewKind::Scene,
        },
    };
    asset_browser::Model model{.folders = kFolders, .assets = assets, .currentFolderId = "content"};
    auto draw = [&] {
        return DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1.0F, {}, {}, &model);
    };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(80.0F, 82.0F);
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    auto clicked = draw();
    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    auto released = draw();
    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
}

TEST(EditorAssetBrowserSurfaceContract, SkipsTransientEmptyContentViewportAtHighScale) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize(1.5F);
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;

    auto drawn = DrawAssetBrowser(
        runtime, fixture, {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 1000.0F, .y = 90.0F}},
        1.5F);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(drawn.Unwrap().intents.empty());
}

TEST(EditorAssetBrowserSurfaceInteraction, ReturnsStableFolderNavigationIntent) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;

    ASSERT_TRUE(DrawAssetBrowser(runtime, fixture).IsOk());
    dgui::test::QueueMousePosition(80.0F, 82.0F);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawAssetBrowser(runtime, fixture).IsOk());
    dgui::test::QueueMousePosition(80.0F, 82.0F);
    dgui::test::QueuePrimaryMouseButton(false);
    auto released = DrawAssetBrowser(runtime, fixture);

    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
    ASSERT_EQ(released.Unwrap().intents.size(), 1U);
    const auto* folder =
        std::get_if<asset_browser::NavigateFolderIntent>(&released.Unwrap().intents.front());
    ASSERT_NE(folder, nullptr);
    EXPECT_EQ(folder->stableId, "content");
}

TEST(EditorAssetBrowserSurfaceInteraction, TreeRightClickSelectsFolderWithoutNavigating) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    asset_browser::Capabilities capabilities{.createFolder = true};
    auto draw = [&] {
        return DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, {}, capabilities);
    };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(80.0F, 82.0F);
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    auto clicked = draw();
    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    bool selected = false;
    bool navigated = false;
    for (const auto& intent : clicked.Unwrap().intents) {
        if (const auto* folder = std::get_if<asset_browser::SelectFolderIntent>(&intent)) {
            EXPECT_EQ(folder->stableId, "content");
            selected = true;
        }
        navigated |= std::holds_alternative<asset_browser::NavigateFolderIntent>(intent);
    }
    EXPECT_TRUE(selected);
    EXPECT_FALSE(navigated);
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    ASSERT_TRUE(draw().IsOk());
    ASSERT_TRUE(draw().IsOk());
    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    EXPECT_NEAR((popup->DC.CursorMaxPos.y - popup->DC.CursorStartPos.y) / 24.0F, 1.0F, 0.75F);
}

TEST(EditorAssetBrowserSurfaceInteraction, FolderContextMenuOmitsContentRootRenameAndDelete) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    asset_browser::Capabilities capabilities{.trashAssets = true, .createFolder = true};
    auto draw = [&] {
        return DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, {}, capabilities);
    };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(80.0F, 82.0F);
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    auto clicked = draw();
    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    ASSERT_TRUE(draw().IsOk());
    ASSERT_TRUE(draw().IsOk());
    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    const float menuHeight = popup->DC.CursorMaxPos.y - popup->DC.CursorStartPos.y;
    EXPECT_NEAR(menuHeight / 24.0F, 1.0F, 0.75F);
    const float x = (popup->WorkRect.Min.x + popup->WorkRect.Max.x) * 0.5F;
    const float y = popup->DC.CursorStartPos.y + menuHeight + 18.0F;
    dgui::test::QueueMousePosition(x, y);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    auto deleted = draw();
    ASSERT_TRUE(deleted.IsOk());
    for (const auto& intent : deleted.Unwrap().intents)
        EXPECT_FALSE(std::holds_alternative<asset_browser::TrashFolderIntent>(intent));
}

TEST(EditorAssetBrowserSurfaceInteraction, RefreshEmitsOneActionAndHonorsAvailability) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    const duct::dgui::Rect rect{.min = {.x = 10.0F, .y = 10.0F},
                                .max = {.x = 1000.0F, .y = 400.0F}};
    duct::editor::asset_browser::Capabilities capabilities{.refresh = true};
    ASSERT_TRUE(DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, capabilities).IsOk());
    const auto toolbar = asset_browser::ComputeToolbarLayout(
        {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 1000.0F, .y = 39.0F}},
        duct::test::MakeLayoutScale());
    ASSERT_TRUE(toolbar.IsOk()) << toolbar.GetError().Message();
    const float refreshX = toolbar.Unwrap().search.min.x - 20.0F;
    dgui::test::SetFrameDelta(0.1F);
    dgui::test::QueueMousePosition(refreshX, 25.0F);
    for (int i = 0; i < 5; ++i) {
        ASSERT_TRUE(DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, capabilities).IsOk());
        EXPECT_EQ(dgui::test::ForegroundDrawListVertexCount(), 0U);
    }
    ASSERT_TRUE(DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, capabilities).IsOk());
    EXPECT_GT(dgui::test::ForegroundDrawListVertexCount(), 0U);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, capabilities).IsOk());
    EXPECT_EQ(dgui::test::ForegroundDrawListVertexCount(), 0U);
    dgui::test::QueuePrimaryMouseButton(false);
    auto released = DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, capabilities);
    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
    ASSERT_EQ(released.Unwrap().intents.size(), 1U);
    const auto* action =
        std::get_if<asset_browser::RequestActionIntent>(&released.Unwrap().intents.front());
    ASSERT_NE(action, nullptr);
    EXPECT_EQ(action->action, asset_browser::Action::Refresh);
    capabilities.refresh = false;
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, capabilities).IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    auto disabled = DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, capabilities);
    ASSERT_TRUE(disabled.IsOk());
    EXPECT_TRUE(disabled.Unwrap().intents.empty());
}

TEST(EditorAssetBrowserSurfaceInteraction, ThumbDragReturnsOwningTypedIntents) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;

    std::vector<std::string> folderIds;
    std::vector<std::string> folderLabels;
    std::vector<duct::editor::asset_browser::FolderModel> folders;
    folderIds.reserve(16);
    folderLabels.reserve(16);
    folders.reserve(16);
    for (std::size_t index = 0; index < 16; ++index) {
        folderIds.push_back("overflow.folder." + std::to_string(index));
        folderLabels.push_back("Folder " + std::to_string(index));
        folders.push_back({.stableId = folderIds.back(), .label = folderLabels.back()});
    }

    std::vector<std::string> assetIds;
    std::vector<std::string> assetLabels;
    std::vector<duct::editor::asset_browser::AssetModel> assets;
    assetIds.reserve(12);
    assetLabels.reserve(12);
    assets.reserve(12);
    for (std::size_t index = 0; index < 12; ++index) {
        assetIds.push_back("overflow.asset." + std::to_string(index));
        assetLabels.push_back("Asset " + std::to_string(index));
        assets.push_back({.stableId = assetIds.back(),
                          .parentFolderId = folderIds.front(),
                          .label = assetLabels.back(),
                          .type = "Static Mesh",
                          .extension = ".mesh",
                          .size = "1 MB",
                          .modified = "Today"});
    }
    duct::editor::asset_browser::Model model{
        .folders = folders,
        .assets = assets,
        .currentFolderId = folderIds.front(),
        .viewMode = duct::editor::asset_browser::ViewMode::List,
    };
    const duct::dgui::Rect rect{.min = {.x = 10.0F, .y = 10.0F},
                                .max = {.x = 1000.0F, .y = 230.0F}};

    dgui::test::QueueMousePosition(235.0F, 70.0F);
    ASSERT_TRUE(DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, {}, &model).IsOk());
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, {}, &model).IsOk());
    dgui::test::QueueMousePosition(235.0F, 100.0F);
    auto sourceDragged = DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, {}, &model);

    ASSERT_TRUE(sourceDragged.IsOk()) << sourceDragged.GetError().Message();
    ASSERT_EQ(sourceDragged.Unwrap().intents.size(), 1U);
    const auto* sourceIntent =
        std::get_if<asset_browser::SetSourceScrollIntent>(&sourceDragged.Unwrap().intents.front());
    ASSERT_NE(sourceIntent, nullptr);
    EXPECT_TRUE(std::isfinite(sourceIntent->offset));
    EXPECT_GT(sourceIntent->offset, 0.0F);

    dgui::test::QueuePrimaryMouseButton(false);
    ASSERT_TRUE(DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, {}, &model).IsOk());

    dgui::test::QueueMousePosition(994.0F, 95.0F);
    ASSERT_TRUE(DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, {}, &model).IsOk());
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, {}, &model).IsOk());
    dgui::test::QueueMousePosition(994.0F, 125.0F);
    auto contentDragged = DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, {}, &model);

    ASSERT_TRUE(contentDragged.IsOk()) << contentDragged.GetError().Message();
    ASSERT_EQ(contentDragged.Unwrap().intents.size(), 1U);
    const auto* contentIntent = std::get_if<asset_browser::SetContentScrollIntent>(
        &contentDragged.Unwrap().intents.front());
    ASSERT_NE(contentIntent, nullptr);
    EXPECT_TRUE(std::isfinite(contentIntent->offset));
    EXPECT_GT(contentIntent->offset, 0.0F);
}

TEST(EditorAssetBrowserSurfaceInteraction, AddTriggerOpensCommandMenuPopupWithoutIntents) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;

    ASSERT_TRUE(OpenAddCommandMenu(runtime, fixture));
    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr) << "Add trigger should open the command menu popup";
    EXPECT_GT(popup->DC.CursorMaxPos.y, popup->DC.CursorStartPos.y);
}

TEST(EditorAssetBrowserSurfaceInteraction, AddTriggerToggleClosesOpenPopupWithoutReopening) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;

    ASSERT_TRUE(OpenAddCommandMenu(runtime, fixture));
    ASSERT_TRUE(AddMenuPopupOpen())
        << "Add command menu popup should be open after the trigger click";

    dgui::test::QueueMousePosition(44.0F, 25.0F);
    dgui::test::QueuePrimaryMouseButton(true);
    auto pressed = DrawAssetBrowser(runtime, fixture);
    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();

    dgui::test::QueueMousePosition(44.0F, 25.0F);
    dgui::test::QueuePrimaryMouseButton(false);
    auto released = DrawAssetBrowser(runtime, fixture);
    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();

    EXPECT_FALSE(AddMenuPopupOpen()) << "trigger toggle must close the menu, not reopen it";
    auto settled = DrawAssetBrowser(runtime, fixture);
    ASSERT_TRUE(settled.IsOk()) << settled.GetError().Message();
    EXPECT_FALSE(AddMenuPopupOpen());
    EXPECT_TRUE(settled.Unwrap().intents.empty());
}

TEST(EditorAssetBrowserSurfaceInteraction, AddMenuCommandCommitsTypedActionIntentOnce) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;

    ASSERT_TRUE(OpenAddCommandMenu(runtime, fixture));
    auto stabilized = DrawAssetBrowser(runtime, fixture);
    ASSERT_TRUE(stabilized.IsOk()) << stabilized.GetError().Message();
    EXPECT_TRUE(stabilized.Unwrap().intents.empty());
    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr) << "command menu popup must stay open after the opening frame";
    const float firstRowX = (popup->WorkRect.Min.x + popup->WorkRect.Max.x) * 0.5F;
    const float firstRowY =
        popup->DC.CursorStartPos.y + (popup->DC.CursorMaxPos.y - popup->DC.CursorStartPos.y) / 4.0F;

    dgui::test::QueueMousePosition(firstRowX, firstRowY);
    dgui::test::QueuePrimaryMouseButton(true);
    auto pressed = DrawAssetBrowser(runtime, fixture);
    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();
    EXPECT_TRUE(pressed.Unwrap().intents.empty()) << "press alone must not commit";

    dgui::test::QueueMousePosition(firstRowX, firstRowY);
    dgui::test::QueuePrimaryMouseButton(false);
    auto committed = DrawAssetBrowser(runtime, fixture);
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    ASSERT_EQ(committed.Unwrap().intents.size(), 1U)
        << "click=(" << firstRowX << ", " << firstRowY << "), popup work=[" << popup->WorkRect.Min.x
        << ", " << popup->WorkRect.Min.y << "]-[" << popup->WorkRect.Max.x << ", "
        << popup->WorkRect.Max.y << "], cursor y=[" << popup->DC.CursorStartPos.y << ", "
        << popup->DC.CursorMaxPos.y << "]";
    const auto* created =
        std::get_if<asset_browser::NewFolderIntent>(&committed.Unwrap().intents.front());
    ASSERT_NE(created, nullptr) << "Add menu must commit a New Folder intent";
    EXPECT_EQ(created->parentFolderId, "content");

    auto following = DrawAssetBrowser(runtime, fixture);
    ASSERT_TRUE(following.IsOk()) << following.GetError().Message();
    EXPECT_TRUE(following.Unwrap().intents.empty()) << "commit must fire exactly once";
}

TEST(EditorAssetBrowserSurfaceInteraction, AddMenuExposesTwoLiveCommandsAndImport) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;

    ASSERT_TRUE(OpenAddCommandMenu(runtime, fixture));
    auto stabilized = DrawAssetBrowser(runtime, fixture);
    ASSERT_TRUE(stabilized.IsOk()) << stabilized.GetError().Message();
    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    const float span = popup->DC.CursorMaxPos.y - popup->DC.CursorStartPos.y;
    EXPECT_NEAR(span / 24.0F, 2.0F, 0.75F) << "Add menu must expose New Folder and Import only";

    const float secondRowX = (popup->WorkRect.Min.x + popup->WorkRect.Max.x) * 0.5F;
    const float secondRowY = popup->DC.CursorStartPos.y + span * 0.75F;
    dgui::test::QueueMousePosition(secondRowX, secondRowY);
    dgui::test::QueuePrimaryMouseButton(true);
    auto pressed = DrawAssetBrowser(runtime, fixture);
    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();
    EXPECT_TRUE(pressed.Unwrap().intents.empty()) << "press alone must not commit";
    dgui::test::QueueMousePosition(secondRowX, secondRowY);
    dgui::test::QueuePrimaryMouseButton(false);
    auto committed = DrawAssetBrowser(runtime, fixture);
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    ASSERT_EQ(committed.Unwrap().intents.size(), 1U)
        << "click=(" << secondRowX << ", " << secondRowY << "), popup work=["
        << popup->WorkRect.Min.x << ", " << popup->WorkRect.Min.y << "]-[" << popup->WorkRect.Max.x
        << ", " << popup->WorkRect.Max.y << "], cursor y=[" << popup->DC.CursorStartPos.y << ", "
        << popup->DC.CursorMaxPos.y << "]";
    const auto* action =
        std::get_if<asset_browser::RequestActionIntent>(&committed.Unwrap().intents.front());
    ASSERT_NE(action, nullptr);
    EXPECT_EQ(action->action, asset_browser::Action::Import);
}

TEST(EditorAssetBrowserSurfaceInteraction, FilterAndSortSharePopupChromeAndCommitOneSceneIntent) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    asset_browser::UiState filterOpen;
    const duct::dgui::Rect rect{.min = {.x = 10.0F, .y = 10.0F},
                                .max = {.x = 1000.0F, .y = 400.0F}};
    asset_browser::Model model{
        .folders = kFolders,
        .currentFolderId = "meshes",
    };
    auto draw = [&] {
        return DrawAssetBrowser(runtime, fixture, rect, 1.0F, filterOpen, {}, &model);
    };
    ASSERT_TRUE(draw().IsOk());
    const auto toolbar = asset_browser::ComputeToolbarLayout(
        {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 1000.0F, .y = 39.0F}},
        duct::test::MakeLayoutScale());
    ASSERT_TRUE(toolbar.IsOk()) << toolbar.GetError().Message();
    const auto& filter = toolbar.Unwrap().filter;
    dgui::test::QueueMousePosition(filter.min.x + 10, filter.min.y + 10);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    ASSERT_TRUE(draw().IsOk());
    ASSERT_TRUE(draw().IsOk());
    ASSERT_FALSE(GImGui->OpenPopupStack.empty());
    const auto* filterPopup = GImGui->OpenPopupStack.back().Window;
    ASSERT_NE(filterPopup, nullptr);
    const auto filterRows = dgui::test::RecordWindowLabelDrawCommands(
        "All assets", fixture.fonts.body.sizePx, filterPopup->Name);
    ASSERT_EQ(filterRows.size(), 1U);
    const auto& filterRow = filterRows[0];
    const auto color = [&](ui_theme::ColorRole role) {
        return dgui::PackColor(fixture.theme.Current()->colors[static_cast<std::size_t>(role)]);
    };
    EXPECT_NE(
        std::ranges::find(filterRow.precedingColors, color(ui_theme::ColorRole::SurfaceSelected)),
        filterRow.precedingColors.end());
    EXPECT_NE(std::ranges::find(filterRow.precedingColors,
                                color(ui_theme::ColorRole::SurfacePopupBorder)),
              filterRow.precedingColors.end());
    EXPECT_EQ(filterRow.textColor, color(ui_theme::ColorRole::TextPrimary));
    EXPECT_FLOAT_EQ(filterRow.clipRect[3] - filterRow.clipRect[1], 24.0F);
    const auto sceneRows = dgui::test::RecordWindowLabelDrawCommands(
        "Scene", fixture.fonts.body.sizePx, filterPopup->Name);
    ASSERT_EQ(sceneRows.size(), 1U);
    const float itemX = (sceneRows[0].clipRect[0] + sceneRows[0].clipRect[2]) * 0.5F;
    const float itemY = (sceneRows[0].clipRect[1] + sceneRows[0].clipRect[3]) * 0.5F;
    dgui::test::QueueMousePosition(itemX, itemY);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(true);
    auto pressed = draw();
    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();
    EXPECT_TRUE(pressed.Unwrap().intents.empty()) << "press alone must not commit";
    dgui::test::QueueMousePosition(itemX, itemY);
    dgui::test::QueuePrimaryMouseButton(false);
    auto committed = draw();
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    bool selectedScene = false;
    for (const auto& intent : committed.Unwrap().intents) {
        if (const auto* filterIntent = std::get_if<asset_browser::SetFilterIntent>(&intent)) {
            selectedScene = filterIntent->filter == asset_browser::Filter::Scene;
        }
    }
    EXPECT_TRUE(selectedScene) << "intents=" << committed.Unwrap().intents.size() << " click=("
                               << itemX << ", " << itemY << ") filter=[" << filter.min.x << ", "
                               << filter.min.y << "]";
    EXPECT_EQ(committed.Unwrap().intents.size(), 1U);
    auto following = draw();
    ASSERT_TRUE(following.IsOk());
    EXPECT_TRUE(following.Unwrap().intents.empty());
    const auto& sort = toolbar.Unwrap().sort;
    dgui::test::QueueMousePosition(sort.min.x + 10.0F, sort.min.y + 10.0F);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    ASSERT_TRUE(draw().IsOk());
    ASSERT_TRUE(draw().IsOk());
    ASSERT_FALSE(GImGui->OpenPopupStack.empty());
    const auto* sortPopup = GImGui->OpenPopupStack.back().Window;
    ASSERT_NE(sortPopup, nullptr);
    const auto sortRows = dgui::test::RecordWindowLabelDrawCommands(
        "Sort: Name", fixture.fonts.body.sizePx, sortPopup->Name);
    ASSERT_EQ(sortRows.size(), 1U);
    EXPECT_NE(
        std::ranges::find(sortRows[0].precedingColors, color(ui_theme::ColorRole::SurfaceSelected)),
        sortRows[0].precedingColors.end());
    EXPECT_NE(std::ranges::find(sortRows[0].precedingColors,
                                color(ui_theme::ColorRole::SurfacePopupBorder)),
              sortRows[0].precedingColors.end());
    EXPECT_EQ(sortRows[0].textColor, filterRow.textColor);
    EXPECT_FLOAT_EQ(sortRows[0].clipRect[3] - sortRows[0].clipRect[1],
                    filterRow.clipRect[3] - filterRow.clipRect[1]);
}

TEST(EditorAssetBrowserSurfaceContract, ContentHeaderOmitsGroupCaption) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    ASSERT_TRUE(DrawAssetBrowser(runtime, fixture).IsOk());
    for (const auto* window : GImGui->Windows) {
        const std::string_view name = window->Name;
        EXPECT_EQ(name.find("Group"), std::string_view::npos) << name;
        EXPECT_EQ(name.find("group"), std::string_view::npos) << name;
    }
}

TEST(EditorAssetBrowserSurfaceInteraction, ClickOnAddWhileFilterOpenOnlyClosesFilter) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    asset_browser::UiState filterOpen;
    const dgui::Rect rect{{10.0F, 10.0F}, {1000.0F, 400.0F}};
    auto draw = [&] { return DrawAssetBrowser(runtime, fixture, rect, 1.0F, filterOpen); };
    ASSERT_TRUE(draw().IsOk());
    const auto toolbar = asset_browser::ComputeToolbarLayout({{10.0F, 10.0F}, {1000.0F, 39.0F}},
                                                             duct::test::MakeLayoutScale());
    ASSERT_TRUE(toolbar.IsOk()) << toolbar.GetError().Message();
    const auto& filter = toolbar.Unwrap().filter;
    dgui::test::QueueMousePosition(filter.min.x + 10, filter.min.y + 10);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    ASSERT_TRUE(draw().IsOk());
    ASSERT_TRUE(draw().IsOk());
    ASSERT_EQ(GImGui->OpenPopupStack.Size, 1);
    const ImGuiID parentId = GImGui->OpenPopupStack.front().OpenParentId;
    const ImGuiID filterId = ImHashStr("editor.asset_browser.filter.popup", 0, parentId);
    ASSERT_EQ(GImGui->OpenPopupStack.front().PopupId, filterId);

    dgui::test::QueueMousePosition(44.0F, 25.0F);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    auto released = draw();
    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
    EXPECT_FALSE(ImGui::IsPopupOpen(filterId, ImGuiPopupFlags_AnyPopupLevel));
    const ImGuiID addId = ImHashStr("editor.asset_browser.add.popup", 0, parentId);
    EXPECT_FALSE(ImGui::IsPopupOpen(addId, ImGuiPopupFlags_AnyPopupLevel));
    for (const auto& intent : released.Unwrap().intents) {
        EXPECT_FALSE(std::holds_alternative<asset_browser::NewFolderIntent>(intent));
        EXPECT_FALSE(std::holds_alternative<asset_browser::RequestActionIntent>(intent));
    }

    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    auto reopened = draw();
    ASSERT_TRUE(reopened.IsOk()) << reopened.GetError().Message();
    ASSERT_EQ(GImGui->OpenPopupStack.Size, 1);
    EXPECT_EQ(GImGui->OpenPopupStack.front().PopupId, addId);
}

TEST(EditorAssetBrowserSurfaceInteraction, SourceTreeSortsChildAssetsAndHidesTrashedOnes) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    constexpr std::array treeAssets{
        asset_browser::AssetModel{
            .stableId = "asset:parent",
            .parentFolderId = "content",
            .label = "Parent",
            .type = "Static Mesh",
            .extension = ".ductmesh",
            .childCount = 3,
            .expanded = true,
        },
        asset_browser::AssetModel{
            .stableId = "asset:zeta",
            .parentStableId = "asset:parent",
            .parentFolderId = "content",
            .label = "Zeta",
            .type = "Material",
            .extension = ".ductmat",
        },
        asset_browser::AssetModel{
            .stableId = "asset:alpha",
            .parentStableId = "asset:parent",
            .parentFolderId = "content",
            .label = "Alpha",
            .type = "Material",
            .extension = ".ductmat",
            .trashed = true,
        },
        asset_browser::AssetModel{
            .stableId = "asset:beta",
            .parentStableId = "asset:parent",
            .parentFolderId = "content",
            .label = "Beta",
            .type = "Material",
            .extension = ".ductmat",
        },
    };
    asset_browser::Model model{
        .folders = kFolders, .assets = treeAssets, .currentFolderId = "content"};
    auto draw = [&] {
        return DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, {}, {}, &model);
    };
    ASSERT_TRUE(draw().IsOk());
    constexpr std::array clicks{
        std::pair{134.0F, std::string_view{"asset:beta"}},
        std::pair{163.0F, std::string_view{"asset:zeta"}},
    };
    for (const auto& [rowY, expectedId] : clicks) {
        SCOPED_TRACE(expectedId);
        dgui::test::QueueMousePosition(60.0F, rowY);
        dgui::test::QueuePrimaryMouseButton(true);
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueueMousePosition(60.0F, rowY);
        dgui::test::QueuePrimaryMouseButton(false);
        auto clicked = draw();
        ASSERT_TRUE(clicked.IsOk());
        bool selected = false;
        for (const auto& intent : clicked.Unwrap().intents) {
            if (const auto* asset = std::get_if<asset_browser::SelectAssetIntent>(&intent)) {
                EXPECT_EQ(asset->stableId, expectedId);
                selected = true;
            }
        }
        EXPECT_TRUE(selected);
    }
}

} // namespace duct::editor::test

namespace duct::editor::test {
TEST(EditorAssetBrowserSurfaceInteraction, NativeDragDeliversOwnedAssetIdentityExactlyOnce) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    auto rows = kAssets;
    const AssetDragPayload expected{core::GenerateProjectIdV4(), 17, core::GenerateAssetIdV4()};
    rows[0].dragPayload = expected;
    rows[0].parentFolderId = "meshes";
    asset_browser::Model model{.folders = kFolders, .assets = rows, .currentFolderId = "meshes"};
    std::optional<dgui::DragDropPayload> delivered;
    auto draw = [&] {
        return DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1.0F, {}, {}, &model,
                                &delivered);
    };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(300, 150);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(325, 155);
    ASSERT_TRUE(draw().IsOk());
    ASSERT_NE(ImGui::GetDragDropPayload(), nullptr);
    ASSERT_TRUE(draw().IsOk());
    bool sawTooltip = false;
    for (const auto* window : GImGui->Windows) {
        if (window->Active && (window->Flags & ImGuiWindowFlags_Tooltip) != 0) {
            sawTooltip = true;
            EXPECT_LE(window->ContentSize.y, fixture.fonts.body.sizePx + 1.0F);
            EXPECT_LE(window->ContentSize.x, 240.0F);
        }
    }
    EXPECT_TRUE(sawTooltip);
    const auto defaultHighlight = ImGui::GetStyle().Colors[ImGuiCol_DragDropTarget];
    dgui::test::QueueMousePosition(825, 260);
    ASSERT_TRUE(draw().IsOk());
    EXPECT_FALSE(delivered);
    ASSERT_TRUE(draw().IsOk());
    const auto accent = dgui::PackColor(
        fixture.theme.Current()->colors[static_cast<std::size_t>(ui_theme::ColorRole::Accent)]);
    const auto* browser = ImGui::FindWindowByName("asset-browser");
    ASSERT_NE(browser, nullptr);
    bool accentOutline = false;
    for (const auto& vertex : browser->DrawList->VtxBuffer)
        if (vertex.col == accent && vertex.pos.x >= 744 && vertex.pos.x <= 956 &&
            vertex.pos.y >= 194 && vertex.pos.y <= 356)
            accentOutline = true;
    EXPECT_TRUE(accentOutline);
    EXPECT_EQ(ImGui::GetStyle().Colors[ImGuiCol_DragDropTarget].x, defaultHighlight.x);
    dgui::test::QueuePrimaryMouseButton(false);
    ASSERT_TRUE(draw().IsOk());
    ASSERT_TRUE(delivered);
    ASSERT_EQ(delivered->bytes.size(), sizeof(expected));
    AssetDragPayload actual;
    std::memcpy(&actual, delivered->bytes.data(), sizeof(actual));
    EXPECT_EQ(actual.projectId, expected.projectId);
    EXPECT_EQ(actual.sessionEpoch, expected.sessionEpoch);
    EXPECT_EQ(actual.assetId, expected.assetId);
    ASSERT_TRUE(draw().IsOk());
    EXPECT_FALSE(delivered);
}
} // namespace duct::editor::test

namespace duct::editor::test {
TEST(EditorAssetBrowserSurfaceInteraction,
     EmptyAssetDirectorySelectsChildFolderOnClickAndEntersOnDoubleClick) {
    for (const auto viewMode : {asset_browser::ViewMode::Grid, asset_browser::ViewMode::List}) {
        dgui::test::ImGuiContextGuard guard(1024, 420);
        AssetBrowserFixture fixture;
        auto fixtureInitialized = fixture.Initialize();
        ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
        dgui::Runtime runtime;
        asset_browser::Model model{
            .folders = kFolders, .currentFolderId = "content", .viewMode = viewMode};
        auto draw = [&] {
            return DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, {}, {}, &model);
        };
        ASSERT_TRUE(draw().IsOk());
        const float y = viewMode == asset_browser::ViewMode::Grid ? 150.0F : 110.0F;
        dgui::test::QueueMousePosition(300, y);
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueuePrimaryMouseButton(true);
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueuePrimaryMouseButton(false);
        auto clicked = draw();
        ASSERT_TRUE(clicked.IsOk());
        bool selected = false;
        bool navigated = false;
        for (const auto& intent : clicked.Unwrap().intents) {
            if (const auto* folder = std::get_if<asset_browser::SelectFolderIntent>(&intent)) {
                EXPECT_EQ(folder->stableId, "meshes");
                selected = true;
            }
            navigated |= std::holds_alternative<asset_browser::NavigateFolderIntent>(intent);
            EXPECT_FALSE(std::holds_alternative<asset_browser::SelectAssetIntent>(intent));
        }
        EXPECT_TRUE(selected);
        EXPECT_FALSE(navigated);

        dgui::test::QueueMousePosition(300, y);
        dgui::test::QueuePrimaryMouseButton(true);
        auto doubled = draw();
        ASSERT_TRUE(doubled.IsOk()) << doubled.GetError().Message();
        navigated = false;
        for (const auto& intent : doubled.Unwrap().intents) {
            if (const auto* navigation =
                    std::get_if<asset_browser::NavigateFolderIntent>(&intent)) {
                EXPECT_EQ(navigation->stableId, "meshes");
                navigated = true;
            }
        }
        EXPECT_TRUE(navigated);
        dgui::test::QueuePrimaryMouseButton(false);
        ASSERT_TRUE(draw().IsOk());
    }
}

TEST(EditorAssetBrowserSurfaceInteraction,
     AssetContextMenuSelectsSourceAndExposesRecoverableDelete) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    auto rows = kAssets;
    rows[0].stableId = "asset:context-mesh";
    rows[0].sourcePath = "Content/context-mesh.gltf";
    rows[0].sourceAvailable = true;
    rows[0].parentFolderId = "meshes";
    asset_browser::Model model{.folders = kFolders, .assets = rows, .currentFolderId = "meshes"};
    asset_browser::Capabilities capabilities{.trashAssets = true, .restoreAssets = true};
    asset_browser::UiState uiState;
    auto draw = [&] {
        auto result = DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, uiState,
                                       capabilities, &model);
        if (result.IsOk()) {
            AbsorbAssetBrowserUiIntents(result.Unwrap(), uiState);
        }
        return result;
    };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(300, 150);
    ASSERT_TRUE(draw().IsOk());
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    auto clicked = draw();
    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    bool selected = false;
    for (const auto& intent : clicked.Unwrap().intents)
        if (const auto* selection = std::get_if<asset_browser::SelectAssetIntent>(&intent)) {
            EXPECT_EQ(selection->stableId, rows[0].stableId);
            selected = true;
            model.selectedAssetId = rows[0].stableId;
        }
    ASSERT_TRUE(selected);
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    ASSERT_TRUE(draw().IsOk());
    ASSERT_TRUE(draw().IsOk());
    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    EXPECT_NEAR(popup->Pos.x, 300.0F, 4.0F);
    EXPECT_NEAR(popup->Pos.y, 150.0F, 4.0F);
    // Four equal menu rows; Delete is the fourth action and remains a Trash intent.
    const float rowHeight = (popup->DC.CursorMaxPos.y - popup->DC.CursorStartPos.y) / 4.0F;
    EXPECT_NEAR(rowHeight * 4.0F / 24.0F, 4.0F, 0.75F);
    const float x = (popup->WorkRect.Min.x + popup->WorkRect.Max.x) * 0.5F;
    const float y = popup->DC.CursorStartPos.y + rowHeight * 3.5F;
    dgui::test::QueueMousePosition(x, y);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    auto deleted = draw();
    ASSERT_TRUE(deleted.IsOk());
    bool requested = false;
    for (const auto& intent : deleted.Unwrap().intents)
        if (const auto* action = std::get_if<asset_browser::RequestActionIntent>(&intent))
            requested |= action->action == asset_browser::Action::Trash;
    EXPECT_TRUE(requested);
}

TEST(EditorAssetBrowserSurfaceInteraction, FolderContextMenuSelectsAndExposesDisabledDelete) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    asset_browser::Model model{.folders = kFolders, .currentFolderId = "content"};
    asset_browser::Capabilities capabilities{.createFolder = true};
    asset_browser::UiState uiState;
    auto draw = [&] {
        auto result = DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, uiState,
                                       capabilities, &model);
        if (result.IsOk()) {
            AbsorbAssetBrowserUiIntents(result.Unwrap(), uiState);
        }
        return result;
    };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(300, 150);
    ASSERT_TRUE(draw().IsOk());
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    auto clicked = draw();
    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    bool selected = false;
    for (const auto& intent : clicked.Unwrap().intents)
        if (const auto* folder = std::get_if<asset_browser::SelectFolderIntent>(&intent)) {
            EXPECT_EQ(folder->stableId, "meshes");
            selected = true;
            model.selectedFolderId = folder->stableId;
        }
    ASSERT_TRUE(selected);
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    ASSERT_TRUE(draw().IsOk());
    ASSERT_TRUE(draw().IsOk());
    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    const float rowHeight = (popup->DC.CursorMaxPos.y - popup->DC.CursorStartPos.y) / 3.0F;
    EXPECT_NEAR(rowHeight * 3.0F / 24.0F, 3.0F, 0.75F);
    const float x = (popup->WorkRect.Min.x + popup->WorkRect.Max.x) * 0.5F;
    const float y = popup->DC.CursorStartPos.y + rowHeight * 2.5F;
    dgui::test::QueueMousePosition(x, y);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    auto deleted = draw();
    ASSERT_TRUE(deleted.IsOk());
    for (const auto& intent : deleted.Unwrap().intents) {
        EXPECT_FALSE(std::holds_alternative<asset_browser::RequestActionIntent>(intent));
        EXPECT_FALSE(std::holds_alternative<asset_browser::NewFolderIntent>(intent));
        EXPECT_FALSE(std::holds_alternative<asset_browser::TrashFolderIntent>(intent));
    }
}

TEST(EditorAssetBrowserSurfaceInteraction, FolderContextMenuEmitsDeleteWhenCapable) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    asset_browser::Model model{.folders = kFolders, .currentFolderId = "content"};
    asset_browser::Capabilities capabilities{.trashAssets = true, .createFolder = true};
    asset_browser::UiState uiState;
    auto draw = [&] {
        auto result = DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, uiState,
                                       capabilities, &model);
        if (result.IsOk()) {
            AbsorbAssetBrowserUiIntents(result.Unwrap(), uiState);
        }
        return result;
    };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(300, 150);
    ASSERT_TRUE(draw().IsOk());
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    auto clicked = draw();
    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    for (const auto& intent : clicked.Unwrap().intents)
        if (const auto* folder = std::get_if<asset_browser::SelectFolderIntent>(&intent))
            model.selectedFolderId = folder->stableId;
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    ASSERT_TRUE(draw().IsOk());
    ASSERT_TRUE(draw().IsOk());
    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    const float rowHeight = (popup->DC.CursorMaxPos.y - popup->DC.CursorStartPos.y) / 3.0F;
    const float x = (popup->WorkRect.Min.x + popup->WorkRect.Max.x) * 0.5F;
    const float y = popup->DC.CursorStartPos.y + rowHeight * 2.5F;
    dgui::test::QueueMousePosition(x, y);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    auto deleted = draw();
    ASSERT_TRUE(deleted.IsOk());
    bool requested = false;
    for (const auto& intent : deleted.Unwrap().intents)
        if (const auto* trash = std::get_if<asset_browser::TrashFolderIntent>(&intent)) {
            EXPECT_EQ(trash->stableId, "meshes");
            requested = true;
        }
    EXPECT_TRUE(requested);
}

TEST(EditorAssetBrowserSurfaceInteraction, TrashViewRestoreIntentAndScanningDisable) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    constexpr std::array folders{
        asset_browser::FolderModel{
            .stableId = "content",
            .label = "Content",
            .expandable = true,
            .expanded = true,
        },
        asset_browser::FolderModel{
            .stableId = "trash",
            .label = "Trash",
            .contentFolder = false,
        },
    };
    constexpr std::array assets{
        asset_browser::AssetModel{
            .stableId = "asset:trashed-mesh",
            .parentFolderId = "trash",
            .label = "OldHelmet",
            .type = "Static Mesh",
            .extension = ".glb",
            .status = "Content/Scenes/OldHelmet.glb",
            .sourcePath = "Content/Scenes/OldHelmet.glb",
            .trashed = true,
            .icon = duct::ui_theme::EditorIconRole::EditorMesh,
            .preview = asset_browser::PreviewKind::Mesh,
        },
    };
    asset_browser::Model model{.folders = folders, .assets = assets, .currentFolderId = "trash"};
    asset_browser::Capabilities capabilities{.restoreAssets = true};
    asset_browser::UiState uiState;
    auto draw = [&] {
        auto result = DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, uiState,
                                       capabilities, &model);
        if (result.IsOk()) {
            AbsorbAssetBrowserUiIntents(result.Unwrap(), uiState);
        }
        return result;
    };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(300, 150);
    ASSERT_TRUE(draw().IsOk());
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    auto clicked = draw();
    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    for (const auto& intent : clicked.Unwrap().intents)
        if (const auto* selection = std::get_if<asset_browser::SelectAssetIntent>(&intent))
            model.selectedAssetId = selection->stableId;
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    ASSERT_TRUE(draw().IsOk());
    ASSERT_TRUE(draw().IsOk());
    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    const float rowHeight = popup->DC.CursorMaxPos.y - popup->DC.CursorStartPos.y;
    EXPECT_NEAR(rowHeight / 24.0F, 1.0F, 0.75F);
    const float x = (popup->WorkRect.Min.x + popup->WorkRect.Max.x) * 0.5F;
    const float y = popup->DC.CursorStartPos.y + rowHeight * 0.5F;
    dgui::test::QueueMousePosition(x, y);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    auto restored = draw();
    ASSERT_TRUE(restored.IsOk());
    bool requested = false;
    for (const auto& intent : restored.Unwrap().intents)
        if (const auto* action = std::get_if<asset_browser::RequestActionIntent>(&intent))
            requested |= action->action == asset_browser::Action::Restore;
    EXPECT_TRUE(requested);

    capabilities.restoreAssets = false;
    model.selectedAssetId = "asset:trashed-mesh";
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(300, 150);
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    ASSERT_TRUE(draw().IsOk());
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    ASSERT_TRUE(draw().IsOk());
    ASSERT_TRUE(draw().IsOk());
    const ImGuiWindow* scanning = FindOpenPopup();
    ASSERT_NE(scanning, nullptr);
    const float scanningHeight = scanning->DC.CursorMaxPos.y - scanning->DC.CursorStartPos.y;
    EXPECT_NEAR(scanningHeight / 24.0F, 1.0F, 0.75F);
    dgui::test::QueueMousePosition((scanning->WorkRect.Min.x + scanning->WorkRect.Max.x) * 0.5F,
                                   scanning->DC.CursorStartPos.y + scanningHeight * 0.5F);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    auto blocked = draw();
    ASSERT_TRUE(blocked.IsOk());
    for (const auto& intent : blocked.Unwrap().intents) {
        if (const auto* action = std::get_if<asset_browser::RequestActionIntent>(&intent)) {
            EXPECT_NE(action->action, asset_browser::Action::Restore);
        }
    }
}

TEST(EditorAssetBrowserSurfaceInteraction, EmptyContentPaneOpensCurrentFolderMenu) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    asset_browser::Model model{.folders = kFolders, .currentFolderId = "meshes"};
    asset_browser::Capabilities capabilities{.importAssets = true, .createFolder = true};
    asset_browser::UiState uiState;
    auto draw = [&] {
        auto result = DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, uiState,
                                       capabilities, &model);
        if (result.IsOk()) {
            AbsorbAssetBrowserUiIntents(result.Unwrap(), uiState);
        }
        return result;
    };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(400, 180);
    ASSERT_TRUE(draw().IsOk());
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    auto clicked = draw();
    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    ASSERT_TRUE(draw().IsOk());
    ASSERT_TRUE(draw().IsOk());
    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    const float span = popup->DC.CursorMaxPos.y - popup->DC.CursorStartPos.y;
    EXPECT_NEAR(span / 24.0F, 2.0F, 0.75F);
    const float x = (popup->WorkRect.Min.x + popup->WorkRect.Max.x) * 0.5F;
    const float y = popup->DC.CursorStartPos.y + span * 0.25F;
    dgui::test::QueueMousePosition(x, y);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    auto created = draw();
    ASSERT_TRUE(created.IsOk());
    bool requested = false;
    for (const auto& intent : created.Unwrap().intents)
        if (const auto* folder = std::get_if<asset_browser::NewFolderIntent>(&intent)) {
            EXPECT_EQ(folder->parentFolderId, "meshes");
            requested = true;
        }
    EXPECT_TRUE(requested);
}

TEST(EditorAssetBrowserSurfaceInteraction, BusinessShortcutsDoNotReadGlobalKeys) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    asset_browser::Model model{
        .folders = kFolders, .currentFolderId = "content", .selectedFolderId = "meshes"};
    const asset_browser::Capabilities capabilities{
        .trashAssets = true, .createFolder = true, .beginRename = true};
    auto draw = [&] {
        return DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, {}, capabilities,
                                &model);
    };
    ASSERT_TRUE(draw().IsOk());
    for (const auto key : {ImGuiKey_Delete, ImGuiKey_F2, ImGuiKey_Enter, ImGuiKey_Backspace}) {
        ImGui::GetIO().AddKeyEvent(key, true);
        auto result = draw();
        ASSERT_TRUE(result.IsOk());
        EXPECT_TRUE(result.Unwrap().intents.empty());
        ImGui::GetIO().AddKeyEvent(key, false);
        ASSERT_TRUE(draw().IsOk());
    }
}

TEST(EditorAssetBrowserSurfaceInteraction, RenameEscapeBelongsToTheActiveTextItem) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    asset_browser::Model model{.folders = kFolders,
                               .currentFolderId = "content",
                               .selectedFolderId = "meshes",
                               .editingItemId = "meshes",
                               .editingItemName = "meshes",
                               .editingItemFocus = true};
    auto draw = [&] {
        return DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, {}, {}, &model);
    };
    ASSERT_TRUE(draw().IsOk());
    ASSERT_TRUE(draw().IsOk());
    model.editingItemFocus = false;
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    auto cancelled = draw();
    ASSERT_TRUE(cancelled.IsOk());
    EXPECT_EQ(std::ranges::count_if(
                  cancelled.Unwrap().intents,
                  [](const auto& intent) {
                      return std::holds_alternative<asset_browser::CancelRenameIntent>(intent);
                  }),
              1);
}

TEST(EditorAssetBrowserSurfaceInteraction, AssetRenameEscapeBelongsToTheActiveTextItem) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    constexpr std::array assets{
        asset_browser::AssetModel{
            .stableId = "asset:hub",
            .parentFolderId = "meshes",
            .label = "hub",
            .type = "Static Mesh",
            .extension = ".ductmesh",
            .sourceAvailable = true,
            .icon = duct::ui_theme::EditorIconRole::EditorMesh,
            .preview = asset_browser::PreviewKind::Mesh,
        },
    };
    asset_browser::Model model{.folders = kFolders,
                               .assets = assets,
                               .currentFolderId = "meshes",
                               .selectedAssetId = "asset:hub",
                               .editingItemId = "asset:hub",
                               .editingItemName = "hub",
                               .editingItemFocus = true};
    auto draw = [&] {
        return DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, {}, {}, &model);
    };
    ASSERT_TRUE(draw().IsOk());
    ASSERT_TRUE(draw().IsOk());
    model.editingItemFocus = false;
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    auto cancelled = draw();
    ASSERT_TRUE(cancelled.IsOk());
    EXPECT_EQ(std::ranges::count_if(
                  cancelled.Unwrap().intents,
                  [](const auto& intent) {
                      return std::holds_alternative<asset_browser::CancelRenameIntent>(intent);
                  }),
              1);
}

TEST(EditorAssetBrowserSurfaceInteraction, SourceTreeSelectsNestedAssets) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    constexpr std::array treeAssets{
        asset_browser::AssetModel{
            .stableId = "asset:hub",
            .parentFolderId = "content",
            .label = "hub",
            .type = "Static Mesh",
            .extension = ".ductmesh",
            .sourceAvailable = true,
            .icon = duct::ui_theme::EditorIconRole::EditorMesh,
            .preview = asset_browser::PreviewKind::Mesh,
        },
    };
    asset_browser::Model model{
        .folders = kFolders, .assets = treeAssets, .currentFolderId = "content"};
    auto draw = [&] {
        return DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, {}, {}, &model);
    };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(60.0F, 105.0F);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(60.0F, 105.0F);
    dgui::test::QueuePrimaryMouseButton(false);
    auto clicked = draw();
    ASSERT_TRUE(clicked.IsOk());
    bool selected = false;
    for (const auto& intent : clicked.Unwrap().intents) {
        if (const auto* asset = std::get_if<asset_browser::SelectAssetIntent>(&intent)) {
            EXPECT_EQ(asset->stableId, "asset:hub");
            selected = true;
        }
    }
    EXPECT_TRUE(selected);
}

TEST(EditorAssetBrowserSurfaceInteraction, SourceRowsRouteArrowAndBodyClicksThroughOneHit) {
    struct Case {
        float x;
        float y;
        bool asset;
        bool arrow;
    };
    for (const auto test : {Case{25, 76, false, true}, Case{60, 76, false, false},
                            Case{40, 105, true, true}, Case{75, 105, true, false}}) {
        SCOPED_TRACE(testing::Message() << test.x << "," << test.y);
        dgui::test::ImGuiContextGuard guard(1024, 420);
        AssetBrowserFixture fixture;
        ASSERT_TRUE(fixture.Initialize().IsOk());
        dgui::Runtime runtime;
        auto assets = std::array{kAssets[0], kAssets[0]};
        assets[0].childCount = 1;
        assets[1].stableId = "material.pipe";
        assets[1].parentStableId = assets[0].stableId;
        asset_browser::Model model{.folders = std::span{kFolders}.first(1),
                                   .assets = assets,
                                   .currentFolderId = "content"};
        for (int step = 0; step < 4; ++step) {
            dgui::test::QueueMousePosition(test.x, test.y);
            dgui::test::QueuePrimaryMouseButton(step == 2);
            auto drawn =
                DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, {}, {}, &model);
            ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
            if (step != 3)
                continue;
            ASSERT_EQ(drawn.Unwrap().intents.size(), 1U);
            const auto& intent = drawn.Unwrap().intents.front();
            if (test.asset && test.arrow) {
                const auto* expanded = std::get_if<asset_browser::SetAssetExpandedIntent>(&intent);
                ASSERT_NE(expanded, nullptr);
                EXPECT_EQ(expanded->stableId, "mesh.pipe");
                EXPECT_TRUE(expanded->expanded);
            } else if (test.asset) {
                const auto* selected = std::get_if<asset_browser::SelectAssetIntent>(&intent);
                ASSERT_NE(selected, nullptr);
                EXPECT_EQ(selected->stableId, "mesh.pipe");
            } else if (test.arrow) {
                const auto* expanded = std::get_if<asset_browser::SetFolderExpandedIntent>(&intent);
                ASSERT_NE(expanded, nullptr);
                EXPECT_EQ(expanded->stableId, "content");
                EXPECT_FALSE(expanded->expanded);
            } else {
                const auto* navigated = std::get_if<asset_browser::NavigateFolderIntent>(&intent);
                ASSERT_NE(navigated, nullptr);
                EXPECT_EQ(navigated->stableId, "content");
            }
        }
    }
}

TEST(EditorAssetBrowserSurfaceInteraction, ScrolledGridAndListDoNotHitThroughContentHeader) {
    for (const auto mode : {asset_browser::ViewMode::Grid, asset_browser::ViewMode::List}) {
        SCOPED_TRACE(static_cast<int>(mode));
        dgui::test::ImGuiContextGuard guard(1024, 420);
        AssetBrowserFixture fixture;
        ASSERT_TRUE(fixture.Initialize().IsOk());
        dgui::Runtime runtime;
        std::array<std::string, 40> ids;
        std::array<asset_browser::AssetModel, 40> assets;
        for (std::size_t index = 0; index < assets.size(); ++index) {
            ids[index] = "mesh." + std::to_string(index);
            assets[index] = kAssets[0];
            assets[index].stableId = ids[index];
        }
        const asset_browser::Model model{.folders = std::span{kFolders}.first(1),
                                         .assets = assets,
                                         .currentFolderId = "content",
                                         .viewMode = mode};
        const bool grid = mode == asset_browser::ViewMode::Grid;
        for (int step = 0; step < 4; ++step) {
            dgui::test::QueueMousePosition(320, grid ? 60.0F : 86.0F);
            dgui::test::QueuePrimaryMouseButton(step == 2);
            auto drawn = DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1,
                                          {.contentScroll = grid ? 40.0F : 12.0F}, {}, &model);
            ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
            EXPECT_TRUE(drawn.Unwrap().intents.empty());
            if (step == 1)
                EXPECT_EQ(GImGui->HoveredId, 0U);
            if (step == 2) {
                // Clicking empty window space may capture its move handle, never a card/row.
                EXPECT_EQ(GImGui->ActiveId, ImGui::FindWindowByName("asset-browser")->MoveId);
            }
        }
    }
}

TEST(EditorAssetBrowserSurfaceInteraction, SourceTreeRenameUsesSourcesPresentation) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    constexpr std::array treeAssets{
        asset_browser::AssetModel{
            .stableId = "asset:hub",
            .parentFolderId = "content",
            .label = "hub",
            .type = "Static Mesh",
            .extension = ".ductmesh",
            .sourceAvailable = true,
            .icon = duct::ui_theme::EditorIconRole::EditorMesh,
            .preview = asset_browser::PreviewKind::Mesh,
        },
    };
    asset_browser::Model model{
        .folders = kFolders, .assets = treeAssets, .currentFolderId = "content"};
    asset_browser::Capabilities capabilities{.beginRename = true};
    asset_browser::UiState uiState;
    auto draw = [&] {
        auto result = DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, uiState,
                                       capabilities, &model);
        if (result.IsOk()) {
            AbsorbAssetBrowserUiIntents(result.Unwrap(), uiState);
        }
        return result;
    };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(60.0F, 105.0F);
    ASSERT_TRUE(draw().IsOk());
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    auto clicked = draw();
    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    bool selected = false;
    for (const auto& intent : clicked.Unwrap().intents) {
        if (const auto* asset = std::get_if<asset_browser::SelectAssetIntent>(&intent)) {
            EXPECT_EQ(asset->stableId, "asset:hub");
            selected = true;
            model.selectedAssetId = asset->stableId;
        }
    }
    ASSERT_TRUE(selected);
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    ASSERT_TRUE(draw().IsOk());
    ASSERT_TRUE(draw().IsOk());
    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    const float rowHeight = (popup->DC.CursorMaxPos.y - popup->DC.CursorStartPos.y) / 4.0F;
    const float x = (popup->WorkRect.Min.x + popup->WorkRect.Max.x) * 0.5F;
    const float y = popup->DC.CursorStartPos.y + rowHeight * 1.5F;
    dgui::test::QueueMousePosition(x, y);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    auto renamed = draw();
    ASSERT_TRUE(renamed.IsOk()) << renamed.GetError().Message();
    bool began = false;
    for (const auto& intent : renamed.Unwrap().intents) {
        if (const auto* rename = std::get_if<asset_browser::BeginRenameIntent>(&intent)) {
            EXPECT_EQ(rename->stableId, "asset:hub");
            EXPECT_EQ(rename->presentation, asset_browser::RenamePresentation::Sources);
            began = true;
        }
    }
    EXPECT_TRUE(began);
}

TEST(EditorAssetBrowserSurfaceInteraction, ReadyThumbnailUsesItsUvAndAspectRatio) {
    for (const float ratio : {1.0F, 4.0F}) {
        dgui::test::ImGuiContextGuard guard(1024, 420);
        AssetBrowserFixture fixture;
        ASSERT_TRUE(fixture.Initialize().IsOk());
        dgui::Runtime runtime;
        auto assets = kAssets;
        const duct::ui_runtime::UiTextureHandle texture{314, 1};
        assets[0].preview = asset_browser::PreviewKind::Texture;
        assets[0].thumbnail = {.texture = texture,
                               .uv = {.25F, .5F, .75F, 1.0F},
                               .aspectRatio = ratio,
                               .state = asset_browser::ThumbnailState::Ready};
        const asset_browser::Model model{
            .folders = kFolders, .assets = assets, .currentFolderId = "content"};
        auto result = DrawAssetBrowser(runtime, fixture, {{10, 10}, {500, 400}}, 1.0F,
                                       {.sourcesOpen = false}, {}, &model);
        ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
        const auto* window = ImGui::FindWindowByName("asset-browser");
        ASSERT_NE(window, nullptr);
        const auto& list = *window->DrawList;
        bool found = false;
        for (const auto& command : list.CmdBuffer) {
            if (command.GetTexID() != static_cast<ImTextureID>(texture.Pack()))
                continue;
            ASSERT_EQ(command.ElemCount, 6U);
            const auto& a = list.VtxBuffer[list.IdxBuffer[command.IdxOffset] + command.VtxOffset];
            const auto& c =
                list.VtxBuffer[list.IdxBuffer[command.IdxOffset + 2] + command.VtxOffset];
            // A square image fills both dimensions; a wide image keeps its ratio.
            EXPECT_FLOAT_EQ(c.pos.x - a.pos.x, 100.0F);
            EXPECT_FLOAT_EQ(c.pos.y - a.pos.y, 100.0F / ratio);
            EXPECT_FLOAT_EQ(a.uv.x, .25F);
            EXPECT_FLOAT_EQ(a.uv.y, .5F);
            EXPECT_FLOAT_EQ(c.uv.x, .75F);
            EXPECT_FLOAT_EQ(c.uv.y, 1.0F);
            found = true;
        }
        EXPECT_TRUE(found);
    }
}

TEST(EditorAssetBrowserSurfaceInteraction, ReportsOnlyOnscreenGridCards) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    std::array<std::string, 20> ids;
    std::array<asset_browser::AssetModel, 20> assets;
    for (std::size_t i = 0; i < assets.size(); ++i) {
        ids[i] = "texture." + std::to_string(i);
        assets[i] = kAssets[0];
        assets[i].stableId = ids[i];
        assets[i].label = ids[i];
        assets[i].parentFolderId = "meshes";
        assets[i].preview = asset_browser::PreviewKind::Texture;
    }
    const asset_browser::Model model{
        .folders = kFolders, .assets = assets, .currentFolderId = "meshes"};
    auto first = DrawAssetBrowser(runtime, fixture, {{10, 10}, {310, 240}}, 1.0F,
                                  {.sourcesOpen = false}, {}, &model);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    ASSERT_GT(first.Unwrap().visibleAssetIds.size(), 0U);
    EXPECT_LT(first.Unwrap().visibleAssetIds.size(), assets.size());
    const auto firstId = first.Unwrap().visibleAssetIds.front();
    auto scrolled = DrawAssetBrowser(runtime, fixture, {{10, 10}, {310, 240}}, 1.0F,
                                     {.contentScroll = 10000, .sourcesOpen = false}, {}, &model);
    ASSERT_TRUE(scrolled.IsOk()) << scrolled.GetError().Message();
    const auto& visible = scrolled.Unwrap().visibleAssetIds;
    EXPECT_GT(visible.size(), 0U);
    EXPECT_EQ(std::find(visible.begin(), visible.end(), firstId), visible.end());
}

TEST(EditorAssetBrowserSurfaceInteraction, GridDrawsExpandedChildCardsOnIdleAll) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    constexpr std::array assets{
        asset_browser::AssetModel{
            .stableId = "mesh.helmet",
            .parentFolderId = "meshes",
            .label = "Qparent",
            .type = "Static Mesh",
            .extension = ".glb",
            .childCount = 2,
            .expanded = true,
            .icon = duct::ui_theme::EditorIconRole::EditorMesh,
            .preview = asset_browser::PreviewKind::Mesh,
        },
        asset_browser::AssetModel{
            .stableId = "material.helmet",
            .parentStableId = "mesh.helmet",
            .parentFolderId = "meshes",
            .label = "Xmaterial",
            .type = "Material",
            .extension = ".ductmat",
            .icon = duct::ui_theme::EditorIconRole::EditorMaterial,
            .preview = asset_browser::PreviewKind::Material,
        },
        asset_browser::AssetModel{
            .stableId = "texture.helmet",
            .parentStableId = "mesh.helmet",
            .parentFolderId = "meshes",
            .label = "Ztexture",
            .type = "Texture",
            .extension = ".png",
            .icon = duct::ui_theme::EditorIconRole::EditorTexture,
            .preview = asset_browser::PreviewKind::Texture,
        },
    };
    asset_browser::Model model{.folders = kFolders, .assets = assets, .currentFolderId = "meshes"};
    ASSERT_TRUE(DrawAssetBrowser(runtime, fixture, {{10, 10}, {310, 410}}, 1.0F,
                                 {.sourcesOpen = false}, {}, &model)
                    .IsOk());
    const auto parent =
        dgui::test::FindWindowGlyphRect("asset-browser", 'Q', fixture.fonts.body.sizePx);
    const auto material =
        dgui::test::FindWindowGlyphRect("asset-browser", 'X', fixture.fonts.body.sizePx);
    const auto texture =
        dgui::test::FindWindowGlyphRect("asset-browser", 'Z', fixture.fonts.body.sizePx);
    ASSERT_TRUE(parent.has_value());
    ASSERT_TRUE(material.has_value());
    ASSERT_TRUE(texture.has_value());
    EXPECT_NEAR(material->min.x - parent->min.x, 118.0F, 1.0F);
    EXPECT_NEAR(material->min.y, parent->min.y, 1.0F);
    EXPECT_NEAR(texture->min.x, parent->min.x, 1.0F);
    EXPECT_NEAR(texture->min.y - parent->min.y, 154.0F, 1.0F);
}

TEST(EditorAssetBrowserSurfaceInteraction, RightClickUnselectedAssetKeepsTargetPopupOpen) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    auto initialized = fixture.Initialize();
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    dgui::Runtime runtime;
    std::array assets{kAssets[0], kAssets[0]};
    assets[0].stableId = "asset.a";
    assets[0].label = "A";
    assets[1].stableId = "asset.b";
    assets[1].label = "B";
    asset_browser::Model model{.folders = kFolders,
                               .assets = assets,
                               .currentFolderId = "meshes",
                               .selectedAssetId = "asset.a"};
    for (auto& asset : assets) {
        asset.parentFolderId = "meshes";
    }
    asset_browser::UiState uiState;
    auto draw = [&] {
        auto result =
            DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, uiState, {}, &model);
        if (result.IsOk()) {
            AbsorbAssetBrowserUiIntents(result.Unwrap(), uiState);
            for (const auto& intent : result.Unwrap().intents) {
                if (const auto* selection =
                        std::get_if<asset_browser::SelectAssetIntent>(&intent)) {
                    model.selectedAssetId = assets[1].stableId;
                    EXPECT_EQ(selection->stableId, "asset.b");
                }
            }
        }
        return result;
    };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(450, 150);
    ASSERT_TRUE(draw().IsOk());
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    auto clicked = draw();
    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    EXPECT_EQ(model.selectedAssetId, "asset.b");
    EXPECT_EQ(uiState.contextMenu.targetId, "asset.b");
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    ASSERT_TRUE(draw().IsOk());
    ASSERT_TRUE(draw().IsOk());
    EXPECT_EQ(uiState.contextMenu.kind, asset_browser::ContextMenuKind::Asset);
    EXPECT_EQ(uiState.contextMenu.targetId, "asset.b");
    EXPECT_FALSE(GImGui->OpenPopupStack.empty());
}

TEST(EditorAssetBrowserSurfaceInteraction, SourcesRenameRemainsEditableWhenTreeItemIsHidden) {
    for (const bool folder : {false, true}) {
        for (const bool closeSources : {false, true}) {
            SCOPED_TRACE(folder ? "folder" : "asset");
            SCOPED_TRACE(closeSources ? "Sources closed" : "parent collapsed");
            dgui::test::ImGuiContextGuard guard(1024, 420);
            AssetBrowserFixture fixture;
            auto initialized = fixture.Initialize();
            ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
            dgui::Runtime runtime;
            auto folders = kFolders;
            asset_browser::Model model{
                .folders = folders,
                .assets = kAssets,
                .currentFolderId = "content",
                .editingItemId = folder ? "meshes" : "mesh.pipe",
                .editingItemName = "draft",
                .editingItemFocus = true,
                .editingItemPresentation = asset_browser::RenamePresentation::Sources,
            };
            asset_browser::UiState uiState;
            auto draw = [&] {
                return DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, uiState, {},
                                        &model);
            };
            ASSERT_TRUE(draw().IsOk());
            ASSERT_TRUE(draw().IsOk());
            if (closeSources) {
                uiState.sourcesOpen = false;
            } else {
                folders[0].expanded = false;
            }
            ASSERT_TRUE(draw().IsOk());
            ASSERT_TRUE(draw().IsOk());
            ImGui::GetIO().AddInputCharactersUTF8("x");
            auto edited = draw();
            ASSERT_TRUE(edited.IsOk()) << edited.GetError().Message();
            EXPECT_EQ(std::ranges::count_if(
                          edited.Unwrap().intents,
                          [](const auto& intent) {
                              const auto* draft =
                                  std::get_if<asset_browser::SetRenameDraftIntent>(&intent);
                              return draft != nullptr && draft->name == "x";
                          }),
                      1)
                << "the visible presentation must draw an editable native TextInput";
        }
    }
}

TEST(EditorAssetBrowserSurfaceContract, ExpandedGridCardsReserveScrollbarGutter) {
    for (const float scale : {1.0F, 1.25F}) {
        SCOPED_TRACE(scale);
        dgui::test::ImGuiContextGuard guard(1024, 420);
        AssetBrowserFixture fixture;
        auto initialized = fixture.Initialize(scale);
        ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
        dgui::Runtime runtime;
        std::array<asset_browser::AssetModel, 13> assets;
        assets.fill(kAssets[0]);
        assets[0].stableId = "parent";
        assets[0].childCount = 12;
        assets[0].expanded = true;
        std::array<std::string, 12> childIds;
        for (std::size_t index = 1; index < assets.size(); ++index) {
            childIds[index - 1] = "child." + std::to_string(index);
            assets[index].stableId = childIds[index - 1];
            assets[index].parentStableId = "parent";
        }
        asset_browser::Model model{
            .folders = kFolders, .assets = assets, .currentFolderId = "meshes"};
        for (auto& asset : assets) {
            asset.parentFolderId = "meshes";
        }
        const dgui::Rect rect{{10, 10}, {1000, 10 + 230 * scale}};
        auto drawn =
            DrawAssetBrowser(runtime, fixture, rect, scale, {.sourcesOpen = false}, {}, &model);
        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        const auto background = dgui::PackColor(
            fixture.theme.Current()
                ->colors[static_cast<std::size_t>(ui_theme::ColorRole::SurfaceInset)]);
        const auto* browser = ImGui::FindWindowByName("asset-browser");
        ASSERT_NE(browser, nullptr);
        float left = 2000;
        float right = 0;
        for (const auto& vertex : browser->DrawList->VtxBuffer) {
            if (vertex.col == background && vertex.pos.x >= 980 &&
                vertex.pos.y >= 10 + 54 * scale) {
                left = std::min(left, vertex.pos.x);
                right = std::max(right, vertex.pos.x);
            }
        }
        ASSERT_GT(right, left) << "overflow must draw the scrollbar gutter";
        EXPECT_FLOAT_EQ(right - left, 10 * scale);
        EXPECT_LE(right, rect.max.x);
    }
}

} // namespace duct::editor::test

namespace duct::editor::test {
TEST(EditorAssetBrowserSurfaceInteraction, BakedReflectionUsesLogicalLocationInBothLayouts) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    const std::array assets{
        asset_browser::AssetModel{.stableId = "scene.room",
                                  .parentFolderId = "content",
                                  .label = "Room",
                                  .type = "Scene",
                                  .extension = ".ductscene",
                                  .childCount = 1,
                                  .expanded = true,
                                  .icon = ui_theme::EditorIconRole::EditorSceneRoot,
                                  .preview = asset_browser::PreviewKind::Scene},
        asset_browser::AssetModel{.stableId = "asset.internal-id",
                                  .parentStableId = "scene.room",
                                  .parentFolderId = "content",
                                  .label = "JProbe",
                                  .type = "Baked Reflection",
                                  .extension = ".ductbake",
                                  .sourcePath = "Content/ZZZZ/internal-identity.ductbake",
                                  .displayLocation = "Room / Probe",
                                  .sceneOwnedName = true,
                                  .sourceAvailable = true,
                                  .icon = ui_theme::EditorIconRole::EditorReflectionProbe,
                                  .preview = asset_browser::PreviewKind::Generic}};
    asset_browser::Model model{.folders = kFolders,
                               .assets = assets,
                               .currentFolderId = "content",
                               .selectedAssetId = "asset.internal-id"};
    for (const auto mode : {asset_browser::ViewMode::Grid, asset_browser::ViewMode::List}) {
        SCOPED_TRACE(static_cast<int>(mode));
        model.viewMode = mode;
        auto draw = [&] {
            return DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1,
                                    {.sourcesOpen = false}, {}, &model);
        };
        ASSERT_TRUE(draw().IsOk());
        // The old raw-source header would draw a Z; neither the card nor header should expose it.
        EXPECT_FALSE(
            dgui::test::FindWindowGlyphRect("asset-browser", 'Z', fixture.fonts.body.sizePx)
                .has_value());
        const auto name =
            dgui::test::FindWindowGlyphRect("asset-browser", 'J', fixture.fonts.body.sizePx);
        ASSERT_TRUE(name.has_value());
        EXPECT_FALSE(asset_browser::AssetAllowsInlineRename(assets[1]));
        const auto pointerX = (name->min.x + name->max.x) * 0.5F;
        const auto pointerY = (name->min.y + name->max.y) * 0.5F;
        dgui::test::QueueMousePosition(pointerX, pointerY);
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueuePrimaryMouseButton(true);
        auto pressed = draw();
        ASSERT_TRUE(pressed.IsOk());
        dgui::test::QueuePrimaryMouseButton(false);
        auto released = draw();
        ASSERT_TRUE(released.IsOk());
        const auto selected = [](const auto& result) {
            return std::ranges::any_of(result.intents, [](const auto& intent) {
                const auto* selection = std::get_if<asset_browser::SelectAssetIntent>(&intent);
                return selection && selection->stableId == "asset.internal-id";
            });
        };
        EXPECT_TRUE(selected(pressed.Unwrap()) || selected(released.Unwrap()))
            << "label center: (" << pointerX << ", " << pointerY << ")";
    }
}

} // namespace duct::editor::test
