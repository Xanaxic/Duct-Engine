#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_surfaces/editor_asset_browser_surface.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <utility>
#include <variant>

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

[[nodiscard]] auto DrawAssetBrowser(
    duct::dgui::DguiRuntime& runtime, AssetBrowserFixture& fixture,
    duct::dgui::DguiRect rect = {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 1000.0F, .y = 400.0F}},
    float uiScale = 1.0F)
    -> duct::Result<duct::editor::EditorAssetBrowserResult> {
    duct::dgui::test::ImGuiWindowScope window{"asset-browser", 1024.0F, 420.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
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
    auto result = duct::editor::DrawEditorAssetBrowser(
        canvas, frame.Context(),
        {.rect = rect,
         .model = {.folders = kFolders,
                   .assets = kAssets,
                   .currentFolderId = "content",
                   .selectedAssetId = "mesh.pipe"},
         .fonts = fixture.fonts,
         .style = {.canvas = 0xFF141414U,
                   .browser = 0xFF181818U,
                   .toolbar = 0xFF202020U,
                   .raised = 0xFF222222U,
                   .raisedHover = 0xFF2A2A2AU,
                   .control = 0xFF101010U,
                   .inset = 0xFF0C0C0CU,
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
         .input = input.Unwrap(),
         .uiScale = uiScale});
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

} // namespace

namespace duct::editor::test {

TEST(EditorAssetBrowserSurfaceContract, StoresOwningTypedIntents) {
    EditorAssetBrowserResult result{
        .intents =
            {
                EditorNavigateAssetBrowserFolderIntent{.stableId = "meshes"},
                EditorSetAssetBrowserSearchIntent{.search = "pipe"},
                EditorSelectAssetBrowserAssetIntent{.stableId = "mesh.pipe"},
                EditorSetAssetBrowserOpenMenuIntent{.menu = EditorAssetBrowserMenu::Add},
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

    auto drawn = DrawAssetBrowser(runtime, fixture,
                                   {.min = {.x = 10.0F, .y = 10.0F},
                                    .max = {.x = 1000.0F, .y = 90.0F}},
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

} // namespace duct::editor::test
