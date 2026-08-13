#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_virtual_list.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <gtest/gtest.h>
#include <imgui.h>

#include <array>
#include <string>
#include <string_view>
#include <utility>

namespace {

class StubFontResolver final : public duct::ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<duct::ui_theme::UiFontBinding> override {
        if (spec.family.empty() || spec.style.empty() || spec.sizePx <= 0.0F) {
            return duct::Result<duct::ui_theme::UiFontBinding>::Err(
                duct::ErrorCode::InvalidData, "StubFontResolver: invalid font spec",
                duct::ErrorSubsystem::Editor);
        }
        if (ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().Fonts != nullptr &&
            !ImGui::GetIO().Fonts->Fonts.empty() && ImGui::GetIO().Fonts->Fonts[0] != nullptr) {
            return duct::Result<duct::ui_theme::UiFontBinding>::Ok(duct::ui_theme::UiFontBinding{
                .handle = duct::ui_theme::UiFontHandle{.slot = 1, .generation = 1},
                .sizePx = spec.sizePx,
            });
        }
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok(duct::ui_theme::UiFontBinding{
            .handle = duct::ui_theme::UiFontHandle{.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

class ImGuiContextGuard {
  public:
    ImGuiContextGuard() {
        IMGUI_CHECKVERSION();
        context_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(context_);
        duct::dgui::test::AddLogicalTestFont();
        unsigned char* pixels = nullptr;
        int width = 0;
        int height = 0;
        ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(1));
        ImGui::GetIO().DisplaySize = ImVec2{360.0F, 240.0F};
    }

    ~ImGuiContextGuard() {
        if (context_ != nullptr) {
            ImGui::DestroyContext(context_);
        }
    }

    ImGuiContextGuard(const ImGuiContextGuard&) = delete;
    auto operator=(const ImGuiContextGuard&) -> ImGuiContextGuard& = delete;

  private:
    ImGuiContext* context_ = nullptr;
};

[[nodiscard]] auto ApplyThemeStore(duct::ui_theme::UiThemeRuntimeStore& store)
    -> duct::Result<void> {
    StubFontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
    if (source.IsErr()) {
        return duct::Result<void>::Err(std::move(source).TakeError().Code(),
                                       "ApplyThemeStore: source failed",
                                       duct::ErrorSubsystem::Editor);
    }
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    if (tokens.IsErr()) {
        return duct::Result<void>::Err(std::move(tokens).TakeError().Code(),
                                       "ApplyThemeStore: token resolve failed",
                                       duct::ErrorSubsystem::Editor);
    }
    return store.Apply(tokens.Unwrap());
}

[[nodiscard]] auto MakeIconRegistry() -> duct::ui_runtime::UiIconRegistry {
    duct::ui_runtime::UiIconRegistry icons;
    std::array<duct::ui_runtime::UiIconAtlasDesc,
               duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t i = 0; i < atlases.size(); ++i) {
        const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[i];
        atlases[i] = duct::ui_runtime::UiIconAtlasDesc{
            .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x0000000200000001ULL + i),
            .width = layout.width,
            .height = layout.height,
        };
    }
    auto applied = icons.ApplyAtlases(atlases, duct::ui_runtime::GeneratedEditorIconManifest());
    EXPECT_TRUE(applied.IsOk()) << applied.GetError().Message();
    return icons;
}

[[nodiscard]] auto MakeTexturePolicy() -> duct::ui_runtime::UiTexturePolicy {
    duct::ui_runtime::UiTexturePolicy policy;
    const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability[]{
        duct::ui_runtime::UiTextureRoleAvailabilityDesc{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        },
    };
    duct::ui_runtime::UiTexturePolicyDesc desc{};
    desc.availability = availability;
    desc.availabilityCount = 1;
    auto initialized = policy.Initialize(desc);
    EXPECT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    return policy;
}

struct WidgetFixture {
    duct::ui_theme::UiThemeRuntimeStore theme{};
    duct::ui_runtime::UiIconRegistry icons{};
    duct::ui_runtime::UiTexturePolicy texturePolicy{};
    duct::ui_runtime::UiDrawContext ui{};

    WidgetFixture() : icons(MakeIconRegistry()), texturePolicy(MakeTexturePolicy()) {
        auto applied = ApplyThemeStore(theme);
        EXPECT_TRUE(applied.IsOk()) << applied.GetError().Message();
        ui = duct::ui_runtime::UiDrawContext{
            .theme = &theme,
            .icons = &icons,
            .texturePolicy = &texturePolicy,
        };
    }
};

void BeginWindow() {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{320.0F, 180.0F});
    ImGui::Begin("DGUI widgets");
}

void EndWindow() {
    ImGui::End();
    ImGui::Render();
}

[[nodiscard]] auto BeginFrame(duct::dgui::DguiRuntime& runtime, WidgetFixture& fixture)
    -> duct::Result<duct::dgui::DguiFrame> {
    return duct::dgui::test::BeginFrame(runtime, fixture.ui);
}

struct DuplicateButtonResults {
    duct::dgui::DguiButtonResult first{};
    duct::dgui::DguiButtonResult second{};
    duct::dgui::DguiRect firstRect{};
    duct::dgui::DguiRect secondRect{};
};

[[nodiscard]] auto DrawDuplicateLabelButtons(const duct::dgui::DguiContext& context)
    -> duct::Result<DuplicateButtonResults> {
    ImGui::SetCursorScreenPos(ImVec2{24.0F, 40.0F});
    auto first = duct::dgui::Button(
        context, duct::dgui::DguiButtonDesc{
                     .id = duct::dgui::DguiId{.value = "test.duplicate_label.first"},
                     .label = "Open",
                     .width = 100.0F,
                     .height = 30.0F,
                 });
    if (first.IsErr()) {
        return duct::Result<DuplicateButtonResults>::Err(std::move(first).TakeError());
    }
    auto firstRect = duct::dgui::LastItemRect(context);
    if (firstRect.IsErr()) {
        return duct::Result<DuplicateButtonResults>::Err(std::move(firstRect).TakeError());
    }

    ImGui::SetCursorScreenPos(ImVec2{24.0F, 80.0F});
    auto second = duct::dgui::Button(
        context, duct::dgui::DguiButtonDesc{
                     .id = duct::dgui::DguiId{.value = "test.duplicate_label.second"},
                     .label = "Open",
                     .width = 100.0F,
                     .height = 30.0F,
                 });
    if (second.IsErr()) {
        return duct::Result<DuplicateButtonResults>::Err(std::move(second).TakeError());
    }
    auto secondRect = duct::dgui::LastItemRect(context);
    if (secondRect.IsErr()) {
        return duct::Result<DuplicateButtonResults>::Err(std::move(secondRect).TakeError());
    }

    return duct::Result<DuplicateButtonResults>::Ok(DuplicateButtonResults{
        .first = first.Unwrap(),
        .second = second.Unwrap(),
        .firstRect = firstRect.Unwrap(),
        .secondRect = secondRect.Unwrap(),
    });
}

[[nodiscard]] auto DrawDoubleClickButton(const duct::dgui::DguiContext& context)
    -> duct::Result<duct::dgui::DguiButtonResult> {
    ImGui::SetCursorScreenPos(ImVec2{24.0F, 40.0F});
    return duct::dgui::Button(context, duct::dgui::DguiButtonDesc{
                                           .id = duct::dgui::DguiId{.value = "test.double_click"},
                                           .label = "Open",
                                           .width = 100.0F,
                                           .height = 30.0F,
                                       });
}

} // namespace

TEST(DguiWidgets, DuplicateVisibleLabelsReactThroughTheirOwnIds) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    duct::dgui::DguiRuntime runtime;

    duct::dgui::DguiRect secondRect{};
    {
        BeginWindow();
        auto frameResult = BeginFrame(runtime, fixture);
        ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
        auto frame = std::move(frameResult).Unwrap();
        auto drawn = DrawDuplicateLabelButtons(frame.Context());
        auto ended = frame.End();

        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        EXPECT_FALSE(drawn.Unwrap().first.interaction.pressed);
        EXPECT_FALSE(drawn.Unwrap().second.interaction.pressed);
        secondRect = drawn.Unwrap().secondRect;
        EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
        EndWindow();
    }

    const float clickX = (secondRect.min.x + secondRect.max.x) * 0.5F;
    const float clickY = (secondRect.min.y + secondRect.max.y) * 0.5F;
    ImGui::GetIO().AddMousePosEvent(clickX, clickY);
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    {
        BeginWindow();
        auto frameResult = BeginFrame(runtime, fixture);
        ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
        auto frame = std::move(frameResult).Unwrap();
        auto drawn = DrawDuplicateLabelButtons(frame.Context());
        auto ended = frame.End();

        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        EXPECT_FALSE(drawn.Unwrap().first.interaction.pressed);
        EXPECT_FALSE(drawn.Unwrap().second.interaction.pressed);
        EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
        EndWindow();
    }

    ImGui::GetIO().AddMousePosEvent(clickX, clickY);
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    {
        BeginWindow();
        auto frameResult = BeginFrame(runtime, fixture);
        ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
        auto frame = std::move(frameResult).Unwrap();
        auto drawn = DrawDuplicateLabelButtons(frame.Context());
        auto ended = frame.End();

        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        EXPECT_FALSE(drawn.Unwrap().first.interaction.pressed);
        EXPECT_TRUE(drawn.Unwrap().second.interaction.pressed);
        EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
        EndWindow();
    }
}

TEST(DguiWidgets, DoubleClickComesFromTheRealItemPath) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    duct::dgui::DguiRuntime runtime;

    const auto drawFrame = [&](bool down) -> duct::Result<duct::dgui::DguiButtonResult> {
        ImGui::GetIO().AddMousePosEvent(60.0F, 55.0F);
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, down);
        BeginWindow();
        auto frameResult = BeginFrame(runtime, fixture);
        if (frameResult.IsErr()) {
            EndWindow();
            return duct::Result<duct::dgui::DguiButtonResult>::Err(
                std::move(frameResult).TakeError());
        }
        auto frame = std::move(frameResult).Unwrap();
        auto drawn = DrawDoubleClickButton(frame.Context());
        auto ended = frame.End();
        EndWindow();
        if (drawn.IsErr()) {
            return drawn;
        }
        if (ended.IsErr()) {
            return duct::Result<duct::dgui::DguiButtonResult>::Err(std::move(ended).TakeError());
        }
        return drawn;
    };

    ASSERT_TRUE(drawFrame(true).IsOk());
    ASSERT_TRUE(drawFrame(false).IsOk());
    auto secondPress = drawFrame(true);

    ASSERT_TRUE(secondPress.IsOk()) << secondPress.GetError().Message();
    EXPECT_TRUE(secondPress.Unwrap().interaction.doublePressed);
}

TEST(DguiWidgets, InvalidButtonVariantReturnsErrBeforeDrawing) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = BeginFrame(runtime, fixture);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    auto result = duct::dgui::Button(frame.Context(),
                                     duct::dgui::DguiButtonDesc{
                                         .id = duct::dgui::DguiId{.value = "test.invalid_button"},
                                         .label = "Invalid",
                                         .variant = static_cast<duct::dgui::DguiButtonVariant>(255),
                                     });
    auto aborted = frame.Abort();

    EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("variant"), std::string_view::npos);
}

TEST(DguiWidgets, InvalidStatusBadgeKindReturnsErr) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = BeginFrame(runtime, fixture);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    auto result = duct::dgui::StatusBadge(frame.Context(),
                                          duct::dgui::DguiStatusBadgeDesc{
                                              .label = "Unknown",
                                              .kind = static_cast<duct::dgui::DguiStatusKind>(255),
                                          });
    auto aborted = frame.Abort();

    EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("status"), std::string_view::npos);
}

TEST(DguiWidgets, IconButtonRequiresActiveDguiContext) {
    auto result =
        duct::dgui::IconButton(duct::dgui::DguiFrame{}.Context(),
                               duct::dgui::DguiButtonDesc{
                                   .id = duct::dgui::DguiId{.value = "test.inactive_icon_button"},
                                   .label = "New",
                                   .iconRole = duct::ui_theme::EditorIconRole::DuctLogo,
                               });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("DguiContext"), std::string_view::npos);
}

TEST(DguiWidgets, InvalidIconRoleIsValidatedBeforeImGuiContext) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = BeginFrame(runtime, fixture);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    auto result = duct::dgui::IconButton(
        frame.Context(), duct::dgui::DguiButtonDesc{
                             .id = duct::dgui::DguiId{.value = "test.invalid_icon_button"},
                             .label = "Invalid Icon",
                             .iconRole = static_cast<duct::ui_theme::EditorIconRole>(255),
                         });
    auto aborted = frame.Abort();

    EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("icon role"), std::string_view::npos);
    EXPECT_EQ(result.GetError().Message().find("live ImGui context"), std::string::npos);
}

TEST(DguiWidgets, MissingImGuiWindowReturnsErrAfterValidation) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = BeginFrame(runtime, fixture);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    auto result = duct::dgui::Button(
        frame.Context(), duct::dgui::DguiButtonDesc{
                             .id = duct::dgui::DguiId{.value = "test.no_window"}, .label = "Run"});
    auto aborted = frame.Abort();

    EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("active ImGui window"), std::string_view::npos);
}

TEST(DguiWidgets, DisabledButtonCannotClick) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    duct::dgui::DguiRuntime runtime;
    BeginWindow();
    auto frameResult = BeginFrame(runtime, fixture);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    auto result =
        duct::dgui::Button(frame.Context(), duct::dgui::DguiButtonDesc{
                                                .id = duct::dgui::DguiId{.value = "test.disabled"},
                                                .label = "Disabled",
                                                .disabled = true,
                                            });

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndWindow();
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(result.Unwrap().interaction.pressed);
    EXPECT_EQ(result.Unwrap().interactionState, duct::dgui::DguiButtonInteractionState::Disabled);
}

TEST(DguiWidgets, ButtonInteractionStateDisablesBeforeForcedOrHover) {
    const duct::dgui::DguiInteractionResult hit{.hovered = true, .active = true};
    EXPECT_EQ(duct::dgui::ResolveDguiButtonInteractionState(
                  hit, true, true, duct::dgui::DguiButtonInteractionState::Pressed),
              duct::dgui::DguiButtonInteractionState::Disabled);
}

TEST(DguiWidgets, ButtonInteractionStateForcedStateOverridesHover) {
    const duct::dgui::DguiInteractionResult hit{.hovered = true};
    EXPECT_EQ(duct::dgui::ResolveDguiButtonInteractionState(
                  hit, false, false, duct::dgui::DguiButtonInteractionState::Selected),
              duct::dgui::DguiButtonInteractionState::Selected);
}

TEST(DguiWidgets, ButtonInteractionStatePressedBeatsHoveredAndSelected) {
    const duct::dgui::DguiInteractionResult hit{.hovered = true, .active = true};
    EXPECT_EQ(duct::dgui::ResolveDguiButtonInteractionState(hit, false, true),
              duct::dgui::DguiButtonInteractionState::Pressed);
}

TEST(DguiWidgets, ButtonInteractionStateHoveredBeatsSelected) {
    const duct::dgui::DguiInteractionResult hit{.hovered = true};
    EXPECT_EQ(duct::dgui::ResolveDguiButtonInteractionState(hit, false, true),
              duct::dgui::DguiButtonInteractionState::Hovered);
}

TEST(DguiWidgets, ButtonInteractionStateSelectedBeatsIdle) {
    const duct::dgui::DguiInteractionResult hit{};
    EXPECT_EQ(duct::dgui::ResolveDguiButtonInteractionState(hit, false, true),
              duct::dgui::DguiButtonInteractionState::Selected);
}

TEST(DguiWidgets, FoundationShellsValidateInputs) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = BeginFrame(runtime, fixture);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    EXPECT_TRUE(duct::dgui::DenseRow(frame.Context(), duct::dgui::DguiDenseRowDesc{}).IsErr());
    EXPECT_TRUE(duct::dgui::Card(
                    frame.Context(),
                    duct::dgui::DguiCardDesc{.id = duct::dgui::DguiId{.value = "test.invalid_card"},
                                             .label = "Card",
                                             .width = -1.0F})
                    .IsErr());
    EXPECT_TRUE(
        duct::dgui::SidebarItem(frame.Context(), duct::dgui::DguiSidebarItemDesc{}).IsErr());
    std::array<char, 4> query{};
    EXPECT_TRUE(duct::dgui::SearchBox(frame.Context(),
                                      duct::dgui::DguiSearchBoxDesc{
                                          .id = duct::dgui::DguiId{.value = "test.invalid_search"},
                                          .label = "Search",
                                          .buffer = query.data(),
                                          .bufferSize = 0,
                                      })
                    .IsErr());
    auto aborted = frame.Abort();
    EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
}

TEST(DguiWidgets, ValidFoundationShellsDrawInImGuiFrame) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    duct::dgui::DguiRuntime runtime;
    BeginWindow();
    auto frameResult = BeginFrame(runtime, fixture);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    std::array<char, 16> query{};

    auto row =
        duct::dgui::DenseRow(frame.Context(), duct::dgui::DguiDenseRowDesc{
                                                  .id = duct::dgui::DguiId{.value = "test.row"},
                                                  .label = "Scene",
                                                  .detail = "default.ductscene",
                                                  .status = "Ready",
                                              });
    auto card =
        duct::dgui::Card(frame.Context(), duct::dgui::DguiCardDesc{
                                              .id = duct::dgui::DguiId{.value = "test.card"},
                                              .label = "Project",
                                              .detail = "Duct Engine",
                                          });
    auto sidebar = duct::dgui::SidebarItem(frame.Context(),
                                           duct::dgui::DguiSidebarItemDesc{
                                               .id = duct::dgui::DguiId{.value = "test.sidebar"},
                                               .label = "Assets",
                                               .selected = true,
                                           });
    auto search =
        duct::dgui::SearchBox(frame.Context(), duct::dgui::DguiSearchBoxDesc{
                                                   .id = duct::dgui::DguiId{.value = "test.search"},
                                                   .label = "Search",
                                                   .buffer = query.data(),
                                                   .bufferSize = query.size(),
                                               });

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndWindow();
    EXPECT_TRUE(row.IsOk()) << row.GetError().Message();
    EXPECT_TRUE(card.IsOk()) << card.GetError().Message();
    EXPECT_TRUE(sidebar.IsOk()) << sidebar.GetError().Message();
    EXPECT_TRUE(search.IsOk()) << search.GetError().Message();
}

TEST(DguiWidgets, DenseRowClipsLongLabelAndDetailInNarrowWidth) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    duct::dgui::DguiRuntime runtime;
    BeginWindow();
    auto frameResult = BeginFrame(runtime, fixture);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    auto row = duct::dgui::DenseRow(
        frame.Context(),
        duct::dgui::DguiDenseRowDesc{
            .id = duct::dgui::DguiId{.value = "test.long_row"},
            .label = "A very long label that must not turn clipped text into invalid geometry",
            .detail = "Additional detail that may have no remaining space",
            .status = "Ready",
            .width = 120.0F,
        });

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndWindow();
    EXPECT_TRUE(row.IsOk()) << row.GetError().Message();
}

TEST(DguiVirtualList, RejectsInvalidBeginDesc) {
    duct::dgui::DguiVirtualList list;

    auto result = list.Begin(duct::dgui::DguiVirtualListDesc{
        .itemCount = -1,
        .itemHeight = 18.0F,
    });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DguiVirtualList, BasicStepContract) {
    ImGuiContextGuard guard;
    BeginWindow();
    duct::dgui::DguiVirtualList list;

    auto begin = list.Begin(duct::dgui::DguiVirtualListDesc{
        .itemCount = 12,
        .itemHeight = 18.0F,
    });
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();

    auto first = list.Step();
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    EXPECT_GE(first.Unwrap().range.start, 0);
    EXPECT_LE(first.Unwrap().range.end, 12);
    EXPECT_GE(first.Unwrap().range.end, first.Unwrap().range.start);

    auto ended = list.End();
    EndWindow();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
}

TEST(DguiVirtualList, LargeListReportsOnlyTheVisibleRanges) {
    ImGuiContextGuard guard;
    BeginWindow();
    duct::dgui::DguiVirtualList list;

    auto begin = list.Begin(duct::dgui::DguiVirtualListDesc{
        .itemCount = 500,
        .itemHeight = 24.0F,
    });
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();

    int visibleItemCount = 0;
    while (true) {
        auto step = list.Step();
        ASSERT_TRUE(step.IsOk()) << step.GetError().Message();
        if (!step.Unwrap().visible) {
            break;
        }
        visibleItemCount += step.Unwrap().range.end - step.Unwrap().range.start;
    }

    auto ended = list.End();
    EndWindow();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EXPECT_GT(visibleItemCount, 0);
    EXPECT_LT(visibleItemCount, 500);
}

TEST(DguiVirtualList, MovedFromListReturnsErr) {
    duct::dgui::DguiVirtualList source;
    duct::dgui::DguiVirtualList moved{std::move(source)};

    auto result = source.Begin(duct::dgui::DguiVirtualListDesc{
        .itemCount = 1,
        .itemHeight = 18.0F,
    });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("moved-from"), std::string_view::npos);
}
