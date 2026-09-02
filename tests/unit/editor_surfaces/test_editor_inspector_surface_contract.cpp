#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_surfaces/editor_inspector_surface.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <optional>
#include <utility>
#include <variant>

namespace {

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

struct InspectorFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;
    duct::editor::EditorInspectorFonts fonts;

    explicit InspectorFixture(float userScale = 1.0F) {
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
            .panelTitle =
                current->fonts[static_cast<std::size_t>(duct::ui_theme::UiFontRole::PanelTitle)],
        };
    }
};

[[nodiscard]] auto MakeStyle() -> duct::editor::EditorInspectorStyle {
    return {
        .panel = 0xFF181818U,
        .toolbar = 0xFF202020U,
        .border = 0xFF303030U,
        .borderStrong = 0xFF404040U,
        .surfaceActive = 0xFF202020U,
        .raised = 0xFF282828U,
        .headerShadow = 0xFF060606U,
        .sectionShadow = 0xFF000000U,
        .accent = 0xFF0080FFU,
        .accentHigh = 0xFF20A0FFU,
        .text = 0xFFFFFFFFU,
        .textSecondary = 0xFFB0B0B0U,
        .textMuted = 0xFF707070U,
        .axisColors = {0xFF0080FFU, 0xFF68A06CU, 0xFF6282BAU},
        .meshGradient = {0xFF717065U, 0xFF383730U, 0xFF1E1D19U, 0xFF47463EU},
        .materialBase = 0xFF35332FU,
        .materialMid = 0xFF5B574EU,
        .materialHighlight = 0xFF918C7DU,
        .materialOutline = 0xFF767369U,
    };
}

[[nodiscard]] auto
DrawInspector(duct::dgui::DguiRuntime& runtime, InspectorFixture& fixture,
              const duct::editor::EditorInspectorModel& model,
              duct::dgui::DguiRect rect = {.min = {.x = 10.0F, .y = 10.0F},
                                           .max = {.x = 330.0F, .y = 240.0F}},
              std::optional<duct::dgui::DguiInputState> inputOverride = std::nullopt,
              float uiScale = 1.0F) -> duct::Result<duct::editor::EditorInspectorResult> {
    duct::dgui::test::ImGuiWindowScope window{"inspector", 360.0F, 280.0F};
    auto ui = fixture.ui;
    auto scaleEnvironment = duct::ui_runtime::MakeUiScaleEnvironment(1.0F, uiScale);
    if (scaleEnvironment.IsErr()) {
        return duct::Result<duct::editor::EditorInspectorResult>::Err(
            std::move(scaleEnvironment).TakeError());
    }
    ui.scale = scaleEnvironment.Unwrap();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor::EditorInspectorResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor::EditorInspectorResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto input = duct::dgui::QueryInputState(frame.Context());
    if (input.IsErr()) {
        return duct::Result<duct::editor::EditorInspectorResult>::Err(std::move(input).TakeError());
    }
    auto result =
        duct::editor::DrawEditorInspector(canvas, frame.Context(),
                                          {.rect = rect,
                                           .model = model,
                                           .fonts = fixture.fonts,
                                           .style = MakeStyle(),
                                           .input = inputOverride.value_or(input.Unwrap())});
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor::EditorInspectorResult>::Err(std::move(ended).TakeError());
    }
    return result;
}

} // namespace

namespace duct::editor::test {

TEST(EditorInspectorContract, RejectsDuplicateSectionIds) {
    constexpr std::array rows{
        EditorInspectorRowModel{EditorInspectorTextRowModel{.label = "Value", .value = "1"}},
    };
    const std::array sections{
        EditorInspectorSectionModel{
            .key = EditorUiKey{1}, .title = "FIRST", .bodySurfaceHeight = 27.0F, .rows = rows},
        EditorInspectorSectionModel{
            .key = EditorUiKey{1}, .title = "SECOND", .bodySurfaceHeight = 27.0F, .rows = rows},
    };

    EXPECT_TRUE(ValidateEditorInspectorModel(
                    {.identity = {.name = "Entity", .typeLabel = "Actor", .status = "Static"},
                     .sections = sections})
                    .IsErr());
}

TEST(EditorInspectorContract, AcceptsTypedEditableReadOnlyAndUnsupportedRows) {
    constexpr std::array enumOptions{
        EditorInspectorEnumOptionModel{.label = "Perspective", .rawValue = 0},
        EditorInspectorEnumOptionModel{.label = "Orthographic", .rawValue = 1},
    };
    const std::array rows{
        EditorInspectorRowModel{EditorInspectorBoolRowModel{
            .key = EditorUiKey{21},
            .label = "Active",
            .checked = true,
            .access = EditorInspectorPropertyAccess::Editable,
        }},
        EditorInspectorRowModel{EditorInspectorIntegerRowModel{
            .key = EditorUiKey{22}, .label = "Priority", .value = 2}},
        EditorInspectorRowModel{
            EditorInspectorFloatRowModel{.key = EditorUiKey{23}, .label = "Fov Y", .value = 1.2F}},
        EditorInspectorRowModel{EditorInspectorFloat3RowModel{
            .key = EditorUiKey{24}, .label = "Position", .value = {1.0F, 2.0F, 3.0F}}},
        EditorInspectorRowModel{EditorInspectorEnumRowModel{
            .key = EditorUiKey{25},
            .label = "Projection",
            .options = enumOptions,
            .rawValue = 0,
        }},
        EditorInspectorRowModel{EditorInspectorTextRowModel{
            .key = EditorUiKey{26},
            .label = "Name",
            .value = "Camera Rig",
            .access = EditorInspectorPropertyAccess::ReadOnly,
        }},
        EditorInspectorRowModel{EditorInspectorUnsupportedRowModel{
            .key = EditorUiKey{27}, .label = "Rotation", .typeLabel = "Quaternion"}},
    };
    const std::array sections{EditorInspectorSectionModel{
        .key = EditorUiKey{20},
        .title = "CAMERA",
        .bodySurfaceHeight = 165.0F,
        .rows = rows,
    }};

    const auto valid = ValidateEditorInspectorModel(
        {.identity = {.name = "Camera Rig", .typeLabel = "Scene Entity", .status = "Editable"},
         .sections = sections});

    EXPECT_TRUE(valid.IsOk()) << valid.GetError().Message();
}

TEST(EditorInspectorContract, DrawsEditableFloat3WithinItsPropertyRow) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    dgui::DguiRuntime runtime;
    constexpr std::array rows{
        EditorInspectorRowModel{EditorInspectorFloat3RowModel{
            .key = EditorUiKey{24}, .label = "Position", .value = {1.0F, 2.0F, 3.0F}}},
    };
    const std::array sections{EditorInspectorSectionModel{
        .key = EditorUiKey{20},
        .title = "TRANSFORM",
        .bodySurfaceHeight = 23.0F,
        .rows = rows,
    }};
    const EditorInspectorModel model{
        .identity = {.name = "Delete Root", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections,
    };

    auto drawn = DrawInspector(runtime, fixture, model);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
}

TEST(EditorInspectorContract, StoresExplicitPropertyEditPhases) {
    const EditorUiKey key{31};
    EditorInspectorResult result{
        .intents = {
            EditorEditInspectorPropertyIntent{.key = key, .phase = EditorPropertyEditPhase::Begin},
            EditorEditInspectorPropertyIntent{
                .key = key, .phase = EditorPropertyEditPhase::Update, .value = 4.0F},
            EditorEditInspectorPropertyIntent{.key = key, .phase = EditorPropertyEditPhase::Commit},
            EditorEditInspectorPropertyIntent{.key = key, .phase = EditorPropertyEditPhase::Cancel},
        }};

    ASSERT_EQ(result.intents.size(), 4U);
    for (std::size_t index = 0; index < result.intents.size(); ++index) {
        const auto* edit = std::get_if<EditorEditInspectorPropertyIntent>(&result.intents[index]);
        ASSERT_NE(edit, nullptr);
        EXPECT_EQ(edit->key, key);
        EXPECT_EQ(edit->phase, static_cast<EditorPropertyEditPhase>(index));
    }
}

TEST(EditorInspectorContract, ContinuousLeaveEmitsCancelNotCommit) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    dgui::DguiRuntime runtime;
    constexpr std::array rows{
        EditorInspectorRowModel{EditorInspectorFloatRowModel{
            .key = EditorUiKey{23}, .label = "Fov Y", .value = 1.2F, .editing = true}},
        EditorInspectorRowModel{EditorInspectorIntegerRowModel{
            .key = EditorUiKey{22}, .label = "Priority", .value = 2, .editing = false}},
    };
    const std::array sections{EditorInspectorSectionModel{
        .key = EditorUiKey{20},
        .title = "CAMERA",
        .bodySurfaceHeight = 46.0F,
        .rows = rows,
    }};
    const EditorInspectorModel model{
        .identity = {.name = "Camera Rig", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections,
    };
    dgui::DguiInputState input{};
    input.primaryPointerDown = true;
    input.pointerPosition = {.x = 8000.0F, .y = 8000.0F};

    auto drawn = DrawInspector(runtime, fixture, model,
                               {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 330.0F, .y = 240.0F}},
                               input);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(drawn.Unwrap().owner.paneDrawn);
    ASSERT_EQ(drawn.Unwrap().intents.size(), 1U);
    const auto* edit = std::get_if<EditorEditInspectorPropertyIntent>(&drawn.Unwrap().intents[0]);
    ASSERT_NE(edit, nullptr);
    EXPECT_EQ(edit->key, EditorUiKey{23});
    EXPECT_EQ(edit->phase, EditorPropertyEditPhase::Cancel);
}

TEST(EditorInspectorContract, ContinuousReleaseOutsideEmitsCancelNotCommit) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    dgui::DguiRuntime runtime;
    constexpr std::array rows{
        EditorInspectorRowModel{EditorInspectorFloatRowModel{
            .key = EditorUiKey{23}, .label = "Fov Y", .value = 1.2F, .editing = true}},
    };
    const std::array sections{EditorInspectorSectionModel{
        .key = EditorUiKey{20},
        .title = "CAMERA",
        .bodySurfaceHeight = 23.0F,
        .rows = rows,
    }};
    const EditorInspectorModel model{
        .identity = {.name = "Camera Rig", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections,
    };
    dgui::DguiInputState input{};
    input.primaryPointerReleased = true;
    input.pointerPosition = {.x = 8000.0F, .y = 8000.0F};

    auto drawn = DrawInspector(runtime, fixture, model,
                               {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 330.0F, .y = 240.0F}},
                               input);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    ASSERT_EQ(drawn.Unwrap().intents.size(), 1U);
    const auto* edit = std::get_if<EditorEditInspectorPropertyIntent>(&drawn.Unwrap().intents[0]);
    ASSERT_NE(edit, nullptr);
    EXPECT_EQ(edit->phase, EditorPropertyEditPhase::Cancel);
}

TEST(EditorInspectorContract, ContinuousFloat3ReleaseInsideEmitsSingleCommit) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    dgui::DguiRuntime runtime;
    constexpr std::array rows{
        EditorInspectorRowModel{EditorInspectorFloat3RowModel{
            .key = EditorUiKey{24},
            .label = "Position",
            .value = {1.0F, 2.0F, 3.0F},
            .editing = true}},
    };
    const std::array sections{EditorInspectorSectionModel{
        .key = EditorUiKey{20},
        .title = "TRANSFORM",
        .bodySurfaceHeight = 23.0F,
        .rows = rows,
    }};
    const EditorInspectorModel model{
        .identity = {.name = "Delete Root", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections,
    };
    dgui::DguiInputState input{};
    input.primaryPointerReleased = true;
    input.pointerPosition = {.x = 180.0F, .y = 130.0F};

    auto drawn = DrawInspector(runtime, fixture, model,
                               {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 330.0F, .y = 240.0F}},
                               input);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(drawn.Unwrap().owner.pointerInsideControl);
    std::size_t commits = 0;
    std::size_t cancels = 0;
    for (const auto& intent : drawn.Unwrap().intents) {
        const auto* edit = std::get_if<EditorEditInspectorPropertyIntent>(&intent);
        if (edit == nullptr) {
            continue;
        }
        if (edit->phase == EditorPropertyEditPhase::Commit) {
            ++commits;
        }
        if (edit->phase == EditorPropertyEditPhase::Cancel) {
            ++cancels;
        }
    }
    EXPECT_EQ(commits, 1U);
    EXPECT_EQ(cancels, 0U);
}

TEST(EditorInspectorContract, ContinuousReleaseWithoutEditingDoesNotCommit) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    dgui::DguiRuntime runtime;
    constexpr std::array rows{
        EditorInspectorRowModel{EditorInspectorFloat3RowModel{
            .key = EditorUiKey{24}, .label = "Position", .value = {1.0F, 2.0F, 3.0F}}},
    };
    const std::array sections{EditorInspectorSectionModel{
        .key = EditorUiKey{20},
        .title = "TRANSFORM",
        .bodySurfaceHeight = 23.0F,
        .rows = rows,
    }};
    const EditorInspectorModel model{
        .identity = {.name = "Delete Root", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections,
    };
    dgui::DguiInputState input{};
    input.primaryPointerReleased = true;
    input.pointerPosition = {.x = 180.0F, .y = 130.0F};

    auto drawn = DrawInspector(runtime, fixture, model,
                               {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 330.0F, .y = 240.0F}},
                               input);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    for (const auto& intent : drawn.Unwrap().intents) {
        const auto* edit = std::get_if<EditorEditInspectorPropertyIntent>(&intent);
        if (edit != nullptr) {
            EXPECT_NE(edit->phase, EditorPropertyEditPhase::Commit);
            EXPECT_NE(edit->phase, EditorPropertyEditPhase::Cancel);
        }
    }
}

TEST(EditorInspectorContract, SkipsTransientEmptySectionsViewportAtHighScale) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture(1.5F);
    dgui::DguiRuntime runtime;
    constexpr std::array rows{
        EditorInspectorRowModel{EditorInspectorTextRowModel{.label = "Value", .value = "1"}},
    };
    const std::array sections{EditorInspectorSectionModel{
        .key = EditorUiKey{10}, .title = "TRANSFORM", .bodySurfaceHeight = 27.0F, .rows = rows}};
    const EditorInspectorModel model{
        .identity = {.name = "Entity", .typeLabel = "Actor", .status = "Static"},
        .sections = sections,
    };

    auto drawn = DrawInspector(runtime, fixture, model,
                               {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 330.0F, .y = 100.0F}},
                               std::nullopt, 1.5F);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(drawn.Unwrap().intents.empty());
}

TEST(EditorInspectorInteraction, ReturnsOwningSectionIntentWithoutMutatingModel) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    dgui::DguiRuntime runtime;
    constexpr std::array rows{
        EditorInspectorRowModel{EditorInspectorTextRowModel{.label = "Value", .value = "1"}},
    };
    const std::array sections{
        EditorInspectorSectionModel{
            .key = EditorUiKey{10}, .title = "TRANSFORM", .bodySurfaceHeight = 27.0F, .rows = rows},
    };
    const EditorInspectorModel model{
        .identity = {.name = "Entity", .typeLabel = "Actor", .status = "Static"},
        .sections = sections,
    };

    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    dgui::test::QueueMousePosition(100.0F, 102.0F);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    dgui::test::QueueMousePosition(100.0F, 102.0F);
    dgui::test::QueuePrimaryMouseButton(false);
    auto released = DrawInspector(runtime, fixture, model);

    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
    ASSERT_EQ(released.Unwrap().intents.size(), 1U);
    const auto* expanded =
        std::get_if<EditorSetInspectorSectionExpandedIntent>(&released.Unwrap().intents[0]);
    ASSERT_NE(expanded, nullptr);
    EXPECT_EQ(expanded->key, EditorUiKey{10});
    EXPECT_FALSE(expanded->expanded);
    EXPECT_TRUE(model.sections[0].expanded);
}

TEST(EditorInspectorInteraction, ReturnsClampedScrollIntentWithoutMutatingModel) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    dgui::DguiRuntime runtime;
    constexpr std::array rows{
        EditorInspectorRowModel{EditorInspectorBoolRowModel{.label = "One"}},
        EditorInspectorRowModel{EditorInspectorBoolRowModel{.label = "Two"}},
        EditorInspectorRowModel{EditorInspectorBoolRowModel{.label = "Three"}},
        EditorInspectorRowModel{EditorInspectorBoolRowModel{.label = "Four"}},
        EditorInspectorRowModel{EditorInspectorBoolRowModel{.label = "Five"}},
        EditorInspectorRowModel{EditorInspectorBoolRowModel{.label = "Six"}},
    };
    const std::array sections{
        EditorInspectorSectionModel{.key = EditorUiKey{11},
                                    .title = "RENDERING",
                                    .bodySurfaceHeight = 138.0F,
                                    .rows = rows},
    };
    const EditorInspectorModel model{
        .identity = {.name = "Entity", .typeLabel = "Actor", .status = "Static"},
        .sections = sections,
    };

    auto scrolled =
        DrawInspector(runtime, fixture, model,
                      {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 330.0F, .y = 150.0F}},
                      dgui::DguiInputState{.pointerPosition = {.x = 100.0F, .y = 110.0F},
                                           .scrollDelta = {.x = 0.0F, .y = -1.0F}});

    ASSERT_TRUE(scrolled.IsOk()) << scrolled.GetError().Message();
    ASSERT_EQ(scrolled.Unwrap().intents.size(), 1U);
    const auto* scroll = std::get_if<EditorSetInspectorScrollIntent>(&scrolled.Unwrap().intents[0]);
    ASSERT_NE(scroll, nullptr);
    EXPECT_FLOAT_EQ(scroll->offset, 34.0F);
    EXPECT_FLOAT_EQ(model.scrollOffset, 0.0F);
}

} // namespace duct::editor::test
