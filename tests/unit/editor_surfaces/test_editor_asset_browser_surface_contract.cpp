#include "engine/ui/dgui/dgui_color.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_surfaces/editor_asset_browser_surface.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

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
    duct::editor::EditorAssetBrowserFolderModel{
        .stableId = "content",
        .label = "Content",
        .expandable = true,
        .expanded = true,
    },
    duct::editor::EditorAssetBrowserFolderModel{
        .stableId = "meshes",
        .label = "Meshes",
        .parentIndex = 0,
        .depth = 1,
    },
};

constexpr std::array kAssets{
    duct::editor::EditorAssetBrowserAssetModel{
        .stableId = "mesh.pipe",
        .label = "SM_Pipe",
        .type = "Static Mesh",
        .extension = ".mesh",
        .size = "1 MB",
        .modified = "Today",
        .icon = duct::ui_theme::EditorIconRole::EditorMesh,
        .preview = duct::editor::EditorAssetBrowserPreviewKind::Mesh,
    },
};

constexpr auto MakeGeneratedTestAtlases() {
    std::array<duct::ui_runtime::UiIconAtlasDesc,
               duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t index = 0; index < atlases.size(); ++index) {
        const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[index];
        atlases[index] = duct::ui_runtime::UiIconAtlasDesc{
            .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x0000000200000001ULL + index),
            .width = layout.width,
            .height = layout.height,
        };
    }
    return atlases;
}

inline constexpr auto kGeneratedTestAtlases = MakeGeneratedTestAtlases();

class TestFontResolver final : public duct::ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<duct::ui_theme::UiFontBinding> override {
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok({
            .handle = {.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

struct AssetBrowserFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;
    duct::editor::EditorAssetBrowserFonts fonts;

    explicit AssetBrowserFixture(float userScale = 1.0F) {
        TestFontResolver resolver;
        auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
        EXPECT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens =
            duct::ui_theme::ResolveThemeTokens(source.Unwrap(), resolver, userScale, 1.0F);
        EXPECT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
        EXPECT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());
        EXPECT_TRUE(icons
                        .ApplyAtlases(kGeneratedTestAtlases,
                                      duct::ui_runtime::GeneratedEditorIconManifest())
                        .IsOk());
        const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        };
        duct::ui_runtime::UiTexturePolicyDesc policy{};
        policy.availability = &availability;
        policy.availabilityCount = 1;
        EXPECT_TRUE(texturePolicy.Initialize(policy).IsOk());
        ui = {.theme = &theme, .icons = &icons, .texturePolicy = &texturePolicy};
        const auto* current = theme.Current();
        EXPECT_NE(current, nullptr);
        fonts = {
            .body = current->fonts[static_cast<std::size_t>(duct::ui_theme::UiFontRole::Body)],
            .annotation =
                current->fonts[static_cast<std::size_t>(duct::ui_theme::UiFontRole::Annotation)],
        };
    }
};

[[nodiscard]] auto
DrawAssetBrowser(duct::dgui::DguiRuntime& runtime, AssetBrowserFixture& fixture,
                 duct::dgui::DguiRect rect = {.min = {.x = 10.0F, .y = 10.0F},
                                              .max = {.x = 1000.0F, .y = 400.0F}},
                 float uiScale = 1.0F, const duct::editor::EditorAssetBrowserUiState& uiState = {},
                 const duct::editor::EditorAssetBrowserCapabilities& capabilities = {},
                 const duct::editor::EditorAssetBrowserModel* modelOverride = nullptr,
                 std::optional<duct::dgui::DguiDragDropPayload>* delivery = nullptr)
    -> duct::Result<duct::editor::EditorAssetBrowserResult> {
    duct::dgui::test::ImGuiWindowScope window{"asset-browser", 1024.0F, 420.0F};
    auto ui = fixture.ui;
    auto scaleEnvironment = duct::ui_runtime::MakeUiScaleEnvironment(1.0F, uiScale);
    if (scaleEnvironment.IsErr()) {
        return duct::Result<duct::editor::EditorAssetBrowserResult>::Err(
            std::move(scaleEnvironment).TakeError());
    }
    ui.scale = scaleEnvironment.Unwrap();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor::EditorAssetBrowserResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor::EditorAssetBrowserResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto input = duct::dgui::QueryInputState(frame.Context());
    if (input.IsErr()) {
        return duct::Result<duct::editor::EditorAssetBrowserResult>::Err(
            std::move(input).TakeError());
    }
    duct::editor::EditorAssetBrowserModel model{
        .folders = kFolders,
        .assets = kAssets,
        .currentFolderId = "content",
        .selectedAssetId = "mesh.pipe",
    };
    if (modelOverride != nullptr) {
        model = *modelOverride;
    }
    auto result = duct::editor::DrawEditorAssetBrowser(canvas, frame.Context(),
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
                                                                  .materialBase = 0xFF181818U,
                                                                  .materialMid = 0xFF383838U,
                                                                  .materialHighlight = 0xFF707070U,
                                                                  .textureNeutral = 0xFF403830U},
                                                        .capabilities = capabilities,
                                                        .input = input.Unwrap()});
    if (delivery) {
        auto accepted =
            canvas.AcceptDragDrop({"scene.asset.drop"}, {{750.0F, 200.0F}, {950.0F, 350.0F}},
                                  duct::editor::kEditorAssetDragPayloadType);
        if (accepted.IsErr())
            return duct::Result<duct::editor::EditorAssetBrowserResult>::Err(
                std::move(accepted).TakeError());
        *delivery = std::move(accepted).Unwrap();
    }
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor::EditorAssetBrowserResult>::Err(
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

[[nodiscard]] auto AddMenuPopupOpen() noexcept -> bool {
    return GImGui != nullptr && GImGui->OpenPopupStack.Size > 0;
}

[[nodiscard]] auto OpenAddCommandMenu(duct::dgui::DguiRuntime& runtime,
                                      AssetBrowserFixture& fixture) -> bool {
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
    EditorAssetBrowserResult result{
        .intents =
            {
                EditorNavigateAssetBrowserFolderIntent{.stableId = "meshes"},
                EditorSetAssetBrowserSearchIntent{.search = "pipe"},
                EditorSelectAssetBrowserAssetIntent{.stableId = "mesh.pipe"},
                EditorSetAssetBrowserOpenMenuIntent{.menu = EditorAssetBrowserMenu::Filter},
            },
    };

    ASSERT_EQ(result.intents.size(), 4U);
    const auto* folder =
        std::get_if<EditorNavigateAssetBrowserFolderIntent>(&result.intents.front());
    ASSERT_NE(folder, nullptr);
    EXPECT_EQ(folder->stableId, "meshes");
    EXPECT_TRUE(std::holds_alternative<EditorSetAssetBrowserSearchIntent>(result.intents[1]));
    EXPECT_TRUE(std::holds_alternative<EditorSelectAssetBrowserAssetIntent>(result.intents[2]));
    EXPECT_TRUE(std::holds_alternative<EditorSetAssetBrowserOpenMenuIntent>(result.intents[3]));
}

TEST(EditorAssetBrowserSurfaceContract, DrawsThroughDguiWithoutOwningSessionState) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    dgui::DguiRuntime runtime;

    auto drawn = DrawAssetBrowser(runtime, fixture);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(drawn.Unwrap().intents.empty());
}

TEST(EditorAssetBrowserSurfaceContract, GridDrawsEveryPreviewKind) {
    constexpr std::array kKinds{
        std::pair{EditorAssetBrowserPreviewKind::Mesh, duct::ui_theme::EditorIconRole::EditorMesh},
        std::pair{EditorAssetBrowserPreviewKind::Prefab,
                  duct::ui_theme::EditorIconRole::EditorObject},
        std::pair{EditorAssetBrowserPreviewKind::Material,
                  duct::ui_theme::EditorIconRole::EditorMaterialTool},
        std::pair{EditorAssetBrowserPreviewKind::Texture,
                  duct::ui_theme::EditorIconRole::EditorTexture},
        std::pair{EditorAssetBrowserPreviewKind::Scene, duct::ui_theme::EditorIconRole::EditorScene},
        std::pair{EditorAssetBrowserPreviewKind::Generic,
                  duct::ui_theme::EditorIconRole::EditorObject},
    };
    for (const auto& [preview, icon] : kKinds) {
        dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
        AssetBrowserFixture fixture;
        dgui::DguiRuntime runtime;
        const std::array assets{
            EditorAssetBrowserAssetModel{
                .stableId = "asset.preview",
                .label = "Preview",
                .type = "File",
                .extension = ".bin",
                .icon = icon,
                .preview = preview,
            },
        };
        EditorAssetBrowserModel model{
            .folders = kFolders, .assets = assets, .currentFolderId = "content"};
        auto drawn = DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1.0F, {}, {},
                                      &model);
        ASSERT_TRUE(drawn.IsOk()) << "preview=" << static_cast<int>(preview) << " "
                                  << drawn.GetError().Message();
    }
}

TEST(EditorAssetBrowserSurfaceInteraction, TreeRightClickSucceedsWhenSceneCardIsVisible) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    dgui::DguiRuntime runtime;
    const std::array assets{
        EditorAssetBrowserAssetModel{
            .stableId = "asset:main",
            .label = "Main",
            .type = "Scene",
            .extension = ".ductscene",
            .icon = duct::ui_theme::EditorIconRole::EditorScene,
            .preview = EditorAssetBrowserPreviewKind::Scene,
        },
    };
    EditorAssetBrowserModel model{
        .folders = kFolders, .assets = assets, .currentFolderId = "content"};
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
    AssetBrowserFixture fixture(1.5F);
    dgui::DguiRuntime runtime;

    auto drawn = DrawAssetBrowser(
        runtime, fixture, {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 1000.0F, .y = 90.0F}},
        1.5F);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(drawn.Unwrap().intents.empty());
}

TEST(EditorAssetBrowserSurfaceInteraction, ReturnsStableFolderNavigationIntent) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    dgui::DguiRuntime runtime;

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
        std::get_if<EditorNavigateAssetBrowserFolderIntent>(&released.Unwrap().intents.front());
    ASSERT_NE(folder, nullptr);
    EXPECT_EQ(folder->stableId, "content");
}

TEST(EditorAssetBrowserSurfaceInteraction, TreeRightClickSelectsFolderWithoutNavigating) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    dgui::DguiRuntime runtime;
    EditorAssetBrowserCapabilities capabilities{.createFolder = true};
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
        if (const auto* folder = std::get_if<EditorSelectAssetBrowserFolderIntent>(&intent)) {
            EXPECT_EQ(folder->stableId, "content");
            selected = true;
        }
        navigated |= std::holds_alternative<EditorNavigateAssetBrowserFolderIntent>(intent);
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
    dgui::DguiRuntime runtime;
    EditorAssetBrowserCapabilities capabilities{.trashAssets = true, .createFolder = true};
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
        EXPECT_FALSE(std::holds_alternative<EditorTrashAssetBrowserFolderIntent>(intent));
}

TEST(EditorAssetBrowserSurfaceInteraction, RefreshEmitsOneActionAndHonorsAvailability) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    dgui::DguiRuntime runtime;
    const duct::dgui::DguiRect rect{.min = {.x = 10.0F, .y = 10.0F},
                                    .max = {.x = 1000.0F, .y = 400.0F}};
    duct::editor::EditorAssetBrowserCapabilities capabilities{.refresh = true};
    ASSERT_TRUE(DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, capabilities).IsOk());
    const auto toolbar = ComputeEditorAssetBrowserToolbarLayout(
        {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 1000.0F, .y = 39.0F}},
        duct::test::MakeUiLayoutScale());
    ASSERT_TRUE(toolbar.IsOk()) << toolbar.GetError().Message();
    const float refreshX = toolbar.Unwrap().search.min.x - 20.0F;
    dgui::test::QueueMousePosition(refreshX, 25.0F);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, capabilities).IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    auto released = DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, capabilities);
    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
    ASSERT_EQ(released.Unwrap().intents.size(), 1U);
    const auto* action =
        std::get_if<EditorRequestAssetBrowserActionIntent>(&released.Unwrap().intents.front());
    ASSERT_NE(action, nullptr);
    EXPECT_EQ(action->action, EditorAssetBrowserAction::Refresh);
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
    dgui::DguiRuntime runtime;

    std::vector<std::string> folderIds;
    std::vector<std::string> folderLabels;
    std::vector<duct::editor::EditorAssetBrowserFolderModel> folders;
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
    std::vector<duct::editor::EditorAssetBrowserAssetModel> assets;
    assetIds.reserve(12);
    assetLabels.reserve(12);
    assets.reserve(12);
    for (std::size_t index = 0; index < 12; ++index) {
        assetIds.push_back("overflow.asset." + std::to_string(index));
        assetLabels.push_back("Asset " + std::to_string(index));
        assets.push_back({.stableId = assetIds.back(),
                          .label = assetLabels.back(),
                          .type = "Static Mesh",
                          .extension = ".mesh",
                          .size = "1 MB",
                          .modified = "Today"});
    }
    duct::editor::EditorAssetBrowserModel model{
        .folders = folders,
        .assets = assets,
        .currentFolderId = folderIds.front(),
        .viewMode = duct::editor::EditorAssetBrowserViewMode::List,
    };
    const duct::dgui::DguiRect rect{.min = {.x = 10.0F, .y = 10.0F},
                                    .max = {.x = 1000.0F, .y = 230.0F}};

    dgui::test::QueueMousePosition(235.0F, 70.0F);
    ASSERT_TRUE(DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, {}, &model).IsOk());
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, {}, &model).IsOk());
    dgui::test::QueueMousePosition(235.0F, 100.0F);
    auto sourceDragged = DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, {}, &model);

    ASSERT_TRUE(sourceDragged.IsOk()) << sourceDragged.GetError().Message();
    ASSERT_EQ(sourceDragged.Unwrap().intents.size(), 1U);
    const auto* sourceIntent = std::get_if<EditorSetAssetBrowserSourceScrollIntent>(
        &sourceDragged.Unwrap().intents.front());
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
    const auto* contentIntent = std::get_if<EditorSetAssetBrowserContentScrollIntent>(
        &contentDragged.Unwrap().intents.front());
    ASSERT_NE(contentIntent, nullptr);
    EXPECT_TRUE(std::isfinite(contentIntent->offset));
    EXPECT_GT(contentIntent->offset, 0.0F);
}

TEST(EditorAssetBrowserSurfaceInteraction, AddTriggerOpensCommandMenuPopupWithoutIntents) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    dgui::DguiRuntime runtime;

    ASSERT_TRUE(OpenAddCommandMenu(runtime, fixture));
    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr) << "Add trigger should open the command menu popup";
    EXPECT_GT(popup->DC.CursorMaxPos.y, popup->DC.CursorStartPos.y);
}

TEST(EditorAssetBrowserSurfaceInteraction, AddTriggerToggleClosesOpenPopupWithoutReopening) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    dgui::DguiRuntime runtime;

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
    dgui::DguiRuntime runtime;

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
        std::get_if<EditorNewAssetBrowserFolderIntent>(&committed.Unwrap().intents.front());
    ASSERT_NE(created, nullptr) << "Add menu must commit a New Folder intent";
    EXPECT_EQ(created->parentFolderId, "content");

    auto following = DrawAssetBrowser(runtime, fixture);
    ASSERT_TRUE(following.IsOk()) << following.GetError().Message();
    EXPECT_TRUE(following.Unwrap().intents.empty()) << "commit must fire exactly once";
}

TEST(EditorAssetBrowserSurfaceInteraction, AddMenuExposesTwoLiveCommandsAndImport) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    dgui::DguiRuntime runtime;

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
        std::get_if<EditorRequestAssetBrowserActionIntent>(&committed.Unwrap().intents.front());
    ASSERT_NE(action, nullptr);
    EXPECT_EQ(action->action, EditorAssetBrowserAction::Import);
}

TEST(EditorAssetBrowserSurfaceInteraction, FilterMenuSelectsScene) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    dgui::DguiRuntime runtime;
    EditorAssetBrowserUiState filterOpen;
    filterOpen.openMenu = EditorAssetBrowserMenu::Filter;
    const duct::dgui::DguiRect rect{.min = {.x = 10.0F, .y = 10.0F},
                                    .max = {.x = 1000.0F, .y = 400.0F}};
    EditorAssetBrowserModel model{
        .folders = kFolders,
        .currentFolderId = "meshes",
    };
    auto draw = [&] {
        return DrawAssetBrowser(runtime, fixture, rect, 1.0F, filterOpen, {}, &model);
    };
    ASSERT_TRUE(draw().IsOk());
    const auto toolbar = ComputeEditorAssetBrowserToolbarLayout(
        {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 1000.0F, .y = 39.0F}},
        duct::test::MakeUiLayoutScale());
    ASSERT_TRUE(toolbar.IsOk()) << toolbar.GetError().Message();
    const auto& filter = toolbar.Unwrap().filter;
    const float itemX = filter.min.x + 60.0F;
    const float itemY = 39.0F + 2.0F + 3.0F + 23.0F * 2.0F + 11.5F;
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
        if (const auto* filterIntent = std::get_if<EditorSetAssetBrowserFilterIntent>(&intent)) {
            selectedScene = filterIntent->filter == EditorAssetBrowserFilter::Scene;
        }
    }
    EXPECT_TRUE(selectedScene) << "intents=" << committed.Unwrap().intents.size() << " click=("
                               << itemX << ", " << itemY << ") filter=[" << filter.min.x << ", "
                               << filter.min.y << "]";
}

TEST(EditorAssetBrowserSurfaceContract, ContentHeaderOmitsGroupCaption) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    dgui::DguiRuntime runtime;
    ASSERT_TRUE(DrawAssetBrowser(runtime, fixture).IsOk());
    for (const auto* window : GImGui->Windows) {
        const std::string_view name = window->Name;
        EXPECT_EQ(name.find("Group"), std::string_view::npos) << name;
        EXPECT_EQ(name.find("group"), std::string_view::npos) << name;
    }
}

TEST(EditorAssetBrowserSurfaceInteraction, AddTriggerClosesFilterMenuBeforeOpeningPopup) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    dgui::DguiRuntime runtime;
    EditorAssetBrowserUiState filterOpen;
    filterOpen.openMenu = EditorAssetBrowserMenu::Filter;

    ASSERT_TRUE(
        DrawAssetBrowser(runtime, fixture,
                         {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 1000.0F, .y = 400.0F}},
                         1.0F, filterOpen)
            .IsOk());
    dgui::test::QueueMousePosition(44.0F, 25.0F);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(
        DrawAssetBrowser(runtime, fixture,
                         {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 1000.0F, .y = 400.0F}},
                         1.0F, filterOpen)
            .IsOk());
    dgui::test::QueueMousePosition(44.0F, 25.0F);
    dgui::test::QueuePrimaryMouseButton(false);
    auto released = DrawAssetBrowser(
        runtime, fixture, {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 1000.0F, .y = 400.0F}},
        1.0F, filterOpen);

    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
    ASSERT_EQ(released.Unwrap().intents.size(), 1U);
    const auto* menu =
        std::get_if<EditorSetAssetBrowserOpenMenuIntent>(&released.Unwrap().intents.front());
    ASSERT_NE(menu, nullptr);
    EXPECT_EQ(menu->menu, EditorAssetBrowserMenu::None);
    EXPECT_NE(FindOpenPopup(), nullptr) << "Add popup must be open on the same frame";
}

} // namespace duct::editor::test

namespace duct::editor::test {
TEST(EditorAssetBrowserSurfaceInteraction, NativeDragDeliversOwnedAssetIdentityExactlyOnce) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    dgui::DguiRuntime runtime;
    auto rows = kAssets;
    const EditorAssetDragPayload expected{core::GenerateProjectIdV4(), 17,
                                          core::GenerateAssetIdV4()};
    rows[0].dragPayload = expected;
    EditorAssetBrowserModel model{.folders = kFolders, .assets = rows, .currentFolderId = "meshes"};
    std::optional<dgui::DguiDragDropPayload> delivered;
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
        fixture.theme.Current()->colors[static_cast<std::size_t>(ui_theme::UiColorRole::Accent)]);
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
    EditorAssetDragPayload actual;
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
    for (const auto viewMode :
         {EditorAssetBrowserViewMode::Grid, EditorAssetBrowserViewMode::List}) {
        dgui::test::ImGuiContextGuard guard(1024, 420);
        AssetBrowserFixture fixture;
        dgui::DguiRuntime runtime;
        EditorAssetBrowserModel model{
            .folders = kFolders, .currentFolderId = "content", .viewMode = viewMode};
        auto draw = [&] {
            return DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, {}, {}, &model);
        };
        ASSERT_TRUE(draw().IsOk());
        const float y = viewMode == EditorAssetBrowserViewMode::Grid ? 150.0F : 110.0F;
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
            if (const auto* folder = std::get_if<EditorSelectAssetBrowserFolderIntent>(&intent)) {
                EXPECT_EQ(folder->stableId, "meshes");
                selected = true;
            }
            navigated |= std::holds_alternative<EditorNavigateAssetBrowserFolderIntent>(intent);
            EXPECT_FALSE(std::holds_alternative<EditorSelectAssetBrowserAssetIntent>(intent));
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
                    std::get_if<EditorNavigateAssetBrowserFolderIntent>(&intent)) {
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
    dgui::DguiRuntime runtime;
    auto rows = kAssets;
    rows[0].stableId = "asset:context-mesh";
    rows[0].sourcePath = "Content/context-mesh.gltf";
    rows[0].sourceAvailable = true;
    EditorAssetBrowserModel model{.folders = kFolders, .assets = rows, .currentFolderId = "meshes"};
    EditorAssetBrowserCapabilities capabilities{.trashAssets = true, .restoreAssets = true};
    auto draw = [&] {
        return DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, {}, capabilities,
                                &model);
    };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(300, 150);
    ASSERT_TRUE(draw().IsOk());
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    auto clicked = draw();
    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    bool selected = false;
    for (const auto& intent : clicked.Unwrap().intents)
        if (const auto* selection = std::get_if<EditorSelectAssetBrowserAssetIntent>(&intent)) {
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
        if (const auto* action = std::get_if<EditorRequestAssetBrowserActionIntent>(&intent))
            requested |= action->action == EditorAssetBrowserAction::Trash;
    EXPECT_TRUE(requested);
}

TEST(EditorAssetBrowserSurfaceInteraction, FolderContextMenuSelectsAndExposesDisabledDelete) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    dgui::DguiRuntime runtime;
    EditorAssetBrowserModel model{.folders = kFolders, .currentFolderId = "content"};
    EditorAssetBrowserCapabilities capabilities{.createFolder = true};
    auto draw = [&] {
        return DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, {}, capabilities,
                                &model);
    };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(300, 150);
    ASSERT_TRUE(draw().IsOk());
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    auto clicked = draw();
    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    bool selected = false;
    for (const auto& intent : clicked.Unwrap().intents)
        if (const auto* folder = std::get_if<EditorSelectAssetBrowserFolderIntent>(&intent)) {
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
        EXPECT_FALSE(std::holds_alternative<EditorRequestAssetBrowserActionIntent>(intent));
        EXPECT_FALSE(std::holds_alternative<EditorNewAssetBrowserFolderIntent>(intent));
        EXPECT_FALSE(std::holds_alternative<EditorTrashAssetBrowserFolderIntent>(intent));
    }
}

TEST(EditorAssetBrowserSurfaceInteraction, FolderContextMenuEmitsDeleteWhenCapable) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    dgui::DguiRuntime runtime;
    EditorAssetBrowserModel model{.folders = kFolders, .currentFolderId = "content"};
    EditorAssetBrowserCapabilities capabilities{.trashAssets = true, .createFolder = true};
    auto draw = [&] {
        return DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, {}, capabilities,
                                &model);
    };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(300, 150);
    ASSERT_TRUE(draw().IsOk());
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    auto clicked = draw();
    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    for (const auto& intent : clicked.Unwrap().intents)
        if (const auto* folder = std::get_if<EditorSelectAssetBrowserFolderIntent>(&intent))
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
        if (const auto* trash = std::get_if<EditorTrashAssetBrowserFolderIntent>(&intent)) {
            EXPECT_EQ(trash->stableId, "meshes");
            requested = true;
        }
    EXPECT_TRUE(requested);
}

TEST(EditorAssetBrowserSurfaceInteraction, TrashViewRestoreIntentAndScanningDisable) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    dgui::DguiRuntime runtime;
    constexpr std::array folders{
        EditorAssetBrowserFolderModel{
            .stableId = "content",
            .label = "Content",
            .expandable = true,
            .expanded = true,
        },
        EditorAssetBrowserFolderModel{
            .stableId = "trash",
            .label = "Trash",
            .contentFolder = false,
        },
    };
    constexpr std::array assets{
        EditorAssetBrowserAssetModel{
            .stableId = "asset:trashed-mesh",
            .label = "OldHelmet",
            .type = "Static Mesh",
            .extension = ".glb",
            .status = "Content/Scenes/OldHelmet.glb",
            .sourcePath = "Content/Scenes/OldHelmet.glb",
            .trashed = true,
            .icon = duct::ui_theme::EditorIconRole::EditorMesh,
            .preview = EditorAssetBrowserPreviewKind::Mesh,
        },
    };
    EditorAssetBrowserModel model{
        .folders = folders, .assets = assets, .currentFolderId = "trash"};
    EditorAssetBrowserCapabilities capabilities{.restoreAssets = true};
    auto draw = [&] {
        return DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, {}, capabilities,
                                &model);
    };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(300, 150);
    ASSERT_TRUE(draw().IsOk());
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    auto clicked = draw();
    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    for (const auto& intent : clicked.Unwrap().intents)
        if (const auto* selection = std::get_if<EditorSelectAssetBrowserAssetIntent>(&intent))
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
        if (const auto* action = std::get_if<EditorRequestAssetBrowserActionIntent>(&intent))
            requested |= action->action == EditorAssetBrowserAction::Restore;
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
        if (const auto* action = std::get_if<EditorRequestAssetBrowserActionIntent>(&intent)) {
            EXPECT_NE(action->action, EditorAssetBrowserAction::Restore);
        }
    }
}

TEST(EditorAssetBrowserSurfaceInteraction, EmptyContentPaneOpensCurrentFolderMenu) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    dgui::DguiRuntime runtime;
    EditorAssetBrowserModel model{.folders = kFolders, .currentFolderId = "meshes"};
    EditorAssetBrowserCapabilities capabilities{.importAssets = true, .createFolder = true};
    auto draw = [&] {
        return DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, {}, capabilities,
                                &model);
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
        if (const auto* folder = std::get_if<EditorNewAssetBrowserFolderIntent>(&intent)) {
            EXPECT_EQ(folder->parentFolderId, "meshes");
            requested = true;
        }
    EXPECT_TRUE(requested);
}

TEST(EditorAssetBrowserSurfaceInteraction, KeyboardCreatesRenamesEntersAndCancelsFolderEdit) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    dgui::DguiRuntime runtime;
    EditorAssetBrowserModel model{.folders = kFolders, .currentFolderId = "content",
                                  .selectedFolderId = "meshes"};
    EditorAssetBrowserCapabilities capabilities{.trashAssets = true,
                                                .createFolder = true,
                                                .beginFolderRename = true};
    auto draw = [&] {
        return DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1, {}, capabilities,
                                &model);
    };
    ASSERT_TRUE(draw().IsOk());

    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_N, true);
    auto created = draw();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    bool newFolder = false;
    for (const auto& intent : created.Unwrap().intents)
        if (const auto* folder = std::get_if<EditorNewAssetBrowserFolderIntent>(&intent)) {
            EXPECT_EQ(folder->parentFolderId, "content");
            newFolder = true;
        }
    EXPECT_TRUE(newFolder);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_N, false);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);

    ImGui::GetIO().AddKeyEvent(ImGuiKey_F2, true);
    auto rename = draw();
    ASSERT_TRUE(rename.IsOk()) << rename.GetError().Message();
    bool began = false;
    for (const auto& intent : rename.Unwrap().intents)
        if (const auto* begin = std::get_if<EditorBeginAssetBrowserFolderRenameIntent>(&intent)) {
            EXPECT_EQ(begin->stableId, "meshes");
            began = true;
        }
    EXPECT_TRUE(began);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_F2, false);

    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
    auto entered = draw();
    ASSERT_TRUE(entered.IsOk()) << entered.GetError().Message();
    bool navigated = false;
    for (const auto& intent : entered.Unwrap().intents)
        if (const auto* navigation = std::get_if<EditorNavigateAssetBrowserFolderIntent>(&intent)) {
            EXPECT_EQ(navigation->stableId, "meshes");
            navigated = true;
        }
    EXPECT_TRUE(navigated);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);

    ImGui::GetIO().AddKeyEvent(ImGuiKey_Delete, true);
    auto deleted = draw();
    ASSERT_TRUE(deleted.IsOk()) << deleted.GetError().Message();
    bool trashed = false;
    for (const auto& intent : deleted.Unwrap().intents)
        if (const auto* trash = std::get_if<EditorTrashAssetBrowserFolderIntent>(&intent)) {
            EXPECT_EQ(trash->stableId, "meshes");
            trashed = true;
        }
    EXPECT_TRUE(trashed);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Delete, false);

    model.editingFolderId = "meshes";
    model.editingFolderName = "meshes";
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    auto cancelled = draw();
    ASSERT_TRUE(cancelled.IsOk()) << cancelled.GetError().Message();
    bool escaped = false;
    for (const auto& intent : cancelled.Unwrap().intents)
        escaped |= std::holds_alternative<EditorCancelAssetBrowserFolderRenameIntent>(intent);
    EXPECT_TRUE(escaped);
}

TEST(EditorAssetBrowserSurfaceInteraction, GridDrawsExpandedChildRowsOnIdleAll) {
    dgui::test::ImGuiContextGuard guard(1024, 420);
    AssetBrowserFixture fixture;
    dgui::DguiRuntime runtime;
    constexpr std::array assets{
        EditorAssetBrowserAssetModel{
            .stableId = "mesh.helmet",
            .label = "DamagedHelmet",
            .type = "Static Mesh",
            .extension = ".glb",
            .childCount = 2,
            .expanded = true,
            .icon = duct::ui_theme::EditorIconRole::EditorMesh,
            .preview = EditorAssetBrowserPreviewKind::Mesh,
        },
        EditorAssetBrowserAssetModel{
            .stableId = "material.helmet",
            .parentStableId = "mesh.helmet",
            .label = "DefaultMaterial",
            .type = "Material",
            .extension = ".ductmat",
            .icon = duct::ui_theme::EditorIconRole::EditorMaterialTool,
            .preview = EditorAssetBrowserPreviewKind::Material,
        },
        EditorAssetBrowserAssetModel{
            .stableId = "texture.helmet",
            .parentStableId = "mesh.helmet",
            .label = "Albedo",
            .type = "Texture",
            .extension = ".png",
            .icon = duct::ui_theme::EditorIconRole::EditorTexture,
            .preview = EditorAssetBrowserPreviewKind::Texture,
        },
    };
    EditorAssetBrowserModel model{
        .folders = kFolders, .assets = assets, .currentFolderId = "meshes"};
    ASSERT_TRUE(
        DrawAssetBrowser(runtime, fixture, {{10, 10}, {1000, 400}}, 1.0F, {}, {}, &model).IsOk());
}
} // namespace duct::editor::test
