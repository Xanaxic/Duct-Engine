#include "engine/ui/dgui/dgui_color.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_surfaces/editor_asset_browser_surface.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"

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

TEST(EditorAssetBrowserSurfaceInteraction, RefreshEmitsOneActionAndHonorsAvailability) {
    dgui::test::ImGuiContextGuard guard(1024.0F, 420.0F);
    AssetBrowserFixture fixture;
    dgui::DguiRuntime runtime;
    const duct::dgui::DguiRect rect{.min = {.x = 10.0F, .y = 10.0F},
                                    .max = {.x = 1000.0F, .y = 400.0F}};
    duct::editor::EditorAssetBrowserCapabilities capabilities{.refresh = true};
    ASSERT_TRUE(DrawAssetBrowser(runtime, fixture, rect, 1.0F, {}, capabilities).IsOk());
    dgui::test::QueueMousePosition(180.0F, 25.0F);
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
        popup->DC.CursorStartPos.y + (popup->DC.CursorMaxPos.y - popup->DC.CursorStartPos.y) / 6.0F;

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
    const auto* action =
        std::get_if<EditorRequestAssetBrowserActionIntent>(&committed.Unwrap().intents.front());
    ASSERT_NE(action, nullptr) << "Add menu must commit a typed action intent";
    EXPECT_EQ(action->action, EditorAssetBrowserAction::NewFolder);

    auto following = DrawAssetBrowser(runtime, fixture);
    ASSERT_TRUE(following.IsOk()) << following.GetError().Message();
    EXPECT_TRUE(following.Unwrap().intents.empty()) << "commit must fire exactly once";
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
     EmptyAssetDirectoryDisplaysNavigableChildFolderInBothViews) {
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
        auto result = draw();
        ASSERT_TRUE(result.IsOk());
        bool navigated = false;
        for (const auto& intent : result.Unwrap().intents) {
            if (const auto* navigation =
                    std::get_if<EditorNavigateAssetBrowserFolderIntent>(&intent)) {
                EXPECT_EQ(navigation->stableId, "meshes");
                navigated = true;
            }
            EXPECT_FALSE(std::holds_alternative<EditorSelectAssetBrowserAssetIntent>(intent));
        }
        EXPECT_TRUE(navigated);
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
    EditorAssetBrowserCapabilities capabilities{.trashAssets = true};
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
    // Five equal menu rows; Delete is the fourth action and remains a Trash intent.
    const float rowHeight = (popup->DC.CursorMaxPos.y - popup->DC.CursorStartPos.y) / 5.0F;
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
} // namespace duct::editor::test
