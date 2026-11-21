#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/editor_widgets/duct_command_menu.h"
#include "engine/ui/editor_widgets/duct_tooltip.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace {

[[nodiscard]] auto DrawMenu(duct::dgui::Runtime& runtime, duct::tests::ui_draw::Context& fixture,
                            const duct::editor_widgets::CommandMenuDesc& desc,
                            duct::dgui::Rect* observed = nullptr)
    -> duct::Result<duct::editor_widgets::CommandMenuResult> {
    duct::dgui::test::ImGuiWindowScope window{"command menu host", 320.0F, 240.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::CommandMenuResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    if (observed)
        DUCT_TRY(frame.ObserveSemanticTarget(std::string(desc.popupId) + ".item.locked"));
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::CommandMenuResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::editor_widgets::CommandMenu(frame.Context(), canvas, desc);
    if (observed) {
        DUCT_TRY_ASSIGN(const auto target, frame.ObservedSemanticTarget());
        *observed = target.logicalRect;
    }
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::CommandMenuResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

[[nodiscard]] auto FindOpenPopup() noexcept -> const ImGuiWindow* {
    if (GImGui == nullptr) {
        return nullptr;
    }
    for (const ImGuiWindow* window : GImGui->Windows) {
        if ((window->Flags & ImGuiWindowFlags_Popup) != 0 && window->Active) {
            return window;
        }
    }
    return nullptr;
}

[[nodiscard]] auto CollectOpenPopups() -> std::vector<const ImGuiWindow*> {
    std::vector<const ImGuiWindow*> popups;
    if (GImGui == nullptr) {
        return popups;
    }
    for (const ImGuiWindow* window : GImGui->Windows) {
        if ((window->Flags & ImGuiWindowFlags_Popup) != 0 && window->Active) {
            popups.push_back(window);
        }
    }
    return popups;
}

[[nodiscard]] auto PackedThemeColor(const duct::ui_theme::RuntimeStore& theme,
                                    duct::ui_theme::ColorRole role) -> ImU32 {
    const auto color = duct::ui_theme::TryColor(theme, role);
    EXPECT_TRUE(color.IsOk()) << color.GetError().Message();
    const auto value = color.Unwrap();
    return ImGui::ColorConvertFloat4ToU32(ImVec4{value.x, value.y, value.z, value.w});
}

[[nodiscard]] auto PopupContainsPackedColor(const ImGuiWindow* popup, ImU32 expected) -> bool {
    if (popup == nullptr || popup->DrawList == nullptr) {
        return false;
    }
    for (int index = 0; index < popup->DrawList->VtxBuffer.Size; ++index) {
        if ((popup->DrawList->VtxBuffer[index].col & 0x00FFFFFFU) == (expected & 0x00FFFFFFU)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto PopupBandContainsOpaquePackedColor(const ImGuiWindow* popup, ImVec2 min,
                                                      ImVec2 max, ImU32 expected) -> bool {
    if (popup == nullptr || popup->DrawList == nullptr) {
        return false;
    }
    for (int index = 0; index < popup->DrawList->VtxBuffer.Size; ++index) {
        const ImDrawVert& vertex = popup->DrawList->VtxBuffer[index];
        if (vertex.pos.x < min.x || vertex.pos.x > max.x || vertex.pos.y < min.y ||
            vertex.pos.y > max.y) {
            continue;
        }
        if ((vertex.col & 0x00FFFFFFU) == (expected & 0x00FFFFFFU) && (vertex.col >> 24) >= 0xC0U) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST(DuctCommandMenu, ContextTitleUsesDisabledBodyAndCannotActivate) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 240.0F);
    duct::tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    duct::dgui::Runtime runtime;
    constexpr std::array<duct::editor_widgets::CommandMenuItem, 1> items{{
        {.id = "delete", .label = "Delete"},
    }};
    duct::editor_widgets::CommandMenuDesc desc{.popupId = "test.context.title",
                                               .origin = {8, 8},
                                               .items = items,
                                               .title = "2 objects",
                                               .openRequested = true};
    ASSERT_TRUE(DrawMenu(runtime, fixture, desc).IsOk());
    desc.openRequested = false;
    ASSERT_TRUE(DrawMenu(runtime, fixture, desc).IsOk());
    const auto* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    const auto title =
        duct::dgui::test::RecordWindowLabelDrawCommands("2 objects", 11.0F, popup->Name);
    ASSERT_EQ(title.size(), 1U);
    EXPECT_EQ(title.front().textColor,
              PackedThemeColor(fixture.theme, duct::ui_theme::ColorRole::TextDisabled));
    // Two 24px rows, an 8px separator, and 4+1px shell on each side.
    EXPECT_FLOAT_EQ(popup->Size.y, 66.0F);
    ImGui::GetIO().AddMousePosEvent(popup->Pos.x + 20, popup->Pos.y + 15);
    ASSERT_TRUE(DrawMenu(runtime, fixture, desc).IsOk());
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    ASSERT_TRUE(DrawMenu(runtime, fixture, desc).IsOk());
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    const auto clicked = DrawMenu(runtime, fixture, desc);
    ASSERT_TRUE(clicked.IsOk());
    EXPECT_FALSE(clicked.Unwrap().activatedId.has_value());
}

TEST(DuctTooltip, FlipsLeftWhenTheHostRightEdgeCannotFitIt) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 240.0F);
    duct::tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    duct::dgui::Runtime runtime;
    duct::dgui::test::ImGuiWindowScope host{"tooltip position host", 320.0F, 240.0F};
    auto frame = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frame.IsOk());
    auto canvas = duct::dgui::Canvas::Create(frame.Unwrap());
    ASSERT_TRUE(canvas.IsOk());
    auto body = frame.Unwrap().Context().ResolveFont(duct::ui_theme::FontRole::Body);
    auto annotation = frame.Unwrap().Context().ResolveFont(duct::ui_theme::FontRole::Annotation);
    auto scale = frame.Unwrap().Context().LayoutScale();
    ASSERT_TRUE(body.IsOk());
    ASSERT_TRUE(annotation.IsOk());
    ASSERT_TRUE(scale.IsOk());
    auto positioned = duct::editor_widgets::PositionTooltip(
        canvas.Unwrap(), {.title = "Save", .hint = "No unsaved changes"},
        {.min = {240.0F, 30.0F}, .max = {310.0F, 54.0F}},
        {.min = {0.0F, 0.0F}, .max = {320.0F, 240.0F}},
        {.bodyFont = body.Unwrap(), .annotationFont = annotation.Unwrap()}, {}, scale.Unwrap());
    ASSERT_TRUE(positioned.IsOk()) << positioned.GetError().Message();
    // Catalog Tooltip: 174px minimum width, 7px offset, aligned to the anchor's top.
    EXPECT_FLOAT_EQ(positioned.Unwrap().min.x, 59.0F);
    EXPECT_FLOAT_EQ(positioned.Unwrap().min.y, 30.0F);
    EXPECT_FLOAT_EQ(positioned.Unwrap().Width(), 174.0F);
    ASSERT_TRUE(frame.Unwrap().End().IsOk());
}

TEST(DuctTooltip, DwellRestartsAfterMovementScrollingAndDraggingWithoutTakingEscape) {
    namespace dgui = duct::dgui;
    dgui::test::ImGuiContextGuard guard(320, 240);
    duct::tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    dgui::test::SetFrameDelta(0.1F);
    const auto tick = [&](bool hovered = true) -> duct::Result<bool> {
        dgui::test::ImGuiWindowScope host{"tooltip input host", 320, 240};
        DUCT_TRY_ASSIGN(auto frame, dgui::test::BeginFrame(runtime, fixture.ui));
        DUCT_TRY_ASSIGN(const auto ready,
                        duct::editor_widgets::TooltipReady(frame.Context(), {"target"}, hovered));
        if (ImGui::IsKeyDown(ImGuiKey_Escape))
            EXPECT_TRUE(ImGui::IsKeyPressed(ImGuiKey_Escape, false));
        DUCT_TRY_ASSIGN([[maybe_unused]] auto ended, frame.End());
        return duct::Result<bool>::Ok(ready);
    };
    dgui::test::QueueMousePosition(44, 82);
    EXPECT_FALSE(tick().Unwrap());
    EXPECT_FALSE(tick().Unwrap());
    dgui::test::QueueMousePosition(54, 82);
    for (int i = 0; i < 5; ++i)
        EXPECT_FALSE(tick().Unwrap());
    EXPECT_TRUE(tick().Unwrap());
    dgui::test::QueueKey(ImGuiKey_Escape, true);
    EXPECT_FALSE(tick().Unwrap());
    dgui::test::QueueKey(ImGuiKey_Escape, false);
    for (int i = 0; i < 6; ++i)
        EXPECT_FALSE(tick().Unwrap());
    EXPECT_FALSE(tick(false).Unwrap());
    for (int i = 0; i < 5; ++i)
        EXPECT_FALSE(tick().Unwrap());
    EXPECT_TRUE(tick().Unwrap());
    dgui::test::QueueMouseWheel(1.0F);
    EXPECT_FALSE(tick().Unwrap());
    dgui::test::QueuePrimaryMouseButton(true);
    for (int i = 0; i < 6; ++i)
        EXPECT_FALSE(tick().Unwrap());
    dgui::test::QueuePrimaryMouseButton(false);
    for (int i = 0; i < 5; ++i)
        EXPECT_FALSE(tick().Unwrap());
    EXPECT_TRUE(tick().Unwrap());
}

TEST(DuctTooltip, KeyboardFocusKeepsTheTooltipAnchoredWithoutPointerHover) {
    namespace dgui = duct::dgui;
    dgui::test::ImGuiContextGuard guard(320, 240);
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    duct::tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    dgui::test::SetFrameDelta(0.1F);
    const auto tick = [&](bool acquireKeyboardFocus = false) -> duct::Result<bool> {
        dgui::test::ImGuiWindowScope host{"tooltip keyboard host", 320, 240};
        ImGui::Button("Name");
        if (acquireKeyboardFocus) {
            ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
            ImGui::GetCurrentContext()->NavHighlightItemUnderNav = true;
        }
        DUCT_TRY_ASSIGN(auto frame, dgui::test::BeginFrame(runtime, fixture.ui));
        DUCT_TRY_ASSIGN(const auto ready,
                        duct::editor_widgets::TooltipReady(frame.Context(), {"second"}, false,
                                                           ImGui::IsItemFocused()));
        DUCT_TRY_ASSIGN([[maybe_unused]] auto ended, frame.End());
        return duct::Result<bool>::Ok(ready);
    };
    EXPECT_FALSE(tick().Unwrap());
    EXPECT_FALSE(tick(true).Unwrap());
    for (int i = 0; i < 4; ++i)
        EXPECT_FALSE(tick().Unwrap());
    EXPECT_TRUE(tick().Unwrap());
}

TEST(DuctCommandMenu, RejectsInvalidStaticContractsBeforeDrawing) {
    duct::dgui::Canvas inactiveCanvas;
    const duct::dgui::Frame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();
    constexpr std::array<duct::editor_widgets::CommandMenuItem, 1> items{{
        {.id = "save", .label = "Save"},
    }};

    auto missingId = duct::editor_widgets::CommandMenu(
        inactiveContext, inactiveCanvas,
        {.popupId = {}, .origin = {.x = 8.0F, .y = 8.0F}, .items = items});
    ASSERT_TRUE(missingId.IsErr());
    EXPECT_EQ(missingId.GetError().Code(), duct::ErrorCode::InvalidData);

    auto empty = duct::editor_widgets::CommandMenu(
        inactiveContext, inactiveCanvas,
        {.popupId = "test.command_menu", .origin = {.x = 8.0F, .y = 8.0F}, .items = {}});
    ASSERT_TRUE(empty.IsErr());
    EXPECT_EQ(empty.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctCommandMenu, PopupShellUsesSurfaceChromeAndPrimaryText) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 240.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    constexpr std::array items{
        duct::editor_widgets::CommandMenuItem{.id = "save", .label = "Save"},
        duct::editor_widgets::CommandMenuItem{.id = "open", .label = "Open"},
    };
    const duct::editor_widgets::CommandMenuDesc desc{
        .popupId = "test.command_menu.popup",
        .origin = {.x = 24.0F, .y = 36.0F},
        .items = items,
        .openRequested = true,
    };

    auto opened = DrawMenu(runtime, fixture, desc);
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_TRUE(opened.Unwrap().visible);

    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    EXPECT_FALSE(popup->ScrollbarY);
    EXPECT_FALSE(popup->ScrollbarX);
    EXPECT_FLOAT_EQ(popup->Size.y, 24.0F * 2.0F + 8.0F + 2.0F);

    const auto chrome = PackedThemeColor(fixture.theme, duct::ui_theme::ColorRole::SurfaceChrome);
    const auto popupGray = PackedThemeColor(fixture.theme, duct::ui_theme::ColorRole::SurfacePopup);
    const auto primary = PackedThemeColor(fixture.theme, duct::ui_theme::ColorRole::TextPrimary);
    const auto secondary =
        PackedThemeColor(fixture.theme, duct::ui_theme::ColorRole::TextSecondary);
    EXPECT_NE(chrome & 0x00FFFFFFU, popupGray & 0x00FFFFFFU);
    EXPECT_TRUE(PopupContainsPackedColor(popup, chrome));
    EXPECT_FALSE(PopupContainsPackedColor(popup, popupGray));
    EXPECT_TRUE(PopupContainsPackedColor(popup, primary));
    EXPECT_NE(primary & 0x00FFFFFFU, secondary & 0x00FFFFFFU);
    EXPECT_FALSE(PopupContainsPackedColor(popup, secondary));
}

TEST(DuctCommandMenu, ShortcutColumnUsesBodyFontMetrics) {
    duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
    duct::tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    duct::dgui::Runtime runtime;
    constexpr std::array items{
        duct::editor_widgets::CommandMenuItem{
            .id = "save_all", .label = "Save All Documents", .shortcut = "Ctrl+Shift+Alt+S"},
    };
    auto labelFont = duct::ui_theme::TryFont(fixture.theme, duct::ui_theme::FontRole::PanelTitle);
    auto shortcutFont = duct::ui_theme::TryFont(fixture.theme, duct::ui_theme::FontRole::Body);
    ASSERT_TRUE(labelFont.IsOk());
    ASSERT_TRUE(shortcutFont.IsOk());
    EXPECT_FLOAT_EQ(shortcutFont.Unwrap().sizePx, 11.0F);
    duct::dgui::test::ImGuiWindowScope host{"shortcut font host", 640.0F, 400.0F};
    auto frame = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frame.IsOk());
    auto canvas = duct::dgui::Canvas::Create(frame.Unwrap());
    ASSERT_TRUE(canvas.IsOk());
    auto label = canvas.Unwrap().MeasureText(labelFont.Unwrap(), "Save All Documents");
    auto shortcut = canvas.Unwrap().MeasureText(shortcutFont.Unwrap(), "Ctrl+Shift+Alt+S");
    ASSERT_TRUE(label.IsOk());
    ASSERT_TRUE(shortcut.IsOk());
    // Catalog Command menu: 18px gap, 8px row padding, 4px shell padding, 1px border.
    const float expectedWidth =
        std::ceil(label.Unwrap().x + shortcut.Unwrap().x + 18.0F + 2.0F * (8.0F + 4.0F + 1.0F));
    ASSERT_GT(expectedWidth, 160.0F);
    auto opened = duct::editor_widgets::CommandMenu(frame.Unwrap().Context(), canvas.Unwrap(),
                                                    {.popupId = "test.command_menu.shortcut_font",
                                                     .origin = {.x = 20.0F, .y = 30.0F},
                                                     .items = items,
                                                     .openRequested = true});
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    const auto* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    EXPECT_FLOAT_EQ(popup->Size.x, expectedWidth);
    ASSERT_TRUE(frame.Unwrap().End().IsOk());
}

TEST(DuctCommandMenu, WidthOmitsCheckSlotWhenNoItemProjectsChecked) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 240.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    constexpr std::array plain{
        duct::editor_widgets::CommandMenuItem{.id = "save", .label = "Reset Workspace Layout"},
    };
    constexpr std::array checked{
        duct::editor_widgets::CommandMenuItem{
            .id = "save", .label = "Reset Workspace Layout", .checked = true},
    };

    auto plainOpened = DrawMenu(runtime, fixture,
                                {.popupId = "test.command_menu.plain",
                                 .origin = {.x = 20.0F, .y = 30.0F},
                                 .items = plain,
                                 .openRequested = true});
    ASSERT_TRUE(plainOpened.IsOk()) << plainOpened.GetError().Message();
    const ImGuiWindow* plainPopup = FindOpenPopup();
    ASSERT_NE(plainPopup, nullptr);
    const float plainWidth = plainPopup->Size.x;

    auto checkedOpened = DrawMenu(runtime, fixture,
                                  {.popupId = "test.command_menu.checked",
                                   .origin = {.x = 20.0F, .y = 80.0F},
                                   .items = checked,
                                   .openRequested = true});
    ASSERT_TRUE(checkedOpened.IsOk()) << checkedOpened.GetError().Message();
    const ImGuiWindow* checkedPopup = FindOpenPopup();
    ASSERT_NE(checkedPopup, nullptr);
    EXPECT_GT(checkedPopup->Size.x, plainWidth);
}

TEST(DuctCommandMenu, ShortLabelsUseFamilyMinimumOuterWidth) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 240.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    constexpr std::array items{
        duct::editor_widgets::CommandMenuItem{.id = "save", .label = "Save"},
        duct::editor_widgets::CommandMenuItem{.id = "open", .label = "Open"},
    };
    auto opened = DrawMenu(runtime, fixture,
                           {.popupId = "test.command_menu.min_width",
                            .origin = {.x = 20.0F, .y = 30.0F},
                            .items = items,
                            .openRequested = true});
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    EXPECT_GE(popup->Size.x, 160.0F);
    EXPECT_FALSE(popup->ScrollbarX);
}

TEST(DuctCommandMenu, SeparatorAddsCompactStripWithoutActivating) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 240.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    constexpr std::array items{
        duct::editor_widgets::CommandMenuItem{.id = "save", .label = "Save"},
        duct::editor_widgets::CommandMenuItem{
            .kind = duct::editor_widgets::CommandMenuItemKind::Separator},
        duct::editor_widgets::CommandMenuItem{.id = "quit", .label = "Quit"},
    };
    auto opened = DrawMenu(runtime, fixture,
                           {.popupId = "test.command_menu.separator",
                            .origin = {.x = 20.0F, .y = 30.0F},
                            .items = items,
                            .openRequested = true});
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_FALSE(opened.Unwrap().activatedId.has_value());
    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    EXPECT_FLOAT_EQ(popup->Size.y, 24.0F * 2.0F + 8.0F + 8.0F + 2.0F);
}

TEST(DuctCommandMenu, DisabledCommandDoesNotActivate) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 240.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    constexpr std::array items{
        duct::editor_widgets::CommandMenuItem{.id = "save", .label = "Save"},
        duct::editor_widgets::CommandMenuItem{.id = "locked",
                                              .label = "Locked",
                                              .disabledReason = "Select a mesh first",
                                              .disabled = true},
    };
    const duct::editor_widgets::CommandMenuDesc desc{
        .popupId = "test.command_menu.disabled",
        .origin = {.x = 24.0F, .y = 36.0F},
        .items = items,
        .openRequested = true,
    };

    duct::dgui::Rect row;
    auto opened = DrawMenu(runtime, fixture, desc, &row);
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    ASSERT_TRUE(opened.Unwrap().visible);
    const float x = (row.min.x + row.max.x) * 0.5F;
    const float y = (row.min.y + row.max.y) * 0.5F;

    duct::dgui::test::QueueMousePosition(x, y);
    duct::dgui::test::SetFrameDelta(0.1F);
    auto hovered = DrawMenu(runtime, fixture, desc);
    ASSERT_TRUE(hovered.IsOk()) << hovered.GetError().Message();
    ASSERT_NE(FindOpenPopup(), nullptr);
    const auto beforeTip = FindOpenPopup()->DrawList->VtxBuffer.Size;
    for (int i = 0; i < 8; ++i)
        ASSERT_TRUE(DrawMenu(runtime, fixture, desc).IsOk());
    ASSERT_NE(FindOpenPopup(), nullptr);
    EXPECT_GT(FindOpenPopup()->DrawList->VtxBuffer.Size, beforeTip);
    duct::dgui::test::QueueMousePosition(x, y);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    auto pressed = DrawMenu(runtime, fixture, desc);
    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();
    duct::dgui::test::QueueMousePosition(x, y);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto released = DrawMenu(runtime, fixture, desc);
    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
    EXPECT_FALSE(released.Unwrap().activatedId.has_value());
}

TEST(DuctCommandMenu, SuppressedPointerHoverDoesNotOpenChildPopup) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 240.0F);
    duct::tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    duct::dgui::Runtime runtime;
    static constexpr std::array children{
        duct::editor_widgets::CommandMenuItem{.id = "hierarchy", .label = "Hierarchy"},
    };
    const std::array items{
        duct::editor_widgets::CommandMenuItem{.kind =
                                                  duct::editor_widgets::CommandMenuItemKind::Group,
                                              .id = "panels",
                                              .label = "Panels",
                                              .children = children},
    };
    const duct::editor_widgets::CommandMenuDesc desc{
        .popupId = "test.command_menu.suppressed_hover",
        .origin = {20.0F, 30.0F},
        .items = items,
        .openRequested = true,
    };
    ASSERT_TRUE(DrawMenu(runtime, fixture, desc).IsOk());
    const auto* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    const ImVec2 point{popup->WorkRect.Min.x + 20.0F, popup->WorkRect.Min.y + 12.0F};
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouse;
    for (int frame = 0; frame < 3; ++frame) {
        duct::dgui::test::QueueMousePosition(point.x, point.y);
        ASSERT_TRUE(DrawMenu(runtime, fixture, desc).IsOk());
        EXPECT_EQ(CollectOpenPopups().size(), 1U);
    }
}

TEST(DuctCommandMenu, ChildPopupIsAtLeastAsWideAsParent) {
    duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    static constexpr std::array children{
        duct::editor_widgets::CommandMenuItem{
            .id = "hierarchy", .label = "Hierarchy", .checked = true},
        duct::editor_widgets::CommandMenuItem{
            .id = "inspector", .label = "Inspector", .checked = false},
    };
    const std::array items{
        duct::editor_widgets::CommandMenuItem{
            .kind = duct::editor_widgets::CommandMenuItemKind::Group,
            .id = "panels",
            .label = "Panels",
            .children = children,
        },
        duct::editor_widgets::CommandMenuItem{.id = "reset", .label = "Reset Workspace Layout"},
    };
    const duct::editor_widgets::CommandMenuDesc desc{
        .popupId = "test.command_menu.tree",
        .origin = {.x = 20.0F, .y = 30.0F},
        .items = items,
        .openRequested = true,
    };

    auto opened = DrawMenu(runtime, fixture, desc);
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    const ImGuiWindow* root = FindOpenPopup();
    ASSERT_NE(root, nullptr);
    const float x = (root->WorkRect.Min.x + root->WorkRect.Max.x) * 0.5F;
    const float y = root->WorkRect.Min.y + 12.0F;

    duct::dgui::test::QueueMousePosition(x, y);
    auto hovered = DrawMenu(runtime, fixture, desc);
    ASSERT_TRUE(hovered.IsOk()) << hovered.GetError().Message();
    duct::dgui::test::QueueMousePosition(x, y);
    auto childOpened = DrawMenu(runtime, fixture, desc);
    ASSERT_TRUE(childOpened.IsOk()) << childOpened.GetError().Message();

    const auto popups = CollectOpenPopups();
    ASSERT_EQ(popups.size(), 2U);
    const ImGuiWindow* parentPopup = popups[0]->Pos.x <= popups[1]->Pos.x ? popups[0] : popups[1];
    const ImGuiWindow* childPopup = parentPopup == popups[0] ? popups[1] : popups[0];
    EXPECT_GE(childPopup->Size.x, parentPopup->Size.x);
    EXPECT_FALSE(parentPopup->ScrollbarY);
    EXPECT_FALSE(childPopup->ScrollbarY);
}

TEST(DuctCommandMenu, OpenGroupRowUsesRaisedHoverNotActive) {
    duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    static constexpr std::array children{
        duct::editor_widgets::CommandMenuItem{
            .id = "hierarchy", .label = "Hierarchy", .checked = true},
        duct::editor_widgets::CommandMenuItem{
            .id = "inspector", .label = "Inspector", .checked = false},
    };
    const std::array items{
        duct::editor_widgets::CommandMenuItem{
            .kind = duct::editor_widgets::CommandMenuItemKind::Group,
            .id = "panels",
            .label = "Panels",
            .children = children,
        },
        duct::editor_widgets::CommandMenuItem{.id = "reset", .label = "Reset Workspace Layout"},
    };
    const duct::editor_widgets::CommandMenuDesc desc{
        .popupId = "test.command_menu.open_hover",
        .origin = {.x = 20.0F, .y = 30.0F},
        .items = items,
        .openRequested = true,
    };

    auto opened = DrawMenu(runtime, fixture, desc);
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    const ImGuiWindow* root = FindOpenPopup();
    ASSERT_NE(root, nullptr);
    const float x = (root->WorkRect.Min.x + root->WorkRect.Max.x) * 0.5F;
    const float y = root->WorkRect.Min.y + 12.0F;

    duct::dgui::test::QueueMousePosition(x, y);
    auto hovered = DrawMenu(runtime, fixture, desc);
    ASSERT_TRUE(hovered.IsOk()) << hovered.GetError().Message();
    duct::dgui::test::QueueMousePosition(x, y);
    auto childOpened = DrawMenu(runtime, fixture, desc);
    ASSERT_TRUE(childOpened.IsOk()) << childOpened.GetError().Message();

    const auto popups = CollectOpenPopups();
    ASSERT_EQ(popups.size(), 2U);
    const ImGuiWindow* parentPopup = popups[0]->Pos.x <= popups[1]->Pos.x ? popups[0] : popups[1];
    const ImGuiWindow* childPopup = parentPopup == popups[0] ? popups[1] : popups[0];
    ASSERT_NE(childPopup, nullptr);

    const auto raisedHover =
        PackedThemeColor(fixture.theme, duct::ui_theme::ColorRole::SurfaceRaisedHover);
    const auto active = PackedThemeColor(fixture.theme, duct::ui_theme::ColorRole::SurfaceActive);
    EXPECT_NE(raisedHover & 0x00FFFFFFU, active & 0x00FFFFFFU);
    const ImVec2 highlightMin{parentPopup->WorkRect.Min.x, parentPopup->WorkRect.Min.y + 1.0F};
    const ImVec2 highlightMax{parentPopup->WorkRect.Max.x, parentPopup->WorkRect.Min.y + 23.0F};
    EXPECT_TRUE(
        PopupBandContainsOpaquePackedColor(parentPopup, highlightMin, highlightMax, raisedHover));
    EXPECT_FALSE(
        PopupBandContainsOpaquePackedColor(parentPopup, highlightMin, highlightMax, active));
}

TEST(DuctCommandMenu, SwitchingRootGroupClosesPreviousChildOverlay) {
    duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    static constexpr std::array panelChildren{
        duct::editor_widgets::CommandMenuItem{
            .id = "hierarchy", .label = "Hierarchy", .checked = true},
        duct::editor_widgets::CommandMenuItem{
            .id = "inspector", .label = "Inspector", .checked = false},
    };
    static constexpr std::array utilityChildren{
        duct::editor_widgets::CommandMenuItem{
            .id = "console", .label = "Console", .checked = false},
    };
    const std::array items{
        duct::editor_widgets::CommandMenuItem{
            .kind = duct::editor_widgets::CommandMenuItemKind::Group,
            .id = "panels",
            .label = "Panels",
            .children = panelChildren,
        },
        duct::editor_widgets::CommandMenuItem{
            .kind = duct::editor_widgets::CommandMenuItemKind::Group,
            .id = "utilities",
            .label = "Utilities",
            .children = utilityChildren,
        },
    };
    const duct::editor_widgets::CommandMenuDesc desc{
        .popupId = "test.command_menu.switch_group",
        .origin = {.x = 20.0F, .y = 30.0F},
        .items = items,
        .openRequested = true,
    };

    auto opened = DrawMenu(runtime, fixture, desc);
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    const ImGuiWindow* root = FindOpenPopup();
    ASSERT_NE(root, nullptr);
    const float x = (root->WorkRect.Min.x + root->WorkRect.Max.x) * 0.5F;
    const float firstRowY = root->WorkRect.Min.y + 12.0F;
    const float secondRowY = root->WorkRect.Min.y + 24.0F + 12.0F;

    duct::dgui::test::QueueMousePosition(x, firstRowY);
    auto hoveredFirst = DrawMenu(runtime, fixture, desc);
    ASSERT_TRUE(hoveredFirst.IsOk()) << hoveredFirst.GetError().Message();
    duct::dgui::test::QueueMousePosition(x, firstRowY);
    auto firstChild = DrawMenu(runtime, fixture, desc);
    ASSERT_TRUE(firstChild.IsOk()) << firstChild.GetError().Message();
    ASSERT_EQ(CollectOpenPopups().size(), 2U);

    duct::dgui::test::QueueMousePosition(x, secondRowY);
    auto hoveredSecond = DrawMenu(runtime, fixture, desc);
    ASSERT_TRUE(hoveredSecond.IsOk()) << hoveredSecond.GetError().Message();
    duct::dgui::test::QueueMousePosition(x, secondRowY);
    auto secondChild = DrawMenu(runtime, fixture, desc);
    ASSERT_TRUE(secondChild.IsOk()) << secondChild.GetError().Message();
    EXPECT_EQ(CollectOpenPopups().size(), 2U);
}

TEST(DuctTooltip, WrappedRegistrationTitleGrowsHeightAndKeepsTheStandardWidthLimit) {
    duct::dgui::test::ImGuiContextGuard guard(600.0F, 400.0F);
    duct::tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    duct::dgui::Runtime runtime;
    duct::dgui::test::ImGuiWindowScope host{"tooltip wrap host", 600, 400};
    auto frame = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frame.IsOk());
    auto canvas = duct::dgui::Canvas::Create(frame.Unwrap());
    ASSERT_TRUE(canvas.IsOk());
    auto font = frame.Unwrap().Context().ResolveFont(duct::ui_theme::FontRole::Body);
    auto annotation = frame.Unwrap().Context().ResolveFont(duct::ui_theme::FontRole::Annotation);
    auto scale = frame.Unwrap().Context().LayoutScale();
    ASSERT_TRUE(font.IsOk());
    ASSERT_TRUE(annotation.IsOk());
    ASSERT_TRUE(scale.IsOk());
    const duct::editor_widgets::TooltipStyle style{.bodyFont = font.Unwrap(),
                                                   .annotationFont = annotation.Unwrap()};
    const std::string title(160, 'W');
    auto position = duct::editor_widgets::PositionTooltip(
        canvas.Unwrap(), {.title = title, .wrapTitle = true}, {{10, 10}, {20, 20}},
        {{0, 0}, {600, 400}}, style, {}, scale.Unwrap());
    ASSERT_TRUE(position.IsOk());
    EXPECT_FLOAT_EQ(position.Unwrap().Width(), 280);
    EXPECT_GT(position.Unwrap().Height(), 2 * font.Unwrap().sizePx + 12);
    EXPECT_LE(position.Unwrap().max.y, 400);
    ASSERT_TRUE(duct::editor_widgets::Tooltip(
                    canvas.Unwrap(), {.rect = position.Unwrap(), .title = title, .wrapTitle = true},
                    style, {}, scale.Unwrap())
                    .IsOk());
    ASSERT_TRUE(frame.Unwrap().End().IsOk());
}

TEST(DuctCommandMenu, ViewportRegionUsesSharedTranslucentShellAndSubmitsOneCheckAction) {
    using namespace duct::editor_widgets;
    for (const float scale : {1.0F, 1.5F}) {
        for (const bool checked : {false, true}) {
            SCOPED_TRACE(scale);
            SCOPED_TRACE(checked);
            duct::dgui::test::ImGuiContextGuard native{640, 480};
            duct::tests::ui_draw::Context fixture;
            ASSERT_TRUE(
                fixture
                    .Initialize({.themeUserScale = scale,
                                 .drawScale = {.userScale = scale, .fontRasterScale = scale}})
                    .IsOk());
            duct::dgui::Runtime runtime;
            const std::array items{
                CommandMenuItem{.id = "icons", .label = "Icons", .checked = checked}};
            CommandMenuDesc desc{.popupId = "viewport.show",
                                 .origin = {20, 30},
                                 .items = items,
                                 .openRequested = true,
                                 .region = CommandMenuRegion::Viewport};
            ASSERT_TRUE(DrawMenu(runtime, fixture, desc).IsOk());
            desc.openRequested = false;
            ASSERT_TRUE(DrawMenu(runtime, fixture, desc).IsOk());
            const auto* popup = FindOpenPopup();
            ASSERT_NE(popup, nullptr);
            EXPECT_FLOAT_EQ(popup->Size.x, 112.0F * scale);
            EXPECT_FLOAT_EQ(popup->Size.y, 32.0F * scale);
            EXPECT_FLOAT_EQ(popup->Pos.y, desc.origin.y + 4.0F * scale);
            const auto colors = duct::dgui::test::WindowDrawListColors(popup->Name);
            const auto shell = duct::dgui::WithAlpha(
                PackedThemeColor(fixture.theme, duct::ui_theme::ColorRole::SurfaceSelected), 153);
            EXPECT_NE(std::ranges::find(colors, shell), colors.end());
            const auto ordinaryShell =
                PackedThemeColor(fixture.theme, duct::ui_theme::ColorRole::SurfaceChrome);
            EXPECT_EQ(std::ranges::find(colors, ordinaryShell), colors.end());
            const auto accent = PackedThemeColor(fixture.theme, duct::ui_theme::ColorRole::Accent);
            EXPECT_EQ(std::ranges::find(colors, accent) != colors.end(), checked);
            const float x = popup->Pos.x + popup->Size.x * 0.5F;
            const float y = popup->Pos.y + 16.0F * scale;
            duct::dgui::test::QueueMousePosition(x, y);
            duct::dgui::test::QueuePrimaryMouseButton(true);
            ASSERT_TRUE(DrawMenu(runtime, fixture, desc).IsOk());
            duct::dgui::test::QueuePrimaryMouseButton(false);
            auto result = DrawMenu(runtime, fixture, desc);
            ASSERT_TRUE(result.IsOk());
            ASSERT_TRUE(result.Unwrap().activatedId.has_value());
            EXPECT_EQ(*result.Unwrap().activatedId, "icons");
            EXPECT_EQ(items[0].checked, checked);
            auto next = DrawMenu(runtime, fixture, desc);
            ASSERT_TRUE(next.IsOk());
            EXPECT_FALSE(next.Unwrap().activatedId.has_value());
        }
    }
}

TEST(DuctCommandMenu, CheckedRowsUseSolidAccentDotsInBothRegions) {
    using namespace duct::editor_widgets;
    for (const auto region : {CommandMenuRegion::Ordinary, CommandMenuRegion::Viewport}) {
        SCOPED_TRACE(static_cast<int>(region));
        duct::dgui::test::ImGuiContextGuard native{640, 480};
        duct::tests::ui_draw::Context fixture;
        ASSERT_TRUE(fixture.Initialize().IsOk());
        duct::dgui::Runtime runtime;
        const std::array items{
            CommandMenuItem{.id = "enabled", .label = "Enabled", .checked = true},
            CommandMenuItem{.id = "disabled", .label = "Disabled", .checked = false}};
        CommandMenuDesc desc{.popupId = "checked.dots",
                             .origin = {20, 30},
                             .items = items,
                             .openRequested = true,
                             .region = region};
        ASSERT_TRUE(DrawMenu(runtime, fixture, desc).IsOk());
        desc.openRequested = false;
        ASSERT_TRUE(DrawMenu(runtime, fixture, desc).IsOk());
        const auto* popup = FindOpenPopup();
        ASSERT_NE(popup, nullptr);
        const auto accent = PackedThemeColor(fixture.theme, duct::ui_theme::ColorRole::Accent);
        const auto white = ImGui::GetIO().Fonts->TexUvWhitePixel;
        std::vector<ImVec2> dot;
        for (const auto& vertex : popup->DrawList->VtxBuffer) {
            if (vertex.col != accent)
                continue;
            EXPECT_FLOAT_EQ(vertex.uv.x, white.x);
            EXPECT_FLOAT_EQ(vertex.uv.y, white.y);
            dot.push_back(vertex.pos);
        }
        ASSERT_GE(dot.size(), 4U);
        const auto [left, right] = std::ranges::minmax_element(dot, {}, &ImVec2::x);
        const auto [top, bottom] = std::ranges::minmax_element(dot, {}, &ImVec2::y);
        // ImGui's half-pixel AA fringe leaves a 5 px opaque core in the 6 px dot.
        EXPECT_NEAR(right->x - left->x, 5.0F, 0.25F);
        EXPECT_NEAR(bottom->y - top->y, 5.0F, 0.25F);
    }
}
