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
    std::array<duct::ui_runtime::IconAtlasDesc,
               duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t index = 0; index < atlases.size(); ++index) {
        const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[index];
        atlases[index] = duct::ui_runtime::IconAtlasDesc{
            .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x0000000200000001ULL + index),
            .width = layout.width,
            .height = layout.height,
        };
    }
    return atlases;
}

inline constexpr auto kGeneratedTestAtlases = MakeGeneratedTestAtlases();

class TestFontResolver final : public duct::ui_theme::IFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::FontSpec& spec)
        -> duct::Result<duct::ui_theme::FontBinding> override {
        return duct::Result<duct::ui_theme::FontBinding>::Ok({
            .handle = {.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

struct InspectorFixture {
    duct::ui_theme::RuntimeStore theme;
    duct::ui_runtime::IconRegistry icons;
    duct::ui_runtime::TexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;
    duct::editor::inspector::Fonts fonts;

    explicit InspectorFixture(float userScale = 1.0F) {
        TestFontResolver resolver;
        auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::ThemeId::EditorGraphite);
        EXPECT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens =
            duct::ui_theme::ResolveThemeTokens(source.Unwrap(), resolver, userScale, 1.0F);
        EXPECT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
        EXPECT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());
        EXPECT_TRUE(icons
                        .ApplyAtlases(kGeneratedTestAtlases,
                                      duct::ui_runtime::GeneratedEditorIconManifest())
                        .IsOk());
        const duct::ui_runtime::TextureRoleAvailabilityDesc availability{
            .role = duct::ui_runtime::TextureRole::IconAtlas,
            .availableSlots = 1,
        };
        duct::ui_runtime::TexturePolicyDesc policy{};
        policy.availability = &availability;
        policy.availabilityCount = 1;
        EXPECT_TRUE(texturePolicy.Initialize(policy).IsOk());
        ui = {.theme = &theme, .icons = &icons, .texturePolicy = &texturePolicy};
        const auto* current = theme.Current();
        EXPECT_NE(current, nullptr);
        fonts = {
            .body = current->fonts[static_cast<std::size_t>(duct::ui_theme::FontRole::Body)],
            .panelTitle =
                current->fonts[static_cast<std::size_t>(duct::ui_theme::FontRole::PanelTitle)],
        };
    }
};

[[nodiscard]] auto MakeStyle() -> duct::editor::inspector::Style {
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

[[nodiscard]] auto DrawInspector(duct::dgui::Runtime& runtime, InspectorFixture& fixture,
                                 const duct::editor::inspector::Model& model,
                                 duct::dgui::Rect rect = {.min = {.x = 10.0F, .y = 10.0F},
                                                          .max = {.x = 330.0F, .y = 240.0F}},
                                 std::optional<duct::dgui::InputState> inputOverride = std::nullopt,
                                 float uiScale = 1.0F)
    -> duct::Result<duct::editor::inspector::DrawResult> {
    duct::dgui::test::ImGuiWindowScope window{"inspector", 360.0F, 280.0F};
    auto ui = fixture.ui;
    auto scaleEnvironment = duct::ui_runtime::MakeScaleEnvironment(1.0F, uiScale);
    if (scaleEnvironment.IsErr()) {
        return duct::Result<duct::editor::inspector::DrawResult>::Err(
            std::move(scaleEnvironment).TakeError());
    }
    ui.scale = scaleEnvironment.Unwrap();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor::inspector::DrawResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor::inspector::DrawResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto input = duct::dgui::QueryInputState(frame.Context());
    if (input.IsErr()) {
        return duct::Result<duct::editor::inspector::DrawResult>::Err(std::move(input).TakeError());
    }
    auto result = duct::editor::inspector::Draw(canvas, frame.Context(),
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
        return duct::Result<duct::editor::inspector::DrawResult>::Err(std::move(ended).TakeError());
    }
    return result;
}

} // namespace

namespace duct::editor::test {

TEST(EditorInspectorContract, RejectsDuplicateSectionIds) {
    constexpr std::array rows{
        inspector::RowModel{inspector::TextRowModel{.label = "Value", .value = "1"}},
    };
    const std::array sections{
        inspector::SectionModel{
            .key = UiKey{1}, .title = "FIRST", .bodySurfaceHeight = 27.0F, .rows = rows},
        inspector::SectionModel{
            .key = UiKey{1}, .title = "SECOND", .bodySurfaceHeight = 27.0F, .rows = rows},
    };

    EXPECT_TRUE(inspector::ValidateModel(
                    {.identity = {.name = "Entity", .typeLabel = "Actor", .status = "Static"},
                     .sections = sections})
                    .IsErr());
}

TEST(EditorInspectorContract, AcceptsTypedEditableReadOnlyAndUnsupportedRows) {
    constexpr std::array enumOptions{
        inspector::EnumOptionModel{.label = "Perspective", .rawValue = 0},
        inspector::EnumOptionModel{.label = "Orthographic", .rawValue = 1},
    };
    const std::array rows{
        inspector::RowModel{inspector::BoolRowModel{
            .key = UiKey{21},
            .label = "Active",
            .checked = true,
            .access = inspector::PropertyAccess::Editable,
        }},
        inspector::RowModel{
            inspector::IntegerRowModel{.key = UiKey{22}, .label = "Priority", .value = 2}},
        inspector::RowModel{
            inspector::FloatRowModel{.key = UiKey{23}, .label = "Fov Y", .value = 1.2F}},
        inspector::RowModel{inspector::Float3RowModel{
            .key = UiKey{24}, .label = "Position", .value = {1.0F, 2.0F, 3.0F}}},
        inspector::RowModel{inspector::EnumRowModel{
            .key = UiKey{25},
            .label = "Projection",
            .options = enumOptions,
            .rawValue = 0,
        }},
        inspector::RowModel{inspector::TextRowModel{
            .key = UiKey{26},
            .label = "Name",
            .value = "Camera Rig",
            .access = inspector::PropertyAccess::ReadOnly,
        }},
        inspector::RowModel{inspector::UnsupportedRowModel{
            .key = UiKey{27}, .label = "Rotation", .typeLabel = "Quaternion"}},
    };
    const std::array sections{inspector::SectionModel{
        .key = UiKey{20},
        .title = "CAMERA",
        .bodySurfaceHeight = 165.0F,
        .rows = rows,
    }};

    const auto valid = inspector::ValidateModel(
        {.identity = {.name = "Camera Rig", .typeLabel = "Scene Entity", .status = "Editable"},
         .sections = sections});

    EXPECT_TRUE(valid.IsOk()) << valid.GetError().Message();
}

TEST(EditorInspectorContract, DrawsEditableFloat3WithinItsPropertyRow) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    dgui::Runtime runtime;
    constexpr std::array rows{
        inspector::RowModel{inspector::Float3RowModel{
            .key = UiKey{24}, .label = "Position", .value = {1.0F, 2.0F, 3.0F}}},
    };
    const std::array sections{inspector::SectionModel{
        .key = UiKey{20},
        .title = "TRANSFORM",
        .bodySurfaceHeight = 23.0F,
        .rows = rows,
    }};
    const inspector::Model model{
        .identity = {.name = "Delete Root", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections,
    };

    auto drawn = DrawInspector(runtime, fixture, model);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
}

TEST(EditorInspectorContract, StoresExplicitPropertyEditPhases) {
    const UiKey key{31};
    inspector::DrawResult result{
        .intents = {
            inspector::EditPropertyIntent{.key = key, .phase = inspector::PropertyEditPhase::Begin},
            inspector::EditPropertyIntent{
                .key = key, .phase = inspector::PropertyEditPhase::Update, .value = 4.0F},
            inspector::EditPropertyIntent{.key = key,
                                          .phase = inspector::PropertyEditPhase::Commit},
            inspector::EditPropertyIntent{.key = key,
                                          .phase = inspector::PropertyEditPhase::Cancel},
        }};

    ASSERT_EQ(result.intents.size(), 4U);
    for (std::size_t index = 0; index < result.intents.size(); ++index) {
        const auto* edit = std::get_if<inspector::EditPropertyIntent>(&result.intents[index]);
        ASSERT_NE(edit, nullptr);
        EXPECT_EQ(edit->key, key);
        EXPECT_EQ(edit->phase, static_cast<inspector::PropertyEditPhase>(index));
    }
}

TEST(EditorInspectorContract, ContinuousLeaveEmitsCancelNotCommit) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    dgui::Runtime runtime;
    constexpr std::array rows{
        inspector::RowModel{inspector::FloatRowModel{
            .key = UiKey{23}, .label = "Fov Y", .value = 1.2F, .editing = true}},
        inspector::RowModel{inspector::IntegerRowModel{
            .key = UiKey{22}, .label = "Priority", .value = 2, .editing = false}},
    };
    const std::array sections{inspector::SectionModel{
        .key = UiKey{20},
        .title = "CAMERA",
        .bodySurfaceHeight = 46.0F,
        .rows = rows,
    }};
    const inspector::Model model{
        .identity = {.name = "Camera Rig", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections,
    };
    dgui::InputState input{};
    input.primaryPointerDown = true;
    input.pointerPosition = {.x = 8000.0F, .y = 8000.0F};

    auto drawn =
        DrawInspector(runtime, fixture, model,
                      {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 330.0F, .y = 240.0F}}, input);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(drawn.Unwrap().owner.paneDrawn);
    ASSERT_EQ(drawn.Unwrap().intents.size(), 1U);
    const auto* edit = std::get_if<inspector::EditPropertyIntent>(&drawn.Unwrap().intents[0]);
    ASSERT_NE(edit, nullptr);
    EXPECT_EQ(edit->key, UiKey{23});
    EXPECT_EQ(edit->phase, inspector::PropertyEditPhase::Cancel);
}

TEST(EditorInspectorContract, ContinuousReleaseOutsideEmitsCancelNotCommit) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    dgui::Runtime runtime;
    constexpr std::array rows{
        inspector::RowModel{inspector::FloatRowModel{
            .key = UiKey{23}, .label = "Fov Y", .value = 1.2F, .editing = true}},
    };
    const std::array sections{inspector::SectionModel{
        .key = UiKey{20},
        .title = "CAMERA",
        .bodySurfaceHeight = 23.0F,
        .rows = rows,
    }};
    const inspector::Model model{
        .identity = {.name = "Camera Rig", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections,
    };
    dgui::InputState input{};
    input.primaryPointerReleased = true;
    input.pointerPosition = {.x = 8000.0F, .y = 8000.0F};

    auto drawn =
        DrawInspector(runtime, fixture, model,
                      {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 330.0F, .y = 240.0F}}, input);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    ASSERT_EQ(drawn.Unwrap().intents.size(), 1U);
    const auto* edit = std::get_if<inspector::EditPropertyIntent>(&drawn.Unwrap().intents[0]);
    ASSERT_NE(edit, nullptr);
    EXPECT_EQ(edit->phase, inspector::PropertyEditPhase::Cancel);
}

TEST(EditorInspectorContract, ContinuousFloat3ReleaseInsideEmitsSingleCommit) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    dgui::Runtime runtime;
    constexpr std::array rows{
        inspector::RowModel{inspector::Float3RowModel{
            .key = UiKey{24}, .label = "Position", .value = {1.0F, 2.0F, 3.0F}, .editing = true}},
    };
    const std::array sections{inspector::SectionModel{
        .key = UiKey{20},
        .title = "TRANSFORM",
        .bodySurfaceHeight = 23.0F,
        .rows = rows,
    }};
    const inspector::Model model{
        .identity = {.name = "Delete Root", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections,
    };
    dgui::InputState input{};
    input.primaryPointerReleased = true;
    input.pointerPosition = {.x = 180.0F, .y = 130.0F};

    auto drawn =
        DrawInspector(runtime, fixture, model,
                      {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 330.0F, .y = 240.0F}}, input);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(drawn.Unwrap().owner.pointerInsideControl);
    std::size_t commits = 0;
    std::size_t cancels = 0;
    for (const auto& intent : drawn.Unwrap().intents) {
        const auto* edit = std::get_if<inspector::EditPropertyIntent>(&intent);
        if (edit == nullptr) {
            continue;
        }
        if (edit->phase == inspector::PropertyEditPhase::Commit) {
            ++commits;
        }
        if (edit->phase == inspector::PropertyEditPhase::Cancel) {
            ++cancels;
        }
    }
    EXPECT_EQ(commits, 1U);
    EXPECT_EQ(cancels, 0U);
}

TEST(EditorInspectorContract, ContinuousReleaseWithoutEditingDoesNotCommit) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    dgui::Runtime runtime;
    constexpr std::array rows{
        inspector::RowModel{inspector::Float3RowModel{
            .key = UiKey{24}, .label = "Position", .value = {1.0F, 2.0F, 3.0F}}},
    };
    const std::array sections{inspector::SectionModel{
        .key = UiKey{20},
        .title = "TRANSFORM",
        .bodySurfaceHeight = 23.0F,
        .rows = rows,
    }};
    const inspector::Model model{
        .identity = {.name = "Delete Root", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections,
    };
    dgui::InputState input{};
    input.primaryPointerReleased = true;
    input.pointerPosition = {.x = 180.0F, .y = 130.0F};

    auto drawn =
        DrawInspector(runtime, fixture, model,
                      {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 330.0F, .y = 240.0F}}, input);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    for (const auto& intent : drawn.Unwrap().intents) {
        const auto* edit = std::get_if<inspector::EditPropertyIntent>(&intent);
        if (edit != nullptr) {
            EXPECT_NE(edit->phase, inspector::PropertyEditPhase::Commit);
            EXPECT_NE(edit->phase, inspector::PropertyEditPhase::Cancel);
        }
    }
}

TEST(EditorInspectorContract, SkipsTransientEmptySectionsViewportAtHighScale) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture(1.5F);
    dgui::Runtime runtime;
    constexpr std::array rows{
        inspector::RowModel{inspector::TextRowModel{.label = "Value", .value = "1"}},
    };
    const std::array sections{inspector::SectionModel{
        .key = UiKey{10}, .title = "TRANSFORM", .bodySurfaceHeight = 27.0F, .rows = rows}};
    const inspector::Model model{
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
    dgui::Runtime runtime;
    constexpr std::array rows{
        inspector::RowModel{inspector::TextRowModel{.label = "Value", .value = "1"}},
    };
    const std::array sections{
        inspector::SectionModel{
            .key = UiKey{10}, .title = "TRANSFORM", .bodySurfaceHeight = 27.0F, .rows = rows},
    };
    const inspector::Model model{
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
        std::get_if<inspector::SetSectionExpandedIntent>(&released.Unwrap().intents[0]);
    ASSERT_NE(expanded, nullptr);
    EXPECT_EQ(expanded->key, UiKey{10});
    EXPECT_FALSE(expanded->expanded);
    EXPECT_TRUE(model.sections[0].expanded);
}

TEST(EditorInspectorInteraction, ReturnsClampedScrollIntentWithoutMutatingModel) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    dgui::Runtime runtime;
    constexpr std::array rows{
        inspector::RowModel{inspector::BoolRowModel{.label = "One"}},
        inspector::RowModel{inspector::BoolRowModel{.label = "Two"}},
        inspector::RowModel{inspector::BoolRowModel{.label = "Three"}},
        inspector::RowModel{inspector::BoolRowModel{.label = "Four"}},
        inspector::RowModel{inspector::BoolRowModel{.label = "Five"}},
        inspector::RowModel{inspector::BoolRowModel{.label = "Six"}},
    };
    const std::array sections{
        inspector::SectionModel{
            .key = UiKey{11}, .title = "RENDERING", .bodySurfaceHeight = 138.0F, .rows = rows},
    };
    const inspector::Model model{
        .identity = {.name = "Entity", .typeLabel = "Actor", .status = "Static"},
        .sections = sections,
    };

    auto scrolled =
        DrawInspector(runtime, fixture, model,
                      {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 330.0F, .y = 150.0F}},
                      dgui::InputState{.pointerPosition = {.x = 100.0F, .y = 110.0F},
                                       .scrollDelta = {.x = 0.0F, .y = -1.0F}});

    ASSERT_TRUE(scrolled.IsOk()) << scrolled.GetError().Message();
    ASSERT_EQ(scrolled.Unwrap().intents.size(), 1U);
    const auto* scroll = std::get_if<inspector::SetScrollIntent>(&scrolled.Unwrap().intents[0]);
    ASSERT_NE(scroll, nullptr);
    EXPECT_FLOAT_EQ(scroll->offset, 34.0F);
    EXPECT_FLOAT_EQ(model.scrollOffset, 0.0F);
}

} // namespace duct::editor::test
