#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_surfaces/editor_scene_hierarchy_surface.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace {

constexpr std::array kSceneRows{
    duct::editor::EditorSceneHierarchyRowModel{
        .key = duct::editor::EditorUiKey{1},
        .label = "Foundry",
        .kind = duct::editor::EditorSceneHierarchyRowKind::SceneRoot,
        .expandable = true,
        .expanded = false,
    },
    duct::editor::EditorSceneHierarchyRowModel{
        .key = duct::editor::EditorUiKey{2},
        .label = "Architecture",
        .depth = 1,
        .kind = duct::editor::EditorSceneHierarchyRowKind::Collection,
        .expandable = true,
        .expanded = true,
    },
    duct::editor::EditorSceneHierarchyRowModel{
        .key = duct::editor::EditorUiKey{3},
        .label = "Main Hall",
        .depth = 2,
        .kind = duct::editor::EditorSceneHierarchyRowKind::Object,
    },
    duct::editor::EditorSceneHierarchyRowModel{
        .key = duct::editor::EditorUiKey{4},
        .label = "Lighting",
        .depth = 1,
        .kind = duct::editor::EditorSceneHierarchyRowKind::Collection,
        .expandable = true,
        .expanded = true,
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

struct HierarchyFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;
    duct::editor::EditorSceneHierarchyFonts fonts;

    explicit HierarchyFixture(float userScale = 1.0F) {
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

[[nodiscard]] auto DrawHierarchy(duct::dgui::DguiRuntime& runtime, HierarchyFixture& fixture,
                                 duct::dgui::DguiRect rect = {.min = {.x = 10.0F, .y = 10.0F},
                                                              .max = {.x = 344.0F, .y = 350.0F}},
                                 float uiScale = 1.0F)
    -> duct::Result<duct::editor::EditorSceneHierarchyResult> {
    duct::dgui::test::ImGuiWindowScope window{"hierarchy", 420.0F, 380.0F};
    auto ui = fixture.ui;
    auto scaleEnvironment = duct::ui_runtime::MakeUiScaleEnvironment(1.0F, uiScale);
    if (scaleEnvironment.IsErr()) {
        return duct::Result<duct::editor::EditorSceneHierarchyResult>::Err(
            std::move(scaleEnvironment).TakeError());
    }
    ui.scale = scaleEnvironment.Unwrap();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor::EditorSceneHierarchyResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor::EditorSceneHierarchyResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto input = duct::dgui::QueryInputState(frame.Context());
    if (input.IsErr()) {
        return duct::Result<duct::editor::EditorSceneHierarchyResult>::Err(
            std::move(input).TakeError());
    }
    auto result = duct::editor::DrawEditorSceneHierarchy(canvas, frame.Context(),
                                                         {.rect = rect,
                                                          .model = {.rows = kSceneRows},
                                                          .fonts = fixture.fonts,
                                                          .style = {.panel = 0xFF181818U,
                                                                    .header = 0xFF202020U,
                                                                    .headerShadow = 0xFF000000U,
                                                                    .border = 0xFF303030U,
                                                                    .raisedHover = 0xFF282828U,
                                                                    .tabSelected = 0xFF202020U,
                                                                    .surfaceSelected = 0xFF3F3833U,
                                                                    .accent = 0xFF0080FFU,
                                                                    .text = 0xFFFFFFFFU,
                                                                    .textSecondary = 0xFFB0B0B0U,
                                                                    .textMuted = 0xFF707070U},
                                                          .input = input.Unwrap()});
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor::EditorSceneHierarchyResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

} // namespace

namespace duct::editor::test {

TEST(EditorSceneHierarchyContract, CollapsedParentHidesItsDescendants) {
    const EditorSceneHierarchyModel model{.rows = kSceneRows};

    auto projected = ProjectEditorSceneHierarchyRows(model);

    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    ASSERT_EQ(projected.Unwrap().size(), 1U);
    EXPECT_EQ(projected.Unwrap()[0], 0U);
}

TEST(EditorSceneHierarchyContract, FilterKeepsAncestorPathWithoutChangingExpansion) {
    const EditorSceneHierarchyModel model{.rows = kSceneRows, .filter = "MAIN"};

    auto projected = ProjectEditorSceneHierarchyRows(model);

    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const std::vector<std::size_t> expected{0, 1, 2};
    EXPECT_EQ(projected.Unwrap(), expected);
    EXPECT_FALSE(model.rows[0].expanded);
}

TEST(EditorSceneHierarchyContract, RejectsFlatTabsWithHierarchyState) {
    constexpr std::array invalidRows{
        EditorSceneHierarchyRowModel{
            .key = EditorUiKey{1},
            .label = "Layer",
            .depth = 1,
            .kind = EditorSceneHierarchyRowKind::Layer,
        },
    };
    const EditorSceneHierarchyModel model{
        .activeTab = EditorSceneHierarchyTab::Layers,
        .rows = invalidRows,
    };

    EXPECT_TRUE(ValidateEditorSceneHierarchyModel(model).IsErr());
}

TEST(EditorSceneHierarchyContract, StoresOwningTypedIntents) {
    EditorSceneHierarchyResult result{
        .intents =
            {
                EditorSelectSceneHierarchyTabIntent{EditorSceneHierarchyTab::Sets},
                EditorSetSceneHierarchyFilterIntent{.filter = "light"},
                EditorSelectSceneHierarchyRowIntent{.key = EditorUiKey{3}},
                EditorSetSceneHierarchyRowExpandedIntent{.key = EditorUiKey{2}, .expanded = false},
                EditorSetSceneHierarchyRowVisibleIntent{.key = EditorUiKey{3}, .visible = false},
                EditorSetSceneHierarchyRowLockedIntent{.key = EditorUiKey{3}, .locked = true},
                EditorSetSceneHierarchyScrollIntent{46.0F},
            },
    };

    ASSERT_EQ(result.intents.size(), 7U);
    EXPECT_TRUE(std::holds_alternative<EditorSelectSceneHierarchyTabIntent>(result.intents[0]));
    const auto* filter = std::get_if<EditorSetSceneHierarchyFilterIntent>(&result.intents[1]);
    ASSERT_NE(filter, nullptr);
    EXPECT_EQ(filter->filter, "light");
    const auto* selected = std::get_if<EditorSelectSceneHierarchyRowIntent>(&result.intents[2]);
    ASSERT_NE(selected, nullptr);
    EXPECT_EQ(selected->key, EditorUiKey{3});
    EXPECT_TRUE(
        std::holds_alternative<EditorSetSceneHierarchyRowExpandedIntent>(result.intents[3]));
    EXPECT_TRUE(std::holds_alternative<EditorSetSceneHierarchyRowVisibleIntent>(result.intents[4]));
    EXPECT_TRUE(std::holds_alternative<EditorSetSceneHierarchyRowLockedIntent>(result.intents[5]));
    EXPECT_TRUE(std::holds_alternative<EditorSetSceneHierarchyScrollIntent>(result.intents[6]));
}

TEST(EditorSceneHierarchyContract, SkipsTransientEmptyRowsViewportAtHighScale) {
    dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
    HierarchyFixture fixture(1.5F);
    dgui::DguiRuntime runtime;

    auto drawn =
        DrawHierarchy(runtime, fixture,
                      {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 344.0F, .y = 70.0F}}, 1.5F);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(drawn.Unwrap().intents.empty());
}

TEST(EditorSceneHierarchyInteraction, ReturnsSelectionWithoutOwningSessionState) {
    dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
    HierarchyFixture fixture;
    dgui::DguiRuntime runtime;

    ASSERT_TRUE(DrawHierarchy(runtime, fixture).IsOk());
    dgui::test::QueueMousePosition(100.0F, 80.0F);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawHierarchy(runtime, fixture).IsOk());
    dgui::test::QueueMousePosition(100.0F, 80.0F);
    dgui::test::QueuePrimaryMouseButton(false);
    auto released = DrawHierarchy(runtime, fixture);

    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
    ASSERT_EQ(released.Unwrap().intents.size(), 1U);
    const auto* selected =
        std::get_if<EditorSelectSceneHierarchyRowIntent>(&released.Unwrap().intents[0]);
    ASSERT_NE(selected, nullptr);
    EXPECT_EQ(selected->key, EditorUiKey{1});
}

} // namespace duct::editor::test
