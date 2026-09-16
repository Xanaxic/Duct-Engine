#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_surfaces/editor_console_surface.h"
#include "engine/ui/editor_surfaces/editor_output_log_surface.h"
#include "engine/ui/editor_surfaces/editor_work_tray_layout.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <optional>
#include <utility>
#include <variant>

namespace {

using namespace duct::editor;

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
inline constexpr std::array kOutputChannels{
    OutputLogChannelModel{.stableId = "all", .label = "All Channels", .allChannels = true},
    OutputLogChannelModel{.stableId = "compiler", .label = "Compiler"},
};
inline constexpr std::array kConsoleContexts{
    ConsoleContextModel{.stableId = "editor", .label = "Editor"},
    ConsoleContextModel{.stableId = "game", .label = "Game"},
};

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

struct OutputLogFixture {
    duct::ui_theme::RuntimeStore theme;
    duct::ui_runtime::IconRegistry icons;
    duct::ui_runtime::TexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;
    WorkTrayFonts fonts;

    OutputLogFixture() {
        TestFontResolver resolver;
        auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::ThemeId::EditorGraphite);
        EXPECT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), resolver, 1.0F, 1.0F);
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
            .annotation =
                current->fonts[static_cast<std::size_t>(duct::ui_theme::FontRole::Annotation)],
        };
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

[[nodiscard]] auto DrawOutputLog(duct::dgui::Runtime& runtime, OutputLogFixture& fixture)
    -> duct::Result<OutputLogResult> {
    duct::dgui::test::ImGuiWindowScope window{"output-log", 900.0F, 400.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<OutputLogResult>::Err(std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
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
         .model = {.channels = kOutputChannels, .activeChannelId = "all"},
         .fonts = fixture.fonts,
         .style = MakeWorkTrayStyle(),
         .input = input.Unwrap()});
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

TEST(EditorOutputLogContract, RequiresStableFiltersEntriesAndExpansionTargets) {
    constexpr std::array channels{OutputLogChannelModel{"all", "All Channels", true},
                                  OutputLogChannelModel{"compiler", "Compiler"}};
    constexpr std::array entries{OutputLogEntryModel{
        "shader", "22:41:06", OutputLogSeverity::Error, "compiler", "Compiler",
        "Shader compilation failed", "duct_surface.glsl:128", OutputLogEntryAction::OpenSource}};
    const OutputLogModel valid{.channels = channels,
                               .entries = entries,
                               .activeChannelId = "all",
                               .expandedEntryId = "shader"};
    EXPECT_TRUE(ValidateOutputLogModel(valid).IsOk());

    auto missingChannel = valid;
    missingChannel.activeChannelId = "renderer";
    EXPECT_TRUE(ValidateOutputLogModel(missingChannel).IsErr());
    auto missingExpansion = valid;
    missingExpansion.expandedEntryId = "missing";
    EXPECT_TRUE(ValidateOutputLogModel(missingExpansion).IsErr());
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
    auto invalidExpansionTarget = valid;
    invalidExpansionTarget.entries = nonSourceEntries;
    invalidExpansionTarget.expandedEntryId = "script";
    EXPECT_TRUE(ValidateOutputLogModel(invalidExpansionTarget).IsErr());
    auto invalidOpenedTarget = invalidExpansionTarget;
    invalidOpenedTarget.expandedEntryId = {};
    invalidOpenedTarget.openedEntryId = "script";
    EXPECT_TRUE(ValidateOutputLogModel(invalidOpenedTarget).IsErr());
    auto invalidSeverity = valid;
    invalidSeverity.severity = static_cast<OutputLogSeverity>(255);
    EXPECT_TRUE(ValidateOutputLogModel(invalidSeverity).IsErr());
}

TEST(EditorOutputLogPresentation, UsesRuntimeCountsAndKeepsTheRootDiagnosticVisible) {
    const OutputLogCounts counts{.errors = 12, .warnings = 7, .messages = 31};
    EXPECT_EQ(detail::OutputLogSeverityControlLabel(OutputLogSeverity::Error, counts), "Error 12");
    EXPECT_EQ(detail::OutputLogSeverityControlLabel(OutputLogSeverity::Warning, counts),
              "Warning 7");
    EXPECT_EQ(detail::OutputLogSeverityControlLabel(OutputLogSeverity::Info, counts), "Info");
    EXPECT_EQ(detail::OutputLogSeverityControlLabel(OutputLogSeverity::Debug, counts), "Debug");

    constexpr std::string_view diagnostic =
        "[Rendering/InvalidState] resource state mismatch @ frame_graph.cpp:42\n"
        "  context: DrawScene @ editor_product_surface.cpp:1785";
    EXPECT_EQ(detail::OutputLogCollapsedMessage(diagnostic),
              "[Rendering/InvalidState] resource state mismatch @ frame_graph.cpp:42");
    EXPECT_EQ(detail::OutputLogCollapsedMessage("single-line warning"), "single-line warning");
}

TEST(EditorOutputLogPresentation, VisibleRowWindowCoversTheViewportPlusOverscan) {
    const auto window = detail::ResolveOutputLogVisibleRowWindow(4096, std::nullopt, 27.0F, 51.0F,
                                                                 27.0F * 100.0F, 27.0F * 10.0F, 1);
    EXPECT_EQ(window.first, 99U);
    EXPECT_EQ(window.last, 111U);
    EXPECT_LT(window.last - window.first, 4096U);

    const auto expanded = detail::ResolveOutputLogVisibleRowWindow(
        4096, std::optional<std::size_t>{100}, 27.0F, 51.0F, 27.0F * 100.0F, 27.0F * 10.0F, 1);
    EXPECT_LE(expanded.first, 100U);
    EXPECT_GT(expanded.last, 100U);
}

TEST(EditorOutputLogInteraction, ChannelDropdownCommitsTheChosenStableIdentity) {
    duct::dgui::test::ImGuiContextGuard guard(900.0F, 400.0F);
    OutputLogFixture fixture;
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

TEST(EditorConsoleInteraction, ContextDropdownOpensWithoutCyclingAndCommitsChosenIdentity) {
    duct::dgui::test::ImGuiContextGuard guard(900.0F, 400.0F);
    OutputLogFixture fixture;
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
