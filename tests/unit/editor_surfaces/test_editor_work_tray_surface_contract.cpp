#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_surfaces/editor_console_surface.h"
#include "engine/ui/editor_surfaces/editor_output_log_surface.h"
#include "engine/ui/editor_surfaces/editor_work_tray_layout.h"
#include "engine/ui/ui_theme/ui_theme.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace {

using namespace duct::editor;

inline constexpr std::array kOutputChannels{
    OutputLogChannelModel{.stableId = "all", .label = "All Channels", .allChannels = true},
    OutputLogChannelModel{.stableId = "compiler", .label = "Compiler"},
};
inline constexpr std::array kConsoleContexts{
    ConsoleContextModel{.stableId = "editor", .label = "Editor"},
    ConsoleContextModel{.stableId = "game", .label = "Game"},
};

struct OutputLogFixture : duct::tests::ui_draw::Context {
    WorkTrayFonts fonts;

    auto Initialize() -> duct::Result<void> {
        DUCT_TRY(duct::tests::ui_draw::Context::Initialize());
        const auto* current = theme.Current();
        fonts = {
            .body = current->fonts[static_cast<std::size_t>(duct::ui_theme::FontRole::Body)],
            .annotation =
                current->fonts[static_cast<std::size_t>(duct::ui_theme::FontRole::Annotation)],
        };
        return duct::Result<void>::Ok();
    }
};

[[nodiscard]] constexpr auto MakeWorkTrayStyle() noexcept -> WorkTrayStyle {
    return {.canvas = 0xFF141414U,
            .browser = 0xFF181818U,
            .panel = 0xFF202020U,
            .toolbar = 0xFF1C1C1CU,
            .raised = 0xFF262626U,
            .raisedHover = 0xFF343434U,
            .inset = 0xFF171717U,
            .border = 0xFF383838U,
            .borderStrong = 0xFF505050U,
            .divider = 0xFF323232U,
            .shadow = 0x66000000U,
            .text = 0xFFD0D0D0U,
            .textSecondary = 0xFFA8A8A8U,
            .textMuted = 0xFF787878U,
            .accent = 0xFF2080F5U,
            .accentHigh = 0xFF3D9AFFU,
            .surfaceSelected = 0xFF3F3833U,
            .warning = 0xFF4FC7F9U,
            .error = 0xFF665BF0U,
            .success = 0xFF8BD273U};
}

[[nodiscard]] auto
DrawOutputLog(duct::dgui::Runtime& runtime, OutputLogFixture& fixture,
              OutputLogModel model = {.channels = kOutputChannels, .activeChannelId = "all"},
              std::string_view observe = {}, duct::dgui::Rect* observed = nullptr)
    -> duct::Result<OutputLogResult> {
    duct::dgui::test::ImGuiWindowScope window{"output-log", 900.0F, 400.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<OutputLogResult>::Err(std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    if (observed)
        DUCT_TRY(frame.ObserveSemanticTarget(observe));
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<OutputLogResult>::Err(std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto input = duct::dgui::QueryInputState(frame.Context());
    if (input.IsErr()) {
        return duct::Result<OutputLogResult>::Err(std::move(input).TakeError());
    }
    auto result = ::duct::editor::DrawOutputLog(
        canvas, frame.Context(),
        {.rect = {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 880.0F, .y = 370.0F}},
         .model = model,
         .fonts = fixture.fonts,
         .style = MakeWorkTrayStyle(),
         .input = input.Unwrap()});
    if (result.IsOk() && observed) {
        DUCT_TRY_ASSIGN(auto target, frame.ObservedSemanticTarget());
        *observed = target.logicalRect;
    }
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<OutputLogResult>::Err(std::move(ended).TakeError());
    }
    return result;
}

[[nodiscard]] auto DrawConsole(duct::dgui::Runtime& runtime, OutputLogFixture& fixture)
    -> duct::Result<ConsoleResult> {
    duct::dgui::test::ImGuiWindowScope window{"console", 900.0F, 400.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<ConsoleResult>::Err(std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<ConsoleResult>::Err(std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto input = duct::dgui::QueryInputState(frame.Context());
    if (input.IsErr()) {
        return duct::Result<ConsoleResult>::Err(std::move(input).TakeError());
    }
    auto result = ::duct::editor::DrawConsole(
        canvas, frame.Context(),
        {.rect = {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 880.0F, .y = 370.0F}},
         .model = {.contexts = kConsoleContexts, .activeContextId = "editor"},
         .fonts = fixture.fonts,
         .style = MakeWorkTrayStyle(),
         .input = input.Unwrap()});
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<ConsoleResult>::Err(std::move(ended).TakeError());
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

TEST(EditorWorkTrayLayout, ReservesANonOverlayGutterOnlyForOverflow) {
    const auto layoutScale = duct::test::MakeLayoutScale(duct::ui_runtime::UserScale::Percent125);
    auto fitting = ComputeWorkTrayScrollMetrics(180.0F, 180.0F, layoutScale);
    auto overflowing = ComputeWorkTrayScrollMetrics(180.0F, 224.0F, layoutScale);

    ASSERT_TRUE(fitting.IsOk());
    ASSERT_TRUE(overflowing.IsOk());
    EXPECT_FALSE(fitting.Unwrap().visible);
    EXPECT_FLOAT_EQ(fitting.Unwrap().gutterWidth, 0.0F);
    EXPECT_TRUE(overflowing.Unwrap().visible);
    EXPECT_FLOAT_EQ(overflowing.Unwrap().gutterWidth, 13.75F);
    EXPECT_FLOAT_EQ(overflowing.Unwrap().maximumOffset, 44.0F);
    EXPECT_TRUE(ComputeWorkTrayScrollMetrics(0.0F, 10.0F, duct::test::MakeLayoutScale()).IsErr());
}

TEST(EditorConsoleContract, RequiresStableUniqueContextsAndTranscriptEntries) {
    constexpr std::array contexts{ConsoleContextModel{"editor", "Editor"},
                                  ConsoleContextModel{"game", "Game"}};
    constexpr std::array transcript{
        ConsoleTranscriptEntryModel{"entry-1", "Editor", "stat fps", "FPS: 117.3"}};
    const ConsoleModel valid{
        .contexts = contexts, .transcript = transcript, .activeContextId = "editor"};
    EXPECT_TRUE(ValidateConsoleModel(valid).IsOk());

    auto missingActive = valid;
    missingActive.activeContextId = "script";
    EXPECT_TRUE(ValidateConsoleModel(missingActive).IsErr());
    constexpr std::array duplicateContexts{ConsoleContextModel{"editor", "Editor"},
                                           ConsoleContextModel{"editor", "Game"}};
    auto duplicate = valid;
    duplicate.contexts = duplicateContexts;
    EXPECT_TRUE(ValidateConsoleModel(duplicate).IsErr());
}

TEST(EditorOutputLogContract, RequiresStableFiltersEntriesAndSelectionTargets) {
    constexpr std::array channels{OutputLogChannelModel{"all", "All Channels", true},
                                  OutputLogChannelModel{"compiler", "Compiler"}};
    constexpr std::array entries{OutputLogEntryModel{
        "shader", "22:41:06", OutputLogSeverity::Error, "compiler", "Compiler",
        "Shader compilation failed", "duct_surface.glsl:128", OutputLogEntryAction::OpenSource}};
    const OutputLogModel valid{.channels = channels,
                               .entries = entries,
                               .activeChannelId = "all",
                               .selectedEntryId = "shader"};
    EXPECT_TRUE(ValidateOutputLogModel(valid).IsOk());

    auto missingChannel = valid;
    missingChannel.activeChannelId = "renderer";
    EXPECT_TRUE(ValidateOutputLogModel(missingChannel).IsErr());
    auto missingSelection = valid;
    missingSelection.selectedEntryId = "missing";
    EXPECT_TRUE(ValidateOutputLogModel(missingSelection).IsErr());
    constexpr std::array missingEntryChannel{OutputLogEntryModel{
        "shader", "22:41:06", OutputLogSeverity::Error, "renderer", "Renderer",
        "Shader compilation failed", "duct_surface.glsl:128", OutputLogEntryAction::OpenSource}};
    auto invalidEntryChannel = valid;
    invalidEntryChannel.entries = missingEntryChannel;
    EXPECT_TRUE(ValidateOutputLogModel(invalidEntryChannel).IsErr());
    constexpr std::array duplicateAggregate{OutputLogChannelModel{"all", "All Channels", true},
                                            OutputLogChannelModel{"everything", "Everything", true},
                                            OutputLogChannelModel{"compiler", "Compiler"}};
    auto invalidAggregate = valid;
    invalidAggregate.channels = duplicateAggregate;
    EXPECT_TRUE(ValidateOutputLogModel(invalidAggregate).IsErr());
    constexpr std::array nonSourceEntries{
        OutputLogEntryModel{"script", "22:41:06", OutputLogSeverity::Warning, "compiler",
                            "Compiler", "Deprecated API used", "script.lua:14"}};
    auto plainSelection = valid;
    plainSelection.entries = nonSourceEntries;
    plainSelection.selectedEntryId = "script";
    EXPECT_TRUE(ValidateOutputLogModel(plainSelection).IsOk());
    auto invalidOpenedTarget = plainSelection;
    invalidOpenedTarget.openedEntryId = "script";
    EXPECT_TRUE(ValidateOutputLogModel(invalidOpenedTarget).IsErr());
}

TEST(EditorOutputLogContract, ValidatesAFullRecentWindowAndRejectsADuplicateId) {
    std::array<std::string, 2048> ids;
    std::array<OutputLogEntryModel, 2048> entries;
    for (std::size_t index = 0; index < entries.size(); ++index) {
        ids[index] = std::to_string(index);
        entries[index] = {ids[index], "22:41:06.010", OutputLogSeverity::Info,
                          "compiler", "Compiler",     "Compiled"};
    }
    const OutputLogModel model{
        .channels = kOutputChannels, .entries = entries, .activeChannelId = "all"};
    ASSERT_TRUE(ValidateOutputLogModel(model).IsOk());
    entries.back().stableId = entries.front().stableId;
    EXPECT_TRUE(ValidateOutputLogModel(model).IsErr());
}

TEST(EditorOutputLogPresentation, UsesRuntimeCountsAndKeepsTheRootDiagnosticVisible) {
    const OutputLogCounts counts{
        .errors = 12, .warnings = 7, .messages = 31, .infos = 10, .debug = 2};
    EXPECT_EQ(detail::OutputLogSeverityControlLabel(OutputLogSeverity::Error, counts), "Error 12");
    EXPECT_EQ(detail::OutputLogSeverityControlLabel(OutputLogSeverity::Warning, counts),
              "Warning 7");
    EXPECT_EQ(detail::OutputLogSeverityControlLabel(OutputLogSeverity::Info, counts), "Info 10");
    EXPECT_EQ(detail::OutputLogSeverityControlLabel(OutputLogSeverity::Debug, counts), "Debug 2");

    constexpr std::string_view diagnostic =
        "[Rendering/InvalidState] resource state mismatch @ frame_graph.cpp:42\n"
        "  context: DrawScene @ editor_product_surface.cpp:1785";
    EXPECT_EQ(detail::OutputLogCollapsedMessage(diagnostic),
              "[Rendering/InvalidState] resource state mismatch @ frame_graph.cpp:42");
    EXPECT_EQ(detail::OutputLogCollapsedMessage("single-line warning"), "single-line warning");
}

TEST(EditorOutputLogPresentation, VisibleRowWindowCoversTheViewportPlusOverscan) {
    const auto window =
        detail::ResolveOutputLogVisibleRowWindow(4096, 27.0F, 27.0F * 100.0F, 27.0F * 10.0F, 1);
    EXPECT_EQ(window.first, 99U);
    EXPECT_EQ(window.last, 111U);
    EXPECT_LT(window.last - window.first, 4096U);

    const auto withDetails =
        detail::ResolveOutputLogVisibleRowWindow(4096, 27.0F, 27.0F * 100.0F, 27.0F * 4.0F, 1);
    EXPECT_EQ(withDetails.first, 99U);
    EXPECT_EQ(withDetails.last, 105U);
}

TEST(EditorOutputLogInteraction, ChannelDropdownCommitsTheChosenStableIdentity) {
    duct::dgui::test::ImGuiContextGuard guard(900.0F, 400.0F);
    OutputLogFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;

    ASSERT_TRUE(DrawOutputLog(runtime, fixture).IsOk());
    duct::dgui::test::QueueMousePosition(76.0F, 29.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawOutputLog(runtime, fixture).IsOk());
    duct::dgui::test::QueueMousePosition(76.0F, 29.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto opened = DrawOutputLog(runtime, fixture);
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_TRUE(opened.Unwrap().intents.empty());
    ASSERT_TRUE(DrawOutputLog(runtime, fixture).IsOk());

    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    ASSERT_TRUE(popup->DC.CursorMaxPos.y > popup->DC.CursorStartPos.y);
    const float optionX = (popup->WorkRect.Min.x + popup->WorkRect.Max.x) * 0.5F;
    const float optionY = popup->DC.CursorStartPos.y +
                          (popup->DC.CursorMaxPos.y - popup->DC.CursorStartPos.y) * 0.75F;

    duct::dgui::test::QueueMousePosition(optionX, optionY);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawOutputLog(runtime, fixture).IsOk());
    duct::dgui::test::QueueMousePosition(optionX, optionY);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto selected = DrawOutputLog(runtime, fixture);

    ASSERT_TRUE(selected.IsOk()) << selected.GetError().Message();
    ASSERT_EQ(selected.Unwrap().intents.size(), 1U);
    const auto* channel =
        std::get_if<SetOutputLogChannelIntent>(&selected.Unwrap().intents.front());
    ASSERT_NE(channel, nullptr);
    EXPECT_EQ(channel->stableId, "compiler");
}

constexpr std::array kPlainLogEntries{
    OutputLogEntryModel{"event", "22:41:06.010", OutputLogSeverity::Info, "compiler",
                        "EditorDocumentControllerLongEnoughToRequireClipping",
                        "Scene opened.\nLoaded 42 meshes.", "editor-app/scene.cpp:80"}};

TEST(EditorOutputLogInteraction, PlainEntrySelectsAndShowsCopyInDetails) {
    duct::dgui::test::ImGuiContextGuard guard(900.0F, 400.0F);
    OutputLogFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    duct::dgui::Runtime runtime;
    OutputLogModel model{
        .channels = kOutputChannels, .entries = kPlainLogEntries, .activeChannelId = "all"};
    duct::dgui::Rect row;
    ASSERT_TRUE(DrawOutputLog(runtime, fixture, model, "editor.output_log.row.event", &row).IsOk());
    duct::dgui::test::QueueMousePosition(row.min.x + 12.0F, row.min.y + 12.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawOutputLog(runtime, fixture, model).IsOk());
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto click = DrawOutputLog(runtime, fixture, model);
    ASSERT_TRUE(click.IsOk());
    ASSERT_EQ(click.Unwrap().intents.size(), 1U);
    const auto* select = std::get_if<SelectOutputLogEntryIntent>(&click.Unwrap().intents.front());
    ASSERT_NE(select, nullptr);
    EXPECT_EQ(select->stableId, "event");

    model.selectedEntryId = select->stableId;
    duct::dgui::Rect copy;
    ASSERT_TRUE(
        DrawOutputLog(runtime, fixture, model, "editor.output_log.detail.copy", &copy).IsOk());
    EXPECT_GT(copy.min.y, row.max.y);
    duct::dgui::test::QueueMousePosition(copy.min.x + 12.0F, copy.min.y + 12.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawOutputLog(runtime, fixture, model).IsOk());
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto copied = DrawOutputLog(runtime, fixture, model);
    ASSERT_TRUE(copied.IsOk());
    ASSERT_EQ(copied.Unwrap().intents.size(), 1U);
    const auto* intent = std::get_if<CopyOutputLogIntent>(&copied.Unwrap().intents.front());
    ASSERT_NE(intent, nullptr);
    EXPECT_EQ(intent->kind, OutputLogCopy::FullEntry);
    EXPECT_EQ(intent->stableId, "event");
}

TEST(EditorOutputLogPresentation, LongChannelGlyphsStayInsideTheirColumn) {
    duct::dgui::test::ImGuiContextGuard guard(900.0F, 400.0F);
    OutputLogFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    duct::dgui::Runtime runtime;
    const OutputLogModel model{.channels = kOutputChannels,
                               .entries = kPlainLogEntries,
                               .activeChannelId = "all",
                               .selectedEntryId = "event"};
    duct::dgui::Rect row;
    ASSERT_TRUE(DrawOutputLog(runtime, fixture, model, "editor.output_log.row.event", &row).IsOk());
    const auto* window = ImGui::FindWindowByName("output-log");
    ASSERT_NE(window, nullptr);
    const float left = row.min.x + 105.0F + 78.0F;
    const float right = left + 156.0F;
    std::size_t checked = 0;
    for (const auto& vertex : window->DrawList->VtxBuffer) {
        if (vertex.col == MakeWorkTrayStyle().textSecondary && vertex.pos.y > row.min.y &&
            vertex.pos.y < row.max.y) {
            ++checked;
            EXPECT_GE(vertex.pos.x, left);
            EXPECT_LE(vertex.pos.x, right);
        }
    }
    EXPECT_GT(checked, 0U);
}

TEST(EditorOutputLogInteraction, OpeningDetailsKeepsTheChosenRowVisible) {
    duct::dgui::test::ImGuiContextGuard guard(900.0F, 400.0F);
    OutputLogFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    duct::dgui::Runtime runtime;
    std::array<std::string, 20> ids;
    std::array<OutputLogEntryModel, 20> entries;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        ids[i] = std::to_string(i);
        entries[i] = kPlainLogEntries.front();
        entries[i].stableId = ids[i];
    }
    OutputLogModel model{.channels = kOutputChannels,
                         .entries = entries,
                         .activeChannelId = "all",
                         .autoScroll = false};
    constexpr std::string_view target = "editor.output_log.row.6";
    duct::dgui::Rect row;
    ASSERT_TRUE(DrawOutputLog(runtime, fixture, model, target, &row).IsOk());
    duct::dgui::test::QueueMousePosition(row.min.x + 12.0F, row.min.y + 12.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawOutputLog(runtime, fixture, model).IsOk());
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto selected = DrawOutputLog(runtime, fixture, model);
    ASSERT_TRUE(selected.IsOk());
    ASSERT_EQ(selected.Unwrap().intents.size(), 2U);
    const auto* selection = std::get_if<SelectOutputLogEntryIntent>(&selected.Unwrap().intents[0]);
    const auto* scroll = std::get_if<SetOutputLogScrollIntent>(&selected.Unwrap().intents[1]);
    ASSERT_NE(selection, nullptr);
    ASSERT_NE(scroll, nullptr);
    EXPECT_GT(scroll->offset, 0.0F);
    model.selectedEntryId = selection->stableId;
    model.scroll = scroll->offset;
    ASSERT_TRUE(DrawOutputLog(runtime, fixture, model, target, &row).IsOk());
    EXPECT_FLOAT_EQ(row.Height(), detail::kOutputLogRowHeight);
}

struct OutputLogMenuChoice {
    std::string name;
    OutputLogIntent expected;
};
class OutputLogEntryMenu : public ::testing::TestWithParam<OutputLogMenuChoice> {};

TEST_P(OutputLogEntryMenu, RightClickSelectsThenCommitsTheMenuCommand) {
    duct::dgui::test::ImGuiContextGuard guard(900.0F, 400.0F);
    OutputLogFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    duct::dgui::Runtime runtime;
    OutputLogModel model{
        .channels = kOutputChannels, .entries = kPlainLogEntries, .activeChannelId = "all"};
    duct::dgui::Rect row;
    ASSERT_TRUE(DrawOutputLog(runtime, fixture, model, "editor.output_log.row.event", &row).IsOk());
    duct::dgui::test::QueueMousePosition(row.min.x + 16.0F, row.min.y + 12.0F);
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    auto menu = DrawOutputLog(runtime, fixture, model);
    ASSERT_TRUE(menu.IsOk()) << menu.GetError().Message();
    ASSERT_EQ(menu.Unwrap().intents.size(), 1U);
    const auto* select = std::get_if<SelectOutputLogEntryIntent>(&menu.Unwrap().intents.front());
    ASSERT_NE(select, nullptr);
    ASSERT_EQ(select->stableId, "event");
    model.selectedEntryId = select->stableId;

    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    const auto id = "editor.output_log.entry_menu.item." + GetParam().name;
    duct::dgui::Rect choice;
    ASSERT_TRUE(DrawOutputLog(runtime, fixture, model, id, &choice).IsOk());
    duct::dgui::test::QueueMousePosition(choice.min.x + 12.0F, choice.min.y + 12.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawOutputLog(runtime, fixture, model).IsOk());
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto selected = DrawOutputLog(runtime, fixture, model);
    ASSERT_TRUE(selected.IsOk());
    ASSERT_EQ(selected.Unwrap().intents.size(), 1U);
    const auto& actual = selected.Unwrap().intents.front();
    const auto& expected = GetParam().expected;
    ASSERT_EQ(actual.index(), expected.index());
    if (const auto* copy = std::get_if<CopyOutputLogIntent>(&expected)) {
        EXPECT_EQ(std::get<CopyOutputLogIntent>(actual).kind, copy->kind);
        EXPECT_EQ(std::get<CopyOutputLogIntent>(actual).stableId, copy->stableId);
    } else if (const auto* filter = std::get_if<SetOutputLogChannelIntent>(&expected)) {
        EXPECT_EQ(std::get<SetOutputLogChannelIntent>(actual).stableId, filter->stableId);
    }
}

INSTANTIATE_TEST_SUITE_P(
    Commands, OutputLogEntryMenu,
    ::testing::Values(
        OutputLogMenuChoice{"copy_message", CopyOutputLogIntent{OutputLogCopy::Message, "event"}},
        OutputLogMenuChoice{"copy_entry", CopyOutputLogIntent{OutputLogCopy::FullEntry, "event"}},
        OutputLogMenuChoice{"copy_visible", CopyOutputLogIntent{OutputLogCopy::AllVisible}},
        OutputLogMenuChoice{"filter_channel", SetOutputLogChannelIntent{"compiler"}},
        OutputLogMenuChoice{"clear", ClearOutputLogIntent{}}),
    [](const auto& choice) { return choice.param.name; });

TEST(EditorConsoleInteraction, ContextDropdownOpensWithoutCyclingAndCommitsChosenIdentity) {
    duct::dgui::test::ImGuiContextGuard guard(900.0F, 400.0F);
    OutputLogFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;

    ASSERT_TRUE(DrawConsole(runtime, fixture).IsOk());
    duct::dgui::test::QueueMousePosition(76.0F, 28.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawConsole(runtime, fixture).IsOk());
    duct::dgui::test::QueueMousePosition(76.0F, 28.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto opened = DrawConsole(runtime, fixture);
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_TRUE(opened.Unwrap().intents.empty());
    ASSERT_TRUE(DrawConsole(runtime, fixture).IsOk());

    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    ASSERT_TRUE(popup->DC.CursorMaxPos.y > popup->DC.CursorStartPos.y);
    const float optionX = (popup->WorkRect.Min.x + popup->WorkRect.Max.x) * 0.5F;
    const float optionY = popup->DC.CursorStartPos.y +
                          (popup->DC.CursorMaxPos.y - popup->DC.CursorStartPos.y) * 0.75F;

    duct::dgui::test::QueueMousePosition(optionX, optionY);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawConsole(runtime, fixture).IsOk());
    duct::dgui::test::QueueMousePosition(optionX, optionY);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto selected = DrawConsole(runtime, fixture);

    ASSERT_TRUE(selected.IsOk()) << selected.GetError().Message();
    ASSERT_EQ(selected.Unwrap().intents.size(), 1U);
    const auto* context = std::get_if<SetConsoleContextIntent>(&selected.Unwrap().intents.front());
    ASSERT_NE(context, nullptr);
    EXPECT_EQ(context->stableId, "game");
}

TEST(EditorConsoleInteraction, CommandKeysBelongToTheNativeCommandFieldOnce) {
    duct::dgui::test::ImGuiContextGuard guard(900.0F, 400.0F);
    OutputLogFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    ASSERT_TRUE(DrawConsole(runtime, fixture).IsOk());
    for (const auto key : {ImGuiKey_Tab, ImGuiKey_Enter, ImGuiKey_UpArrow, ImGuiKey_DownArrow}) {
        SCOPED_TRACE(key);
        duct::dgui::test::QueueMousePosition(110, 340);
        duct::dgui::test::QueuePrimaryMouseButton(true);
        ASSERT_TRUE(DrawConsole(runtime, fixture).IsOk());
        duct::dgui::test::QueuePrimaryMouseButton(false);
        ASSERT_TRUE(DrawConsole(runtime, fixture).IsOk());
        ASSERT_TRUE(DrawConsole(runtime, fixture).IsOk());
        ImGui::GetIO().AddKeyEvent(key, true);
        auto result = DrawConsole(runtime, fixture);
        ASSERT_TRUE(result.IsOk());
        ASSERT_EQ(result.Unwrap().intents.size(), 1U);
        const auto& intent = result.Unwrap().intents.front();
        if (key == ImGuiKey_Tab)
            EXPECT_TRUE(std::holds_alternative<RequestConsoleCompletionIntent>(intent));
        else if (key == ImGuiKey_Enter)
            EXPECT_TRUE(std::holds_alternative<ExecuteConsoleCommandIntent>(intent));
        else
            EXPECT_TRUE(std::holds_alternative<RequestConsoleHistoryIntent>(intent));
        EXPECT_NE(ImGui::GetKeyOwner(key), ImGuiKeyOwner_NoOwner);
        ImGui::GetIO().AddKeyEvent(key, false);
        auto released = DrawConsole(runtime, fixture);
        ASSERT_TRUE(released.IsOk());
        EXPECT_TRUE(released.Unwrap().intents.empty());
    }
}

} // namespace
