#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_virtual_list.h"
#include "engine/ui/dgui/dgui_widgets.h"

#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <array>
#include <string>
#include <string_view>
#include <utility>

namespace {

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

[[nodiscard]] auto BeginFrame(duct::dgui::Runtime& runtime, duct::tests::ui_draw::Context& fixture)
    -> duct::Result<duct::dgui::Frame> {
    return duct::dgui::test::BeginFrame(runtime, fixture.ui);
}

struct DuplicateButtonResults {
    duct::dgui::ButtonResult first{};
    duct::dgui::ButtonResult second{};
    duct::dgui::Rect firstRect{};
    duct::dgui::Rect secondRect{};
};

[[nodiscard]] auto DrawDuplicateLabelButtons(const duct::dgui::Context& context)
    -> duct::Result<DuplicateButtonResults> {
    ImGui::SetCursorScreenPos(ImVec2{24.0F, 40.0F});
    auto first =
        duct::dgui::Button(context, duct::dgui::ButtonDesc{
                                        .id = duct::dgui::Id{.value = "test.duplicate_label.first"},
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
        context, duct::dgui::ButtonDesc{
                     .id = duct::dgui::Id{.value = "test.duplicate_label.second"},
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

[[nodiscard]] auto DrawDoubleClickButton(const duct::dgui::Context& context)
    -> duct::Result<duct::dgui::ButtonResult> {
    ImGui::SetCursorScreenPos(ImVec2{24.0F, 40.0F});
    return duct::dgui::Button(context, duct::dgui::ButtonDesc{
                                           .id = duct::dgui::Id{.value = "test.double_click"},
                                           .label = "Open",
                                           .width = 100.0F,
                                           .height = 30.0F,
                                       });
}

} // namespace

TEST(DguiWidgets, DuplicateVisibleLabelsReactThroughTheirOwnIds) {
    ImGuiContextGuard guard;
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;

    duct::dgui::Rect secondRect{};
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
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;

    const auto drawFrame = [&](bool down) -> duct::Result<duct::dgui::ButtonResult> {
        ImGui::GetIO().AddMousePosEvent(60.0F, 55.0F);
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, down);
        BeginWindow();
        auto frameResult = BeginFrame(runtime, fixture);
        if (frameResult.IsErr()) {
            EndWindow();
            return duct::Result<duct::dgui::ButtonResult>::Err(std::move(frameResult).TakeError());
        }
        auto frame = std::move(frameResult).Unwrap();
        auto drawn = DrawDoubleClickButton(frame.Context());
        auto ended = frame.End();
        EndWindow();
        if (drawn.IsErr()) {
            return drawn;
        }
        if (ended.IsErr()) {
            return duct::Result<duct::dgui::ButtonResult>::Err(std::move(ended).TakeError());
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
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto frameResult = BeginFrame(runtime, fixture);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    auto result = duct::dgui::Button(frame.Context(),
                                     duct::dgui::ButtonDesc{
                                         .id = duct::dgui::Id{.value = "test.invalid_button"},
                                         .label = "Invalid",
                                         .variant = static_cast<duct::dgui::ButtonVariant>(255),
                                     });
    auto aborted = frame.Abort();

    EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("variant"), std::string_view::npos);
}

TEST(DguiWidgets, IconButtonRequiresActiveDguiContext) {
    auto result =
        duct::dgui::IconButton(duct::dgui::Frame{}.Context(),
                               duct::dgui::ButtonDesc{
                                   .id = duct::dgui::Id{.value = "test.inactive_icon_button"},
                                   .label = "New",
                                   .iconRole = duct::ui_theme::EditorIconRole::DuctLogo,
                               });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("Context"), std::string_view::npos);
}

TEST(DguiWidgets, InvalidIconRoleIsValidatedBeforeImGuiContext) {
    ImGuiContextGuard guard;
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto frameResult = BeginFrame(runtime, fixture);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    auto result = duct::dgui::IconButton(
        frame.Context(), duct::dgui::ButtonDesc{
                             .id = duct::dgui::Id{.value = "test.invalid_icon_button"},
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
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto frameResult = BeginFrame(runtime, fixture);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    auto result = duct::dgui::Button(
        frame.Context(),
        duct::dgui::ButtonDesc{.id = duct::dgui::Id{.value = "test.no_window"}, .label = "Run"});
    auto aborted = frame.Abort();

    EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("active ImGui window"), std::string_view::npos);
}

TEST(DguiWidgets, DisabledButtonCannotClick) {
    ImGuiContextGuard guard;
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    BeginWindow();
    auto frameResult = BeginFrame(runtime, fixture);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    auto result =
        duct::dgui::Button(frame.Context(), duct::dgui::ButtonDesc{
                                                .id = duct::dgui::Id{.value = "test.disabled"},
                                                .label = "Disabled",
                                                .disabled = true,
                                            });

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndWindow();
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(result.Unwrap().interaction.pressed);
    EXPECT_EQ(result.Unwrap().interactionState, duct::dgui::ButtonInteractionState::Disabled);
}

TEST(DguiWidgets, ButtonInteractionStateDisablesBeforeForcedOrHover) {
    const duct::dgui::InteractionResult hit{.hovered = true, .active = true};
    EXPECT_EQ(duct::dgui::ResolveButtonInteractionState(
                  hit, true, true, duct::dgui::ButtonInteractionState::Pressed),
              duct::dgui::ButtonInteractionState::Disabled);
}

TEST(DguiWidgets, ButtonInteractionStateForcedStateOverridesHover) {
    const duct::dgui::InteractionResult hit{.hovered = true};
    EXPECT_EQ(duct::dgui::ResolveButtonInteractionState(
                  hit, false, false, duct::dgui::ButtonInteractionState::Selected),
              duct::dgui::ButtonInteractionState::Selected);
}

TEST(DguiWidgets, ButtonInteractionStatePressedBeatsHoveredAndSelected) {
    const duct::dgui::InteractionResult hit{.hovered = true, .active = true};
    EXPECT_EQ(duct::dgui::ResolveButtonInteractionState(hit, false, true),
              duct::dgui::ButtonInteractionState::Pressed);
}

TEST(DguiWidgets, ButtonInteractionStateHoveredBeatsSelected) {
    const duct::dgui::InteractionResult hit{.hovered = true};
    EXPECT_EQ(duct::dgui::ResolveButtonInteractionState(hit, false, true),
              duct::dgui::ButtonInteractionState::Hovered);
}

TEST(DguiWidgets, ButtonInteractionStateSelectedBeatsIdle) {
    const duct::dgui::InteractionResult hit{};
    EXPECT_EQ(duct::dgui::ResolveButtonInteractionState(hit, false, true),
              duct::dgui::ButtonInteractionState::Selected);
}

TEST(DguiVirtualList, RejectsInvalidBeginDesc) {
    duct::dgui::VirtualList list;

    auto result = list.Begin(duct::dgui::VirtualListDesc{
        .itemCount = -1,
        .itemHeight = 18.0F,
    });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DguiVirtualList, BasicStepContract) {
    ImGuiContextGuard guard;
    BeginWindow();
    duct::dgui::VirtualList list;

    auto begin = list.Begin(duct::dgui::VirtualListDesc{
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
    duct::dgui::VirtualList list;

    auto begin = list.Begin(duct::dgui::VirtualListDesc{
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
    duct::dgui::VirtualList source;
    duct::dgui::VirtualList moved{std::move(source)};

    auto result = source.Begin(duct::dgui::VirtualListDesc{
        .itemCount = 1,
        .itemHeight = 18.0F,
    });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("moved-from"), std::string_view::npos);
}

TEST(DguiWidgets, InputQueryBeforeProductWindowsDoesNotDrawTheImplicitWindow) {
    ImGuiContextGuard native;
    duct::tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    duct::dgui::Runtime runtime;
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_HasMouseHoveredViewport;
    for (const bool overHost : {true, false}) {
        io.AddMouseViewportEvent(overHost ? ImGui::GetMainViewport()->ID : 0);
        ImGui::NewFrame();
        auto created = BeginFrame(runtime, fixture);
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        auto frame = std::move(created).Unwrap();
        const auto* implicit = ImGui::GetCurrentWindowRead();
        ASSERT_TRUE(implicit->IsFallbackWindow);
        const auto input = duct::dgui::QueryInputState(frame.Context());
        ASSERT_TRUE(input.IsOk()) << input.GetError().Message();
        EXPECT_EQ(input.Unwrap().pointerHoverAllowed, overHost);
        EXPECT_FALSE(implicit->WriteAccessed);
        ASSERT_TRUE(frame.End().IsOk());
        ImGui::Render();
        EXPECT_FALSE(implicit->Active);
        EXPECT_EQ(ImGui::GetDrawData()->TotalVtxCount, 0);
    }
}
